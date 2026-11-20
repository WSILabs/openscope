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
#pragma once

#include <QImage>
#include <QOffscreenSurface>
#include <QPointF>
#include <QWindow>
#include <rhi/qrhi.h>

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

#include "Slide.h"
#include "TileLoader.h"

class QPainter;

struct Viewport {
    double cx = 0, cy = 0;   // view centre, level-0 pixels
    double scale = 1;        // logical pixels per level-0 pixel
};

class SlideView : public QWindow {
    Q_OBJECT
public:
    SlideView();
    ~SlideView() override;

    // Takes ownership; nullptr closes the current slide.
    void setSlide(std::unique_ptr<Slide> slide);
    Slide* slide() const { return m_slide.get(); }

    Viewport viewport() const { return m_view; }
    void setViewport(const Viewport& v);
    void fitToWindow();
    void zoomAt(double factor, QPointF logicalPos);
    void centerOn(double x, double y);

    bool setColorManagement(bool on);
    int targetLevel() const { return m_shownTarget; }
    size_t backlog() const;
    quint64 tilesLoaded() const { return m_tilesLoaded; }
    bool settled() const { return m_settledFrames >= 3; }
    QString adapterInfo() const { return m_adapterInfo; }
    // CPU time of the last frame's recording, ms.
    double lastRenderMs() const { return m_lastRenderMs; }

    // Level-0 position under a logical window position.
    QPointF toSlide(QPointF logicalPos) const;

    // Overlay painted with QPainter over the slide, in logical window
    // coordinates, limited to the rect overlayRect returns (keep it small:
    // it's repainted and uploaded whenever the scale or window size changes,
    // or on invalidateOverlay()).
    std::function<void(QPainter&, const SlideView&)> paintOverlay;
    std::function<QRect(const SlideView&)> overlayRect;
    void invalidateOverlay();

    // Called after every rendered frame (benchmarks drive the view from it).
    std::function<void()> onFrame;
    // Keep rendering continuously (benchmarks).
    void setContinuous(bool on);
    void requestRender() { requestUpdate(); }

signals:
    void viewChanged();
    void cursorMoved(QPointF slidePos);
    void fileDropped(QString path);

protected:
    void exposeEvent(QExposeEvent*) override;
    bool event(QEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    struct GpuTile {
        std::unique_ptr<QRhiTexture> tex;
        std::unique_ptr<QRhiShaderResourceBindings> srb;
        quint64 bytes = 0;
        quint64 lastUsed = 0;
    };
    struct Draw {
        TileKey key;
        float rect[4];
        float uv[2];
    };

    void initRhi();
    void releaseRhi();
    void renderFrame();
    void record(QRhiCommandBuffer* cb, QRhiResourceUpdateBatch* u);
    void updateOverlay(QRhiResourceUpdateBatch* u);
    int chooseLevel();
    std::vector<TileKey> visibleTiles(int level) const;
    void restartLoader();
    void clearTiles();

    std::unique_ptr<Slide> m_slide;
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

    // Overlay
    std::unique_ptr<QRhiTexture> m_overlayTex;
    std::unique_ptr<QRhiShaderResourceBindings> m_overlaySrb;
    bool m_overlayDirty = true;
    double m_overlayScale = 0;
    QRect m_overlayRect;  // logical

    // Input
    bool m_dragging = false;
    QPointF m_lastPos;
};
