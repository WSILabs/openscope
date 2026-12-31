// SlideView: the slide canvas. A QWindow with its own QRhi swapchain
// (Direct3D 11 by default on Windows) that presents directly with vsync, and
// is embedded in the widget UI with QWidget::createWindowContainer. It draws
// one textured quad per tile, coarse levels first as fallback, with tiles
// decoded on worker threads; then an overlay painted with QPainter (scale
// bar now, annotations later), composited in the same pass.
//
// (QRhiWidget was the first version: rendering into a texture composited by
// the widget backing store cost ~10% of frames while panning, although our
// own per-frame work was under 1 ms.)
//
// Viewport semantics match wsi-viewer so benchmarks are comparable: `scale`
// is logical pixels per level-0 pixel, and the target level is the finest
// level whose downsample is <= 1/scale (with a 0.15 deadband).
//
// A fluorescence slide is drawn from its channels: each visible channel's
// tiles are uploaded as one-channel textures (R8, or R16 for 16-bit) and
// combined on the GPU, up to four per draw, with the slide's display
// settings (Slide::display), so changing a color or window redraws without
// reading anything again. A tile position is drawn once every visible
// channel has its tile there; until then the coarser level shows.
#pragma once

#include <QCursor>
#include <QElapsedTimer>
#include <QImage>
#include <QOffscreenSurface>
#include <QPointF>
#include <QWindow>
#include <rhi/qrhi.h>

#include <array>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

#include "Slide.h"
#include "SlideLayerPainter.h"
#include "TileLoader.h"

class QPainter;
class QKeyEvent;
class QMouseEvent;

// Interactive tool given first refusal of input (annotation drawing). Return
// true to consume an event; the view pans and zooms with what's left.
class ViewTool {
public:
    virtual ~ViewTool() = default;
    virtual bool mousePress(QMouseEvent*) { return false; }
    virtual bool mouseMove(QMouseEvent*) { return false; }
    virtual bool mouseRelease(QMouseEvent*) { return false; }
    virtual bool mouseDoubleClick(QMouseEvent*) { return false; }
    virtual bool keyPress(QKeyEvent*) { return false; }
    virtual bool wheel(QWheelEvent*) { return false; }
    virtual void leave() {}  // the pointer left the view
    // In-progress shape, painted in window coordinates into the HUD overlay.
    virtual void paintPreview(QPainter&) {}
    virtual QRect previewRect() const { return {}; }
};

struct Viewport {
    double cx = 0, cy = 0;   // view center, level-0 pixels
    double scale = 1;        // logical pixels per level-0 pixel
};

class SlideView : public QWindow {
    Q_OBJECT
public:
    SlideView();
    ~SlideView() override;

    // Takes ownership; nullptr closes the current slide.
    void setSlide(std::shared_ptr<Slide> slide);
    Slide* slide() const { return m_slide.get(); }
    // Shared, so a Gallery card can be read from it without opening the
    // file again; it stays open until that's done.
    std::shared_ptr<Slide> sharedSlide() const { return m_slide; }

    Viewport viewport() const { return m_view; }
    bool atFit() const { return m_atFit; }  // fitted, and refits as the window resizes
    // Jumps straight there and stops any fling or zoom animation (benchmarks,
    // --view, the navigator).
    void setViewport(const Viewport& v);
    // Fits the slide with a 5% margin (as wsi-viewer) and keeps it fitted
    // when the window resizes, until the view is moved.
    void fitToWindow();
    // Zooms by `factor` about logicalPos (from the current animation target,
    // so repeated steps compound); animated when smoothZoom is on.
    void zoomAt(double factor, QPointF logicalPos);
    // Zooms to `scale` keeping the slide point under logicalPos fixed.
    void zoomTo(double scale, QPointF logicalPos);
    void centerOn(double x, double y);
    // Where the zoom is heading (the current scale when not animating).
    double targetScale() const { return m_zooming ? m_zoomTarget : m_view.scale; }
    // Interactive zoom limits: half the fit scale out, 2x level 0 in
    // (wsi-viewer's limits).
    double minScale() const;
    static constexpr double kMaxScale = 2.0;
    void stopMotion();

    // Interaction preferences (MainWindow loads them from QSettings).
    bool inertia = true;       // keep panning after a fling
    bool smoothZoom = true;    // animate wheel / keyboard / button zoom
    bool invertWheel = false;  // wheel up zooms out (ImageScope's default)
    // The tile cache: the preference, held under what the GPU will keep
    // resident (its memory budget, which moves as other programs use it).
    void setGpuBudget(quint64 bytes);
    quint64 gpuBudget() const { return m_gpuBudget; }        // in effect
    quint64 gpuPreference() const { return m_gpuPreference; }
    // What the GPU allows the cache, if it says (D3D only); 0 otherwise.
    quint64 gpuCap() const { return m_gpuCap; }

    bool setColorManagement(bool on);
    // The slide's channel display settings changed (Slide::setDisplay):
    // redraw with them, loading tiles of channels newly shown.
    void channelsChanged();
    // Fluorescence channels being drawn (0 for brightfield).
    int shownChannels() const { return int(m_chanShown.size()); }
    int targetLevel() const { return m_shownTarget; }
    size_t backlog() const;
    quint64 tilesLoaded() const { return m_tilesLoaded; }
    bool settled() const { return m_settledFrames >= 3; }
    QString adapterInfo() const { return m_adapterInfo; }
    // CPU time of the last frame's recording, ms.
    double lastRenderMs() const { return m_lastRenderMs; }
    // The GPU time of the last frame the GPU finished (a frame or two
    // behind), in ms; 0 unless frame timing is on or the backend can't say.
    double lastGpuMs() const { return m_lastGpuMs; }
    // Benchmarks: present without waiting for vsync (frames as fast as they
    // render), and time each frame on the GPU. Set before the view is shown.
    void setVSync(bool on) { m_vsync = on; }
    bool vsync() const { return m_vsync; }
    void setFrameTiming(bool on) { m_frameTiming = on; }

    // Level-0 position under a logical window position, and back.
    QPointF toSlide(QPointF logicalPos) const;
    QPointF toWindow(QPointF slidePos) const;

    // The view's rotation, in degrees clockwise: 0, 90, 180 or 270. Only the
    // view turns: slide coordinates (and so annotations) stay as stored.
    // Keeps the slide point at the window's center where it is.
    int rotation() const { return m_rot; }
    void setRotation(int degrees);

    // Overlay painted with QPainter over the slide, in logical window
    // coordinates, limited to the rect overlayRect returns (keep it small:
    // it's repainted and uploaded whenever the scale or window size changes,
    // or on invalidateOverlay()).
    std::function<void(QPainter&, const SlideView&)> paintOverlay;
    std::function<QRect(const SlideView&)> overlayRect;
    void invalidateOverlay();

    // Slide-anchored layer (annotations): painted with QPainter into cached
    // 256-px tiles at quarter-octave zoom steps, on worker threads, so
    // panning only paints newly exposed tiles and never waits for them.
    // paintSlideLayer paints slideRect (level-0 px) with the painter's origin
    // at its top-left, `scale` logical px per level-0 px; slideLayerHasContent
    // lets empty tiles be skipped. Both run on worker threads (set them
    // before the first frame; they must be thread-safe).
    // `rotation` is the view's (text drawn into the tiles counter-turns by it
    // to stay upright).
    std::function<void(QPainter&, const QRectF& slideRect, double scale, int rotation)> paintSlideLayer;
    std::function<bool(const QRectF& slideRect)> slideLayerHasContent;
    // Repaint tiles touching `area` (level-0 px; null = everything). Content
    // may reach slideLayerMargin logical px beyond a feature's bounds.
    void invalidateSlideLayer(const QRectF& area = {});
    double slideLayerMargin = 16;

    void setTool(ViewTool* tool) { m_tool = tool; invalidateOverlay(); }

    // Navigator: a chrome-less slide thumbnail in the top-right corner with
    // the visible region outlined; click or drag on it to move the view.
    // Drawn on the GPU (the thumbnail is uploaded once; the outline is a few
    // solid quads), so it costs nothing per frame. Layout matches
    // wsi-viewer's overview navigator (200 px, 20 px margin).
    void setNavigatorImage(const QImage& img);  // null clears
    void setNavigatorVisible(bool on);
    bool navigatorVisible() const { return m_navVisible; }
    // Where the navigator is drawn (logical px); empty when hidden.
    QRectF navigatorRect() const;
    int navigatorSize = 200;
    int navigatorMargin = 20;

    // Renders a frame now and returns it as shown (device pixels; null if
    // the view isn't exposed). For tests.
    QImage grabFrame();

    // Called after every rendered frame (benchmarks drive the view from it).
    std::function<void()> onFrame;
    // Keep rendering continuously (benchmarks).
    void setContinuous(bool on);
    void requestRender() { requestUpdate(); }

signals:
    void viewChanged();
    // Before the slide changes or closes (and before the view goes): let go
    // of the old one.
    void slideAboutToChange();
    // Any mouse press, before the view or tool handles it.
    void pressed();
    void cursorMoved(QPointF slidePos);
    void filesDropped(QStringList paths);  // local files and folders
    // Esc that neither the tool nor the view used (MainWindow leaves full screen).
    void escapePressed();
    // A right-click the tool didn't use (MainWindow shows the context menu).
    void contextMenuRequested(QPointF win, QPoint global);

protected:
    void exposeEvent(QExposeEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    bool event(QEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    struct GpuTile {
        std::unique_ptr<QRhiTexture> tex;
        std::unique_ptr<QRhiShaderResourceBindings> srb;
        quint64 bytes = 0;
        quint64 lastUsed = 0;
    };
    enum Pipe { PipeTile, PipeChannel, PipeChannelAdd, PipeChannelMax, PipeOverlay };
    struct Draw {
        TileKey key;
        float rect[4];
        float uv[2];
        QRhiShaderResourceBindings* srb = nullptr;
        Pipe pipe = PipeTile;
        int batch = -1;  // channel draws: which four of m_chanShown
    };

    // Offsets: slide-aligned (level-0 px, unscaled) to window-aligned, and back.
    QPointF turn(QPointF slideOffset) const;
    QPointF unturn(QPointF windowOffset) const;
    // Half the window's extent in level-0 px along the slide's x and y axes.
    QSizeF slideHalfExtent() const;
    // A slide-aligned rect's window rect, in GL-style clip space (x0, y0, x1, y1:
    // left, top, right, bottom of the window).
    void clipRect(const QRectF& slideRect, float out[4]) const;
    int m_rot = 0;

    void initRhi();
    void releaseRhi();
    void renderFrame();
    void record(QRhiCommandBuffer* cb, QRhiResourceUpdateBatch* u);
    void updateOverlay(QRhiResourceUpdateBatch* u);
    // Paints/uploads missing annotation tiles; appends visible ones to draws.
    void updateSlideLayer(QRhiResourceUpdateBatch* u, std::vector<Draw>* draws);
    QRect hudRect() const;
    int chooseLevel();
    std::vector<TileKey> visibleTiles(int level) const;
    void restartLoader();
    void clearTiles();
    void eraseTile(const TileKey& k);
    // Channel draws for tile position k (all visible channels loaded or
    // failed there); false if it isn't ready.
    bool appendChannelDraws(const TileKey& k, const float rect[4], const float uv[2], std::vector<Draw>* draws);
    QRhiShaderResourceBindings* channelBindings(const TileKey& pos, int batch, const std::array<QRhiTexture*, 4>& tex);

    std::shared_ptr<Slide> m_slide;
    std::unique_ptr<TileLoader> m_loader;
    Viewport m_view;
    std::optional<int> m_lastTarget;
    int m_shownTarget = 0;
    std::vector<TileKey> m_overview;
    std::deque<LoadedTile> m_pendingUploads;
    std::set<TileKey> m_pendingKeys;
    std::set<TileKey> m_failed;
    std::map<TileKey, GpuTile> m_tiles;
    quint64 m_gpuBytes = 0;
    quint64 m_frame = 0;
    quint64 m_tilesLoaded = 0;
    int m_settledFrames = 0;
    bool m_workPending = false;
    bool m_continuous = false;
    double m_lastRenderMs = 0;
    double m_lastGpuMs = 0;
    bool m_vsync = true;
    bool m_frameTiming = false;
    bool m_grab = false;
    QImage m_grabbed;

    // RHI
    std::unique_ptr<QOffscreenSurface> m_fallbackSurface;  // OpenGL only
    std::unique_ptr<QRhi> m_rhi;
    std::unique_ptr<QRhiSwapChain> m_sc;
    std::unique_ptr<QRhiRenderPassDescriptor> m_rp;
    bool m_hasSwapChain = false;
    std::unique_ptr<QRhiBuffer> m_ubuf;
    std::unique_ptr<QRhiBuffer> m_instBuf;
    std::unique_ptr<QRhiSampler> m_sampler;
    std::unique_ptr<QRhiTexture> m_dummyTex;
    std::unique_ptr<QRhiShaderResourceBindings> m_layoutSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_pipeline;        // tiles (opaque)
    std::unique_ptr<QRhiGraphicsPipeline> m_overlayPipeline; // overlay (blended)
    QString m_adapterInfo;

    // Fluorescence channels: the visible ones, in display order, with their
    // color and window in the texture's normalized units.
    struct ChanShown {
        int channel = 0;
        float rgb[3] = {0, 0, 0};
        float start = 0, end = 1;
    };
    std::vector<ChanShown> m_chanShown;
    bool m_chanMax = false;
    bool m_r8 = false, m_r16 = false;  // texture formats the GPU has
    std::unique_ptr<QRhiShaderResourceBindings> m_chanLayoutSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_chanPipeline;     // first batch (replaces)
    std::unique_ptr<QRhiGraphicsPipeline> m_chanAddPipeline;  // later batches, added
    std::unique_ptr<QRhiGraphicsPipeline> m_chanMaxPipeline;  // ... or by maximum
    struct ChanSrb {
        std::unique_ptr<QRhiShaderResourceBindings> srb;
        std::array<QRhiTexture*, 4> tex{};
        quint64 lastUsed = 0;
    };
    std::map<std::pair<TileKey, int>, ChanSrb> m_chanSrbs;  // (position, batch)

    // Overlay
    std::unique_ptr<QRhiTexture> m_overlayTex;
    std::unique_ptr<QRhiShaderResourceBindings> m_overlaySrb;
    bool m_overlayDirty = true;
    double m_overlayScale = 0, m_overlayCx = 0, m_overlayCy = 0;
    QRect m_overlayRect;  // logical

    // Slide layer tiles, keyed by (zoom step, tile x, tile y) in TileKey's
    // (level, x, y) fields; step k renders at scale 2^(k/4).
    struct AnnTile {
        std::unique_ptr<QRhiTexture> tex;
        std::unique_ptr<QRhiShaderResourceBindings> srb;
        bool stale = false;
        quint64 lastUsed = 0;
    };
    std::unique_ptr<SlideLayerPainter> m_annPainter;
    quint64 m_annGen = 0;  // bumped by every invalidation
    std::map<TileKey, AnnTile> m_annTiles;
    std::set<TileKey> m_annEmpty;
    std::optional<int> m_annShownStep;

    // Navigator
    struct Quad {
        QRectF rect;  // logical window px
        QRhiShaderResourceBindings* srb;
    };
    void appendNavigator(QRhiResourceUpdateBatch* u, std::vector<Quad>* quads);
    QPointF navToSlide(QPointF logicalPos) const;
    QImage m_navImg;
    bool m_navImgDirty = false;
    bool m_navVisible = true;
    std::unique_ptr<QRhiTexture> m_navTex;
    std::unique_ptr<QRhiShaderResourceBindings> m_navSrb;
    struct Solid {
        std::unique_ptr<QRhiTexture> tex;
        std::unique_ptr<QRhiShaderResourceBindings> srb;
    };
    Solid m_solidBox, m_solidTint, m_solidEdge;  // 1x1 premultiplied colors
    Solid m_solidBlack;  // a fluorescence slide's backdrop
    bool m_solidsUploaded = false;
    bool m_navDragging = false;
    bool m_navHover = false;
    QCursor m_cursorBeforeNav;

    // Input
    ViewTool* m_tool = nullptr;
    bool m_dragging = false;
    QPointF m_lastPos;

    // Motion: fling (inertia) and zoom animation, advanced once per frame
    // with the real frame time so they feel the same at any refresh rate.
    void applyView(const Viewport& v);  // set without stopping motion
    void advanceMotion();
    struct PanSample {
        QPointF pos;  // logical window px
        qint64 ns;
    };
    QElapsedTimer m_clock;
    std::deque<PanSample> m_panSamples;
    qint64 m_motionNs = 0;  // when motion was last advanced
    bool m_flinging = false;
    QPointF m_flingVel;     // logical px per ms, in the drag direction
    bool m_zooming = false;
    double m_zoomTarget = 1;
    QPointF m_zoomAnchorWin;    // logical window px
    QPointF m_zoomAnchorSlide;  // level-0 px kept under m_zoomAnchorWin
    bool m_atFit = false;
    quint64 m_gpuPreference = 1536ull << 20;
    quint64 m_gpuCap = 0;
    quint64 m_gpuBudget = 1536ull << 20;  // min(preference, cap)
    std::optional<std::pair<quint32, qint32>> m_adapterLuid;
    QElapsedTimer m_gpuCapClock;
    void refreshGpuCap();
};
