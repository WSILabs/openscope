#include "SlideView.h"
#include "GpuMemory.h"

#include <QDropEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QKeyEvent>
#include <QMetaObject>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPlatformSurfaceEvent>
#include <QPointer>
#include <QWheelEvent>
#include <rhi/qshader.h>

#include <algorithm>
#include <cmath>
#include <thread>

namespace {

// Bytes of decoded tiles uploaded to the GPU per frame, at most
// (OPENSCOPE_UPLOAD_MB overrides).
constexpr qint64 kUploadBudget = 24ll << 20;
constexpr int kMaxDraws = 8192;

// Fling, after wsi-viewer: velocity from the last ~100 ms of the drag, then
// x0.92 per 60 Hz frame (scaled by the real frame time). Thresholds are in
// logical px per ms, so they don't depend on zoom.
constexpr qint64 kFlingWindowNs = 100'000'000;  // samples used for velocity
constexpr qint64 kFlingHoldNs = 40'000'000;     // still this long before release: no fling
constexpr double kFlingFriction = 0.92;
constexpr double kFlingStart = 0.1;   // px/ms (100 px/s)
constexpr double kFlingStop = 0.02;   // px/ms
constexpr double kFlingMax = 8.0;     // px/ms
// Zoom animation, after wsi-viewer: close 30% of the (log) gap per 60 Hz
// frame, about 150 ms to settle; jumps of 3+ octaves aren't animated.
constexpr double kZoomEase = 0.3;
constexpr double kFrameMs = 1000.0 / 60.0;
// Room after the slide tiles for annotation tiles, navigator and HUD quads.
constexpr int kExtraInstances = 2048;
// Slide layer tile edge, logical px; and how many to keep.
constexpr int kAnnTile = 256;
constexpr size_t kAnnTileCache = 256;

double annStepScale(int step) { return std::pow(2.0, step / 4.0); }

// Per-instance vertex data for one quad (see shaders/tile.vert); channel
// draws also use info, col and end (shaders/channel.vert).
struct TileInstance {
    float rect[4];
    float uv[4];
    float info[4];
    float col[4][4];
    float end[4];
};

// A channel tile's texture: R8 / R16 when the GPU has them, else widened
// (16-bit to 8 keeps the same normalized scale, so windows still apply).
QImage channelUploadImage(const QImage& img, bool r8, bool r16, QRhiTexture::Format* fmt) {
    if (img.format() == QImage::Format_Grayscale16 && r16) {
        *fmt = QRhiTexture::R16;
        return img;
    }
    QImage g = img.format() == QImage::Format_Grayscale8 ? img : img.convertToFormat(QImage::Format_Grayscale8);
    if (r8) {
        *fmt = QRhiTexture::R8;
        return g;
    }
    *fmt = QRhiTexture::RGBA8;
    return g.convertToFormat(QImage::Format_RGBA8888);
}

enum class Backend { D3D11, D3D12, Metal, OpenGL };

// OPENSCOPE_RHI=d3d11|d3d12|opengl (default: D3D11 on Windows, Metal on
// macOS, OpenGL elsewhere).
Backend chosenBackend() {
    const QByteArray api = qgetenv("OPENSCOPE_RHI");
#ifdef Q_OS_WIN
    if (api == "d3d12") return Backend::D3D12;
#endif
    if (api == "opengl") return Backend::OpenGL;
#if defined(Q_OS_WIN)
    return Backend::D3D11;
#elif defined(Q_OS_MACOS) && QT_CONFIG(metal)
    return Backend::Metal;
#else
    return Backend::OpenGL;
#endif
}

QShader loadShader(const QString& name) {
    QFile f(name);
    QShader sh = f.open(QIODevice::ReadOnly) ? QShader::fromSerialized(f.readAll()) : QShader();
    if (!sh.isValid()) qFatal("couldn't load shader %s", qPrintable(name));
    return sh;
}

template <typename T>
void mustCreate(T* r, const char* what) {
    if (!r->create()) qFatal("couldn't create %s", what);
}

int decodeThreads() {
    int n = int(std::thread::hardware_concurrency()) - 1;
    return std::clamp(n, 2, 16);
}

}  // namespace

SlideView::SlideView() {
    switch (chosenBackend()) {
    case Backend::D3D11:
    case Backend::D3D12: setSurfaceType(QSurface::Direct3DSurface); break;
    case Backend::Metal: setSurfaceType(QSurface::MetalSurface); break;
    case Backend::OpenGL: setSurfaceType(QSurface::OpenGLSurface); break;
    }
    m_clock.start();
}

SlideView::~SlideView() {
    emit slideAboutToChange();  // tools reading it let go
    m_loader.reset();  // join workers before the slide goes away
    m_annPainter.reset();
    releaseRhi();
}

// ---- slide and view state -------------------------------------------------

void SlideView::setSlide(std::unique_ptr<Slide> slide) {
    emit slideAboutToChange();
    stopMotion();
    m_atFit = false;
    m_loader.reset();
    clearTiles();
    m_annTiles.clear();
    m_annEmpty.clear();
    m_annShownStep.reset();
    ++m_annGen;
    m_slide = std::move(slide);
    m_lastTarget.reset();
    m_overview.clear();
    m_tilesLoaded = 0;
    if (m_slide) {
        const int top = m_slide->overviewLevel();
        const LevelInfo& l = m_slide->levels()[top];
        for (int y = 0; y < l.gridH; ++y)
            for (int x = 0; x < l.gridW; ++x) m_overview.push_back({top, x, y});
        restartLoader();
        fitToWindow();
    }
    channelsChanged();
    invalidateOverlay();
    emit viewChanged();
}

void SlideView::channelsChanged() {
    m_chanShown.clear();
    if (m_slide && m_slide->isFluorescence()) {
        const auto& info = m_slide->channels();
        for (const ChannelDisplay& d : m_slide->display()) {
            if (!d.visible || d.channel < 0 || d.channel >= int(info.size())) continue;
            const double unit = info[size_t(d.channel)].bits == 16 ? 65535.0 : 255.0;
            ChanShown c;
            c.channel = d.channel;
            c.rgb[0] = float(d.color.redF());
            c.rgb[1] = float(d.color.greenF());
            c.rgb[2] = float(d.color.blueF());
            c.start = float(d.start / unit);
            c.end = float(d.end / unit);
            m_chanShown.push_back(c);
        }
        m_chanMax = m_slide->combine() == ChannelCombine::Max;
    }
    requestUpdate();
}

void SlideView::restartLoader() {
    m_loader.reset();
    if (!m_slide) return;
    QPointer<SlideView> self(this);
    m_loader = std::make_unique<TileLoader>(m_slide.get(), decodeThreads(), [self] {
        QMetaObject::invokeMethod(self, [self] { if (self) self->requestUpdate(); }, Qt::QueuedConnection);
    });
}

void SlideView::eraseTile(const TileKey& k) {
    auto it = m_tiles.find(k);
    if (it == m_tiles.end()) return;
    m_gpuBytes -= it->second.bytes;
    m_tiles.erase(it);
    // Bindings that sampled it go too (a new texture could reuse its address).
    if (k.channel >= 0) {
        const TileKey pos = k.position();
        for (auto s = m_chanSrbs.lower_bound({pos, 0}); s != m_chanSrbs.end() && s->first.first == pos;) s = m_chanSrbs.erase(s);
    }
}

void SlideView::clearTiles() {
    m_chanSrbs.clear();
    m_tiles.clear();
    m_gpuBytes = 0;
    m_pendingUploads.clear();
    m_pendingKeys.clear();
    m_failed.clear();
}

bool SlideView::setColorManagement(bool on) {
    if (!m_slide) return false;
    // Stop the workers first so no tile decoded with the old setting arrives.
    m_loader.reset();
    const bool active = m_slide->setColorManagement(on);
    clearTiles();
    restartLoader();
    requestUpdate();
    return active;
}

void SlideView::setViewport(const Viewport& v) {
    stopMotion();
    m_atFit = false;
    applyView(v);
}

void SlideView::applyView(const Viewport& v) {
    m_view = v;
    requestUpdate();
    emit viewChanged();
}

void SlideView::stopMotion() {
    m_flinging = false;
    m_zooming = false;
    m_panSamples.clear();
}

void SlideView::setGpuBudget(quint64 bytes) {
    m_gpuPreference = bytes;
    m_gpuBudget = m_gpuCap ? std::min(bytes, m_gpuCap) : bytes;
    requestUpdate();  // evicts on the next frame if now over
}

// Past the memory the GPU works from (GpuMemoryInfo::working) the driver
// pages textures and frames stall for seconds: a 4 GB cache on a Ryzen
// 5700U, whose carve-out is 3 GB, stalled from about 2.9 GB of process
// usage, with up to 6 s frames. The cache gets three quarters of it, less
// everything else of ours (swapchain, buffers, the driver's padding of
// tiles), rechecked every couple of seconds as usage moves.
void SlideView::refreshGpuCap() {
    if (!m_adapterLuid) return;
    m_gpuCapClock.start();
    const std::optional<GpuMemoryInfo> mem = queryGpuMemory(m_adapterLuid->first, m_adapterLuid->second);
    if (!mem) return;
    const quint64 limit = mem->working() / 4 * 3;
    const quint64 others = mem->usage > m_gpuBytes ? mem->usage - m_gpuBytes : 0;
    constexpr quint64 kFloor = 256ull << 20;
    m_gpuCap = std::max(kFloor, limit > others ? limit - others : 0);
    m_gpuBudget = std::min(m_gpuPreference, m_gpuCap);
}

static double fitScale(QSizeF slide, double w, double h, int rot = 0) {
    if (rot == 90 || rot == 270) slide.transpose();  // shown on its side
    return std::min(qMax(1.0, w) / slide.width(), qMax(1.0, h) / slide.height());
}

void SlideView::fitToWindow() {
    if (!m_slide) return;
    const QSizeF s = m_slide->size();
    setViewport({s.width() / 2, s.height() / 2, 0.95 * fitScale(s, width(), height(), m_rot)});
    m_atFit = true;
}

double SlideView::minScale() const {
    if (!m_slide) return 0.002;
    return std::min(0.5 * fitScale(m_slide->size(), width(), height(), m_rot), kMaxScale);
}

void SlideView::zoomAt(double factor, QPointF p) { zoomTo(targetScale() * factor, p); }

void SlideView::zoomTo(double scale, QPointF p) {
    if (!m_slide) return;
    const double s = std::clamp(scale, minScale(), kMaxScale);
    m_flinging = false;
    m_atFit = false;
    // Re-anchor on every step at the point now under the cursor (the
    // animation's current scale), so a zoom that's still running carries on
    // smoothly from where it is.
    m_zoomAnchorWin = p;
    m_zoomAnchorSlide = toSlide(p);
    if (!smoothZoom || !isExposed() || std::abs(std::log2(s / m_view.scale)) >= 3) {
        m_zooming = false;
        const QPointF d = unturn(p - QPointF(width() / 2.0, height() / 2.0)) / s;
        applyView({m_zoomAnchorSlide.x() - d.x(), m_zoomAnchorSlide.y() - d.y(), s});
        return;
    }
    if (!m_zooming) m_motionNs = m_clock.nsecsElapsed();
    m_zooming = true;
    m_zoomTarget = s;
    requestUpdate();
}

void SlideView::advanceMotion() {
    if (!m_flinging && !m_zooming) return;
    const qint64 now = m_clock.nsecsElapsed();
    // Real frame time, capped so a stall doesn't turn into a jump.
    const double dt = std::clamp(double(now - m_motionNs) / 1e6, 0.0, 50.0);
    m_motionNs = now;
    const double frames = dt / kFrameMs;
    Viewport v = m_view;
    if (m_flinging) {
        const QPointF d = unturn(m_flingVel) * dt / v.scale;
        v.cx -= d.x();
        v.cy -= d.y();
        m_flingVel *= std::pow(kFlingFriction, frames);
        if (std::hypot(m_flingVel.x(), m_flingVel.y()) < kFlingStop) m_flinging = false;
    }
    if (m_zooming) {
        const double gap = std::log(m_zoomTarget / v.scale);
        const double a = 1 - std::pow(1 - kZoomEase, frames);
        v.scale = std::abs(gap) < 0.005 ? m_zoomTarget : v.scale * std::exp(gap * a);
        if (v.scale == m_zoomTarget) m_zooming = false;
        const QPointF d = unturn(m_zoomAnchorWin - QPointF(width() / 2.0, height() / 2.0)) / v.scale;
        v.cx = m_zoomAnchorSlide.x() - d.x();
        v.cy = m_zoomAnchorSlide.y() - d.y();
    }
    applyView(v);
}

void SlideView::centerOn(double x, double y) { setViewport({x, y, m_view.scale}); }

QPointF SlideView::turn(QPointF d) const {
    switch (m_rot) {
    case 90: return {-d.y(), d.x()};
    case 180: return {-d.x(), -d.y()};
    case 270: return {d.y(), -d.x()};
    default: return d;
    }
}

QPointF SlideView::unturn(QPointF d) const {
    switch (m_rot) {
    case 90: return {d.y(), -d.x()};
    case 180: return {-d.x(), -d.y()};
    case 270: return {-d.y(), d.x()};
    default: return d;
    }
}

QSizeF SlideView::slideHalfExtent() const {
    QSizeF s(width() / 2.0 / m_view.scale, height() / 2.0 / m_view.scale);
    if (m_rot == 90 || m_rot == 270) s.transpose();
    return s;
}

QPointF SlideView::toSlide(QPointF p) const {
    return QPointF(m_view.cx, m_view.cy) + unturn(p - QPointF(width() / 2.0, height() / 2.0)) / m_view.scale;
}

QPointF SlideView::toWindow(QPointF s) const {
    return QPointF(width() / 2.0, height() / 2.0) + turn(s - QPointF(m_view.cx, m_view.cy)) * m_view.scale;
}

void SlideView::clipRect(const QRectF& r, float out[4]) const {
    const QRectF w = QRectF(toWindow(r.topLeft()), toWindow(r.bottomRight())).normalized();
    const double cw = width(), ch = height();
    out[0] = float(w.left() / cw * 2 - 1);
    out[1] = float(1 - w.top() / ch * 2);
    out[2] = float(w.right() / cw * 2 - 1);
    out[3] = float(1 - w.bottom() / ch * 2);
}

void SlideView::setRotation(int degrees) {
    const int r = ((degrees % 360) + 360) % 360 / 90 * 90;
    if (r == m_rot) return;
    const bool fitted = m_atFit;
    m_rot = r;
    m_navImgDirty = true;  // the navigator's thumbnail turns too
    invalidateSlideLayer();  // labels in it are drawn upright for the rotation
    invalidateOverlay();
    if (fitted) fitToWindow();
    else applyView(m_view);
}

size_t SlideView::backlog() const {
    if (!m_loader) return 0;
    auto [q, f] = m_loader->backlog();
    return q + f + m_pendingUploads.size();
}

void SlideView::invalidateOverlay() {
    m_overlayDirty = true;
    requestUpdate();
}

void SlideView::invalidateSlideLayer(const QRectF& area) {
    ++m_annGen;
    if (area.isNull()) {
        m_annEmpty.clear();
        for (auto& [k, t] : m_annTiles) t.stale = true;
    } else {
        auto touches = [&](const TileKey& k) {
            const double s = annStepScale(k.level), T = kAnnTile / s, m = slideLayerMargin / s;
            return QRectF(k.x * T - m, k.y * T - m, T + 2 * m, T + 2 * m).intersects(area.adjusted(-1, -1, 1, 1));
        };
        for (auto it = m_annEmpty.begin(); it != m_annEmpty.end();) it = touches(*it) ? m_annEmpty.erase(it) : std::next(it);
        for (auto& [k, t] : m_annTiles)
            if (touches(k)) t.stale = true;
    }
    requestUpdate();
}

QImage SlideView::grabFrame() {
    m_grabbed = QImage();
    if (!isExposed() || !m_rhi) return {};
    m_grab = true;
    renderFrame();
    m_grab = false;
    return m_grabbed;
}

void SlideView::setContinuous(bool on) {
    m_continuous = on;
    requestUpdate();
}

int SlideView::chooseLevel() {
    const auto& levels = m_slide->levels();
    const int max = int(levels.size()) - 1;
    const double desired = 1.0 / m_view.scale;
    double cont = max;
    if (desired <= levels[0].downsample) {
        cont = 0;
    } else {
        for (int l = 0; l < max; ++l) {
            const double d0 = levels[l].downsample, d1 = levels[l + 1].downsample;
            if (desired <= d1) {
                const double t = (std::log2(desired) - std::log2(d0)) / (std::log2(d1) - std::log2(d0));
                cont = l + std::clamp(t, 0.0, 1.0);
                break;
            }
        }
    }
    const double clamped = std::clamp(cont, 0.0, double(max));
    const double deadband = 0.15;
    int next;
    if (!m_lastTarget) {
        next = int(std::floor(clamped));
    } else {
        const int last = *m_lastTarget;
        next = (clamped > last + 1 + deadband || (clamped >= max && last < max) || clamped < last - deadband) ? int(std::floor(clamped)) : last;
    }
    m_lastTarget = next;
    return next;
}

std::vector<TileKey> SlideView::visibleTiles(int level) const {
    const LevelInfo& l = m_slide->levels()[level];
    const QSizeF half = slideHalfExtent();
    const double halfW = half.width(), halfH = half.height();
    const double tw = l.tileW * l.downsample, th = l.tileH * l.downsample;
    const int x0 = std::max(0, int(std::floor((m_view.cx - halfW) / tw)));
    const int x1 = std::min(l.gridW - 1, int(std::ceil((m_view.cx + halfW) / tw)) - 1);
    const int y0 = std::max(0, int(std::floor((m_view.cy - halfH) / th)));
    const int y1 = std::min(l.gridH - 1, int(std::ceil((m_view.cy + halfH) / th)) - 1);
    std::vector<TileKey> out;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) out.push_back({level, x, y});
    auto dist = [&](const TileKey& k) {
        const double dx = (k.x + 0.5) * tw - m_view.cx, dy = (k.y + 0.5) * th - m_view.cy;
        return dx * dx + dy * dy;
    };
    std::sort(out.begin(), out.end(), [&](const TileKey& a, const TileKey& b) { return dist(a) < dist(b); });
    return out;
}

// ---- RHI setup ------------------------------------------------------------

void SlideView::initRhi() {
    const Backend be = chosenBackend();
    QRhi::Flags flags;
    if (m_frameTiming) flags |= QRhi::EnableTimestamps;
    switch (be) {
#ifdef Q_OS_WIN
    case Backend::D3D11: {
        QRhiD3D11InitParams params;
        params.enableDebugLayer = qEnvironmentVariableIntValue("OPENSCOPE_RHI_DEBUG");
        m_rhi.reset(QRhi::create(QRhi::D3D11, &params, flags));
        break;
    }
    case Backend::D3D12: {
        QRhiD3D12InitParams params;
        params.enableDebugLayer = qEnvironmentVariableIntValue("OPENSCOPE_RHI_DEBUG");
        m_rhi.reset(QRhi::create(QRhi::D3D12, &params, flags));
        break;
    }
#else
    case Backend::D3D11:
    case Backend::D3D12:
#endif
#if defined(Q_OS_MACOS) && QT_CONFIG(metal)
    case Backend::Metal: {
        QRhiMetalInitParams params;
        m_rhi.reset(QRhi::create(QRhi::Metal, &params, flags));
        break;
    }
#else
    case Backend::Metal:
#endif
    case Backend::OpenGL: {
        m_fallbackSurface.reset(QRhiGles2InitParams::newFallbackSurface());
        QRhiGles2InitParams params;
        params.fallbackSurface = m_fallbackSurface.get();
        params.window = this;
        m_rhi.reset(QRhi::create(QRhi::OpenGLES2, &params, flags));
        break;
    }
    }
    if (!m_rhi) qFatal("couldn't create the GPU device (QRhi)");
    m_adapterInfo = QString::fromLatin1(m_rhi->backendName()) + QStringLiteral(" / ") + QString::fromUtf8(m_rhi->driverInfo().deviceName);
#ifdef Q_OS_WIN
    if (m_rhi->backend() == QRhi::D3D11) {
        const auto* h = static_cast<const QRhiD3D11NativeHandles*>(m_rhi->nativeHandles());
        if (h) m_adapterLuid = {h->adapterLuidLow, h->adapterLuidHigh};
    } else if (m_rhi->backend() == QRhi::D3D12) {
        const auto* h = static_cast<const QRhiD3D12NativeHandles*>(m_rhi->nativeHandles());
        if (h) m_adapterLuid = {h->adapterLuidLow, h->adapterLuidHigh};
    }
#endif
    refreshGpuCap();

    m_sc.reset(m_rhi->newSwapChain());
    m_sc->setWindow(this);
    QRhiSwapChain::Flags scFlags = QRhiSwapChain::UsedAsTransferSource;  // grabFrame
    if (!m_vsync) scFlags |= QRhiSwapChain::NoVSync;
    m_sc->setFlags(scFlags);
    m_rp.reset(m_sc->newCompatibleRenderPassDescriptor());
    m_sc->setRenderPassDescriptor(m_rp.get());

    // One small uniform buffer (the clip-space correction matrix) and a
    // per-instance vertex buffer with each quad's rect and uv. (Per-draw
    // uniforms in one big buffer would exceed D3D11's 64 KB limit.)
    m_ubuf.reset(m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 64));
    mustCreate(m_ubuf.get(), "uniform buffer");
    m_instBuf.reset(m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, sizeof(TileInstance) * (kMaxDraws + kExtraInstances)));
    mustCreate(m_instBuf.get(), "instance buffer");
    m_sampler.reset(m_rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::Linear,
                                      QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
    mustCreate(m_sampler.get(), "sampler");
    m_dummyTex.reset(m_rhi->newTexture(QRhiTexture::RGBA8, QSize(1, 1)));
    mustCreate(m_dummyTex.get(), "texture");
    m_layoutSrb.reset(m_rhi->newShaderResourceBindings());
    m_layoutSrb->setBindings({
        QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, m_ubuf.get()),
        QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, m_dummyTex.get(), m_sampler.get()),
    });
    mustCreate(m_layoutSrb.get(), "shader resource bindings");

    QRhiVertexInputLayout input;
    input.setBindings({QRhiVertexInputBinding(sizeof(TileInstance), QRhiVertexInputBinding::PerInstance)});
    input.setAttributes({
        QRhiVertexInputAttribute(0, 0, QRhiVertexInputAttribute::Float4, offsetof(TileInstance, rect)),
        QRhiVertexInputAttribute(0, 1, QRhiVertexInputAttribute::Float4, offsetof(TileInstance, uv)),
    });
    const QShader vs = loadShader(QStringLiteral(":/shaders/shaders/tile.vert.qsb"));
    const QShader fs = loadShader(QStringLiteral(":/shaders/shaders/tile.frag.qsb"));
    auto makePipeline = [&](bool blend) {
        std::unique_ptr<QRhiGraphicsPipeline> p(m_rhi->newGraphicsPipeline());
        p->setShaderStages({{QRhiShaderStage::Vertex, vs}, {QRhiShaderStage::Fragment, fs}});
        p->setVertexInputLayout(input);
        p->setShaderResourceBindings(m_layoutSrb.get());
        p->setRenderPassDescriptor(m_rp.get());
        if (blend) {
            // Premultiplied alpha (QImage::Format_RGBA8888_Premultiplied).
            QRhiGraphicsPipeline::TargetBlend b;
            b.enable = true;
            b.srcColor = QRhiGraphicsPipeline::One;
            b.dstColor = QRhiGraphicsPipeline::OneMinusSrcAlpha;
            b.srcAlpha = QRhiGraphicsPipeline::One;
            b.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;
            p->setTargetBlends({b});
        }
        mustCreate(p.get(), "graphics pipeline");
        return p;
    };
    m_pipeline = makePipeline(false);
    m_overlayPipeline = makePipeline(true);

    // Fluorescence channels: four textures per draw, blended across batches.
    m_r8 = m_rhi->isTextureFormatSupported(QRhiTexture::R8);
    m_r16 = m_rhi->isTextureFormatSupported(QRhiTexture::R16);
    m_chanLayoutSrb.reset(m_rhi->newShaderResourceBindings());
    m_chanLayoutSrb->setBindings({
        QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, m_ubuf.get()),
        QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, m_dummyTex.get(), m_sampler.get()),
        QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage, m_dummyTex.get(), m_sampler.get()),
        QRhiShaderResourceBinding::sampledTexture(3, QRhiShaderResourceBinding::FragmentStage, m_dummyTex.get(), m_sampler.get()),
        QRhiShaderResourceBinding::sampledTexture(4, QRhiShaderResourceBinding::FragmentStage, m_dummyTex.get(), m_sampler.get()),
    });
    mustCreate(m_chanLayoutSrb.get(), "channel bindings");
    {
        QRhiVertexInputLayout chanInput;
        chanInput.setBindings({QRhiVertexInputBinding(sizeof(TileInstance), QRhiVertexInputBinding::PerInstance)});
        chanInput.setAttributes({
            QRhiVertexInputAttribute(0, 0, QRhiVertexInputAttribute::Float4, offsetof(TileInstance, rect)),
            QRhiVertexInputAttribute(0, 1, QRhiVertexInputAttribute::Float4, offsetof(TileInstance, uv)),
            QRhiVertexInputAttribute(0, 2, QRhiVertexInputAttribute::Float4, offsetof(TileInstance, info)),
            QRhiVertexInputAttribute(0, 3, QRhiVertexInputAttribute::Float4, offsetof(TileInstance, col)),
            QRhiVertexInputAttribute(0, 4, QRhiVertexInputAttribute::Float4, offsetof(TileInstance, col) + 4 * sizeof(float)),
            QRhiVertexInputAttribute(0, 5, QRhiVertexInputAttribute::Float4, offsetof(TileInstance, col) + 8 * sizeof(float)),
            QRhiVertexInputAttribute(0, 6, QRhiVertexInputAttribute::Float4, offsetof(TileInstance, col) + 12 * sizeof(float)),
            QRhiVertexInputAttribute(0, 7, QRhiVertexInputAttribute::Float4, offsetof(TileInstance, end)),
        });
        const QShader cvs = loadShader(QStringLiteral(":/shaders/shaders/channel.vert.qsb"));
        const QShader cfs = loadShader(QStringLiteral(":/shaders/shaders/channel.frag.qsb"));
        auto makeChan = [&](int blend) {  // 0 replace, 1 add, 2 max
            std::unique_ptr<QRhiGraphicsPipeline> p(m_rhi->newGraphicsPipeline());
            p->setShaderStages({{QRhiShaderStage::Vertex, cvs}, {QRhiShaderStage::Fragment, cfs}});
            p->setVertexInputLayout(chanInput);
            p->setShaderResourceBindings(m_chanLayoutSrb.get());
            p->setRenderPassDescriptor(m_rp.get());
            if (blend) {
                QRhiGraphicsPipeline::TargetBlend b;
                b.enable = true;
                b.srcColor = b.dstColor = b.srcAlpha = b.dstAlpha = QRhiGraphicsPipeline::One;
                b.opColor = b.opAlpha = blend == 2 ? QRhiGraphicsPipeline::Max : QRhiGraphicsPipeline::Add;
                p->setTargetBlends({b});
            }
            mustCreate(p.get(), "channel pipeline");
            return p;
        };
        m_chanPipeline = makeChan(0);
        m_chanAddPipeline = makeChan(1);
        m_chanMaxPipeline = makeChan(2);
    }

    for (Solid* sol : {&m_solidBox, &m_solidTint, &m_solidEdge, &m_solidBlack}) {
        sol->tex.reset(m_rhi->newTexture(QRhiTexture::RGBA8, QSize(1, 1)));
        mustCreate(sol->tex.get(), "texture");
        sol->srb.reset(m_rhi->newShaderResourceBindings());
        sol->srb->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, m_ubuf.get()),
            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, sol->tex.get(), m_sampler.get()),
        });
        mustCreate(sol->srb.get(), "bindings");
    }
    m_solidsUploaded = false;
}

void SlideView::releaseRhi() {
    // Resources must go before the QRhi that created them.
    m_chanSrbs.clear();
    m_tiles.clear();
    m_annTiles.clear();
    m_gpuBytes = 0;
    m_chanPipeline.reset();
    m_chanAddPipeline.reset();
    m_chanMaxPipeline.reset();
    m_chanLayoutSrb.reset();
    m_overlaySrb.reset();
    m_overlayTex.reset();
    m_navSrb.reset();
    m_navTex.reset();
    m_navImgDirty = !m_navImg.isNull();
    for (Solid* sol : {&m_solidBox, &m_solidTint, &m_solidEdge, &m_solidBlack}) {
        sol->srb.reset();
        sol->tex.reset();
    }
    m_overlayPipeline.reset();
    m_pipeline.reset();
    m_layoutSrb.reset();
    m_dummyTex.reset();
    m_sampler.reset();
    m_instBuf.reset();
    m_ubuf.reset();
    m_rp.reset();
    m_sc.reset();
    m_hasSwapChain = false;
    m_rhi.reset();
    m_fallbackSurface.reset();
}

void SlideView::resizeEvent(QResizeEvent*) {
    if (m_atFit) fitToWindow();
}

void SlideView::exposeEvent(QExposeEvent*) {
    if (isExposed() && !m_rhi) initRhi();
    if (isExposed() && m_rhi && (!m_hasSwapChain || m_sc->currentPixelSize() != m_sc->surfacePixelSize())) {
        m_hasSwapChain = m_sc->createOrResize();
        m_overlayDirty = true;
    }
    if (isExposed()) renderFrame();
}

bool SlideView::event(QEvent* e) {
    switch (e->type()) {
    case QEvent::UpdateRequest:
        renderFrame();
        return true;
    case QEvent::PlatformSurface:
        // The native window is going away: release the swapchain first.
        if (static_cast<QPlatformSurfaceEvent*>(e)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
            m_sc.reset();
            m_hasSwapChain = false;
        }
        break;
    case QEvent::Leave:
        if (m_tool) m_tool->leave();
        break;
    case QEvent::DragEnter: {
        auto* de = static_cast<QDragEnterEvent*>(e);
        if (de->mimeData()->hasUrls()) de->acceptProposedAction();
        return true;
    }
    case QEvent::Drop: {
        auto* de = static_cast<QDropEvent*>(e);
        const auto urls = de->mimeData()->urls();
        QStringList paths;
        for (const QUrl& u : urls)
            if (u.isLocalFile()) paths << u.toLocalFile();
        if (!paths.isEmpty()) emit filesDropped(paths);
        return true;
    }
    default:
        break;
    }
    return QWindow::event(e);
}

// ---- frame ----------------------------------------------------------------

void SlideView::renderFrame() {
    if (!m_rhi || !m_sc || !isExposed()) return;
    if (!m_hasSwapChain || m_sc->currentPixelSize() != m_sc->surfacePixelSize()) {
        m_hasSwapChain = m_sc->createOrResize();
        m_overlayDirty = true;
        if (!m_hasSwapChain) return;
    }
    QRhi::FrameOpResult r = m_rhi->beginFrame(m_sc.get());
    if (r == QRhi::FrameOpSwapChainOutOfDate) {
        m_hasSwapChain = m_sc->createOrResize();
        if (!m_hasSwapChain) return;
        r = m_rhi->beginFrame(m_sc.get());
    }
    if (r != QRhi::FrameOpSuccess) {
        requestUpdate();
        return;
    }
    if (m_frameTiming) m_lastGpuMs = m_sc->currentFrameCommandBuffer()->lastCompletedGpuTime() * 1000.0;
    advanceMotion();
    QElapsedTimer cpu;
    cpu.start();
    QRhiResourceUpdateBatch* u = m_rhi->nextResourceUpdateBatch();
    record(m_sc->currentFrameCommandBuffer(), u);
    m_lastRenderMs = double(cpu.nsecsElapsed()) / 1e6;
    QRhiReadbackResult grab;
    if (m_grab) {
        QRhiResourceUpdateBatch* rb = m_rhi->nextResourceUpdateBatch();
        rb->readBackTexture(QRhiReadbackDescription(), &grab);  // the back buffer
        m_sc->currentFrameCommandBuffer()->resourceUpdate(rb);
    }
    m_rhi->endFrame(m_sc.get());  // presents; blocks on vsync when the queue is full (unless NoVSync)
    if (m_grab) {
        if (grab.data.isEmpty()) m_rhi->finish();
        const QImage::Format f = grab.format == QRhiTexture::BGRA8 ? QImage::Format_ARGB32 : QImage::Format_RGBA8888;
        const QImage img(reinterpret_cast<const uchar*>(grab.data.constData()), grab.pixelSize.width(), grab.pixelSize.height(), f);
        m_grabbed = (m_rhi->isYUpInFramebuffer() ? img.flipped() : img.copy()).convertToFormat(QImage::Format_RGB32);
    }

    if (onFrame) onFrame();
    if (m_continuous || m_workPending || m_settledFrames < 3 || m_flinging || m_zooming) requestUpdate();
}

QRect SlideView::hudRect() const {
    QRect r = paintOverlay ? (overlayRect ? overlayRect(*this) : QRect(0, 0, width(), height())) : QRect();
    if (m_tool) r = r.united(m_tool->previewRect());
    return r.intersected(QRect(0, 0, width(), height()));
}

void SlideView::updateOverlay(QRhiResourceUpdateBatch* u) {
    const QRect rect = hudRect();
    if (rect.isEmpty()) {
        m_overlaySrb.reset();
        m_overlayTex.reset();
        return;
    }
    // The tool's preview (shapes in progress, edit handles) is anchored to the
    // slide, so it also follows panning; the rest of the HUD isn't.
    const bool toolPreview = m_tool && !m_tool->previewRect().isEmpty();
    const bool moved = toolPreview && (m_overlayCx != m_view.cx || m_overlayCy != m_view.cy);
    if (!m_overlayDirty && !moved && m_overlayScale == m_view.scale && m_overlayRect == rect && m_overlayTex) return;
    const qreal dpr = devicePixelRatio();
    const QSize px = (QSizeF(rect.size()) * dpr).toSize();
    QImage img(px, QImage::Format_RGBA8888_Premultiplied);
    img.setDevicePixelRatio(dpr);
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(-rect.topLeft());
        if (paintOverlay) paintOverlay(p, *this);
        if (m_tool) m_tool->paintPreview(p);
    }
    if (!m_overlayTex || m_overlayTex->pixelSize() != px) {
        m_overlayTex.reset(m_rhi->newTexture(QRhiTexture::RGBA8, px));
        mustCreate(m_overlayTex.get(), "overlay texture");
        m_overlaySrb.reset(m_rhi->newShaderResourceBindings());
        m_overlaySrb->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, m_ubuf.get()),
            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, m_overlayTex.get(), m_sampler.get()),
        });
        mustCreate(m_overlaySrb.get(), "overlay bindings");
    }
    u->uploadTexture(m_overlayTex.get(), img);
    m_overlayDirty = false;
    m_overlayScale = m_view.scale;
    m_overlayCx = m_view.cx;
    m_overlayCy = m_view.cy;
    m_overlayRect = rect;

}

void SlideView::record(QRhiCommandBuffer* cb, QRhiResourceUpdateBatch* u) {
    ++m_frame;
    const QSize px = m_sc->currentPixelSize();
    std::vector<Draw> draws;
    bool wantedEmpty = true;
    m_workPending = false;

    if (m_slide) {
        // Take decoded tiles; upload within the per-frame budget.
        for (auto& t : m_loader->takeResults()) {
            if (t.image.isNull()) {
                if (m_failed.empty()) qWarning("tile %d/%d/%d: %s", t.key.level, t.key.x, t.key.y, qPrintable(t.error));
                m_failed.insert(t.key);
            } else {
                m_pendingKeys.insert(t.key);
                m_pendingUploads.push_back(std::move(t));
            }
        }
        static const qint64 uploadBudget = qEnvironmentVariableIsSet("OPENSCOPE_UPLOAD_MB")
                                               ? qint64(qEnvironmentVariableIntValue("OPENSCOPE_UPLOAD_MB")) << 20
                                               : kUploadBudget;
        qint64 budget = uploadBudget;
        while (budget > 0 && !m_pendingUploads.empty()) {
            LoadedTile t = std::move(m_pendingUploads.front());
            m_pendingUploads.pop_front();
            m_pendingKeys.erase(t.key);
            // Never replace an existing texture: it may already be referenced
            // by commands recorded this frame (D3D11 and Vulkan replay them at
            // the end of the frame, so destroying it here is a use-after-free).
            if (m_tiles.count(t.key)) continue;
            GpuTile g;
            const QRhiTexture::Flags texFlags = QRhiTexture::MipMapped | QRhiTexture::UsedWithGenerateMips;
            if (t.key.channel >= 0) {
                // One channel: its raw samples, windowed in the shader.
                QRhiTexture::Format fmt;
                const QImage img = channelUploadImage(t.image, m_r8, m_r16, &fmt);
                g.tex.reset(m_rhi->newTexture(fmt, img.size(), 1, texFlags));
                mustCreate(g.tex.get(), "channel texture");
                QRhiTextureSubresourceUploadDescription sd(QByteArray(reinterpret_cast<const char*>(img.constBits()), img.sizeInBytes()));
                sd.setDataStride(quint32(img.bytesPerLine()));
                sd.setSourceSize(img.size());
                u->uploadTexture(g.tex.get(), QRhiTextureUploadDescription({0, 0, sd}));
                t.image = img;
            } else {
                g.tex.reset(m_rhi->newTexture(QRhiTexture::RGBA8, t.image.size(), 1, texFlags));
                mustCreate(g.tex.get(), "tile texture");
                u->uploadTexture(g.tex.get(), t.image);
            }
            u->generateMips(g.tex.get());
            g.srb.reset(m_rhi->newShaderResourceBindings());
            g.srb->setBindings({
                QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, m_ubuf.get()),
                QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, g.tex.get(), m_sampler.get()),
            });
            mustCreate(g.srb.get(), "tile bindings");
            g.bytes = quint64(t.image.sizeInBytes()) * 4 / 3;
            g.lastUsed = m_frame;
            m_gpuBytes += g.bytes;
            budget -= t.image.sizeInBytes();
            m_tiles[t.key] = std::move(g);
            ++m_tilesLoaded;
        }

        // Schedule: overview, target level, one level coarser.
        const int target = chooseLevel();
        m_shownTarget = target;
        const int max = int(m_slide->levels().size()) - 1;
        auto have = [&](const TileKey& k) { return m_tiles.count(k) || m_pendingKeys.count(k) || m_failed.count(k); };
        std::vector<TileKey> wanted;
        std::set<TileKey> seen;
        const bool fluor = m_slide->isFluorescence();
        auto want = [&](const TileKey& pos) {
            auto one = [&](const TileKey& k) {
                if (!have(k) && seen.insert(k).second) wanted.push_back(k);
            };
            if (!fluor) one(pos);
            else
                for (const ChanShown& c : m_chanShown) one({pos.level, pos.x, pos.y, c.channel});
        };
        for (const auto& k : m_overview) want(k);
        for (const auto& k : visibleTiles(target)) want(k);
        if (target < max)
            for (const auto& k : visibleTiles(target + 1)) want(k);
        m_loader->setWanted(wanted);
        wantedEmpty = wanted.empty();
        auto [q, f] = m_loader->backlog();
        m_workPending = q + f + m_pendingUploads.size() > 0;

        // A fluorescence slide sits on black (no signal), shown before its
        // tiles arrive and with every channel off.
        if (fluor) {
            Draw d{{}, {}, {1, 1}, m_solidBlack.srb.get(), PipeTile};
            clipRect(QRectF(QPointF(0, 0), m_slide->size()), d.rect);
            draws.push_back(d);
        }
        // Draw coarse to fine so finer tiles cover their fallback.
        for (int level = max; level >= target && int(draws.size()) < kMaxDraws; --level) {
            const LevelInfo& l = m_slide->levels()[level];
            for (const auto& k : visibleTiles(level)) {
                auto it = fluor ? m_tiles.end() : m_tiles.find(k);
                if (!fluor && it == m_tiles.end()) continue;
                const double tw = l.tileW * l.downsample, th = l.tileH * l.downsample;
                const int contentW = std::min(l.tileW, l.width - k.x * l.tileW);
                const int contentH = std::min(l.tileH, l.height - k.y * l.tileH);
                const double x0 = k.x * tw, y0 = k.y * th;
                const double x1 = x0 + contentW * l.downsample, y1 = y0 + contentH * l.downsample;
                Draw d{k, {}, {float(contentW) / l.tileW, float(contentH) / l.tileH}};
                clipRect(QRectF(QPointF(x0, y0), QPointF(x1, y1)), d.rect);
                if (fluor) {
                    appendChannelDraws(k, d.rect, d.uv, &draws);
                } else {
                    it->second.lastUsed = m_frame;
                    d.srb = it->second.srb.get();
                    draws.push_back(d);
                }
                if (int(draws.size()) >= kMaxDraws) break;
            }
        }

        // Evict least recently used tiles (never the overview) over budget.
        if (!m_gpuCapClock.isValid() || m_gpuCapClock.elapsed() > 2000) refreshGpuCap();
        if (m_gpuBytes > m_gpuBudget) {
            const std::set<TileKey> pinned(m_overview.begin(), m_overview.end());
            std::vector<std::pair<quint64, TileKey>> lru;
            for (const auto& [k, t] : m_tiles)
                if (!pinned.count(k.position()) && t.lastUsed < m_frame) lru.push_back({t.lastUsed, k});
            std::sort(lru.begin(), lru.end());
            for (const auto& [_, k] : lru) {
                if (m_gpuBytes <= m_gpuBudget * 9 / 10) break;
                eraseTile(k);
            }
        }
        // Bindings for positions not drawn lately.
        if (m_chanSrbs.size() > 4096) {
            for (auto it = m_chanSrbs.begin(); it != m_chanSrbs.end();)
                it = it->second.lastUsed + 60 < m_frame ? m_chanSrbs.erase(it) : std::next(it);
        }
    }

    if (m_slide) updateSlideLayer(u, &draws);

    // Blended quads over everything: navigator, then the HUD.
    std::vector<Quad> quads;
    appendNavigator(u, &quads);
    updateOverlay(u);
    if (m_overlaySrb) quads.push_back({m_overlayRect, m_overlaySrb.get()});
    if (draws.size() + quads.size() > size_t(kMaxDraws + kExtraInstances))
        draws.resize(kMaxDraws + kExtraInstances - quads.size());

    // Frame uniform and per-quad instance data (tiles, then the overlay).
    const QMatrix4x4 corr = m_rhi->clipSpaceCorrMatrix();
    u->updateDynamicBuffer(m_ubuf.get(), 0, 64, corr.constData());
    std::vector<TileInstance> inst(draws.size() + quads.size());
    for (size_t i = 0; i < draws.size(); ++i) {
        std::copy(draws[i].rect, draws[i].rect + 4, inst[i].rect);
        inst[i].uv[0] = draws[i].uv[0];
        inst[i].uv[1] = draws[i].uv[1];
        inst[i].uv[2] = float(m_rot / 90);  // slide-aligned: turned with the view
        if (draws[i].batch >= 0) {
            const size_t first = size_t(draws[i].batch) * 4;
            const size_t n = std::min<size_t>(4, m_chanShown.size() - first);
            inst[i].info[0] = float(n);
            inst[i].info[1] = m_chanMax ? 1.0f : 0.0f;
            for (size_t j = 0; j < n; ++j) {
                const ChanShown& c = m_chanShown[first + j];
                inst[i].col[j][0] = c.rgb[0];
                inst[i].col[j][1] = c.rgb[1];
                inst[i].col[j][2] = c.rgb[2];
                inst[i].col[j][3] = c.start;
                inst[i].end[j] = c.end;
            }
        }
    }
    {
        const double cw = width(), ch = height();
        for (size_t i = 0; i < quads.size(); ++i) {
            const QRectF r = quads[i].rect;
            TileInstance& q = inst[draws.size() + i];
            q.rect[0] = float(r.left() / cw * 2 - 1);
            q.rect[1] = float(1 - r.top() / ch * 2);
            q.rect[2] = float(r.right() / cw * 2 - 1);
            q.rect[3] = float(1 - r.bottom() / ch * 2);
            q.uv[0] = q.uv[1] = 1;
        }
    }
    u->updateDynamicBuffer(m_instBuf.get(), 0, quint32(inst.size() * sizeof(TileInstance)), inst.data());

    cb->beginPass(m_sc->currentFrameRenderTarget(), QColor(28, 28, 28), {1.0f, 0}, u);
    cb->setViewport({0, 0, float(px.width()), float(px.height())});
    {
        QRhiGraphicsPipeline* current = nullptr;
        for (size_t i = 0; i < draws.size(); ++i) {
            QRhiGraphicsPipeline* p = draws[i].pipe == PipeChannel      ? m_chanPipeline.get()
                                      : draws[i].pipe == PipeChannelAdd ? m_chanAddPipeline.get()
                                      : draws[i].pipe == PipeChannelMax ? m_chanMaxPipeline.get()
                                      : draws[i].pipe == PipeOverlay    ? m_overlayPipeline.get()
                                                                        : m_pipeline.get();
            if (p != current) {
                cb->setGraphicsPipeline(p);
                current = p;
            }
            // Point the instance stream at this quad's entry; one instance.
            const QRhiCommandBuffer::VertexInput vi(m_instBuf.get(), quint32(i * sizeof(TileInstance)));
            cb->setVertexInput(0, 1, &vi);
            cb->setShaderResources(draws[i].srb);
            cb->draw(6);
        }
    }
    if (!quads.empty()) cb->setGraphicsPipeline(m_overlayPipeline.get());
    for (size_t i = 0; i < quads.size(); ++i) {
        const QRhiCommandBuffer::VertexInput vi(m_instBuf.get(), quint32((draws.size() + i) * sizeof(TileInstance)));
        cb->setVertexInput(0, 1, &vi);
        cb->setShaderResources(quads[i].srb);
        cb->draw(6);
    }
    cb->endPass();

    const bool settledNow = !m_workPending && wantedEmpty;
    m_settledFrames = settledNow ? m_settledFrames + 1 : 0;
}

bool SlideView::appendChannelDraws(const TileKey& k, const float rect[4], const float uv[2], std::vector<Draw>* draws) {
    if (m_chanShown.empty()) return false;
    // Ready when every visible channel has its tile here (or failed to).
    // The tiles that are here count as used even when it isn't ready yet:
    // left unmarked, they'd be evicted first, and with many channels a
    // position would never complete (reloaded and evicted again, in turn).
    std::vector<GpuTile*> tiles(m_chanShown.size(), nullptr);
    bool any = false, ready = true;
    for (size_t i = 0; i < m_chanShown.size(); ++i) {
        const TileKey ck{k.level, k.x, k.y, m_chanShown[i].channel};
        auto it = m_tiles.find(ck);
        if (it != m_tiles.end()) {
            tiles[i] = &it->second;
            it->second.lastUsed = m_frame;
            any = true;
        } else if (!m_failed.count(ck)) {
            ready = false;
        }
    }
    if (!ready || !any) return false;
    const int batches = int((m_chanShown.size() + 3) / 4);
    for (int b = 0; b < batches; ++b) {
        std::array<QRhiTexture*, 4> tex{};
        for (size_t j = 0; j < 4; ++j) {
            const size_t i = size_t(b) * 4 + j;
            tex[j] = i < tiles.size() && tiles[i] ? tiles[i]->tex.get() : m_dummyTex.get();
        }
        Draw d{k, {}, {uv[0], uv[1]}, channelBindings(k, b, tex),
               b == 0 ? PipeChannel : m_chanMax ? PipeChannelMax : PipeChannelAdd, b};
        std::copy(rect, rect + 4, d.rect);
        draws->push_back(d);
    }
    return true;
}

QRhiShaderResourceBindings* SlideView::channelBindings(const TileKey& pos, int batch, const std::array<QRhiTexture*, 4>& tex) {
    ChanSrb& s = m_chanSrbs[{pos, batch}];
    s.lastUsed = m_frame;
    if (s.srb && s.tex == tex) return s.srb.get();
    s.tex = tex;
    s.srb.reset(m_rhi->newShaderResourceBindings());
    s.srb->setBindings({
        QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, m_ubuf.get()),
        QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, tex[0], m_sampler.get()),
        QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage, tex[1], m_sampler.get()),
        QRhiShaderResourceBinding::sampledTexture(3, QRhiShaderResourceBinding::FragmentStage, tex[2], m_sampler.get()),
        QRhiShaderResourceBinding::sampledTexture(4, QRhiShaderResourceBinding::FragmentStage, tex[3], m_sampler.get()),
    });
    mustCreate(s.srb.get(), "channel bindings");
    return s.srb.get();
}

void SlideView::updateSlideLayer(QRhiResourceUpdateBatch* u, std::vector<Draw>* draws) {
    if (!paintSlideLayer) {
        m_annPainter.reset();
        m_annTiles.clear();
        return;
    }
    if (!m_annPainter) {
        QPointer<SlideView> self(this);
        // Half the CPU's threads (the tile decoders have their own pool).
        const int threads = std::clamp(int(std::thread::hardware_concurrency()) / 2, 1, 16);
        m_annPainter = std::make_unique<SlideLayerPainter>(paintSlideLayer, slideLayerHasContent, threads, [self] {
            QMetaObject::invokeMethod(self, [self] { if (self) self->requestUpdate(); }, Qt::QueuedConnection);
        });
    }

    auto makeTile = [&](const QImage& img) {
        AnnTile t;
        t.tex.reset(m_rhi->newTexture(QRhiTexture::RGBA8, img.size()));
        mustCreate(t.tex.get(), "annotation texture");
        u->uploadTexture(t.tex.get(), img);
        t.srb.reset(m_rhi->newShaderResourceBindings());
        t.srb->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, m_ubuf.get()),
            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, t.tex.get(), m_sampler.get()),
        });
        mustCreate(t.srb.get(), "annotation bindings");
        // Stamp it so eviction below can't destroy it while its upload is
        // still queued in this frame's batch.
        t.lastUsed = m_frame;
        return t;
    };

    // Collect painted tiles. One painted before the latest invalidation is
    // still shown (better than a hole) but stays stale, so it's redone.
    for (auto& r : m_annPainter->take()) {
        // Never replace a tile created this frame: its upload is still queued.
        auto cur = m_annTiles.find(r.key);
        if (cur != m_annTiles.end() && cur->second.lastUsed == m_frame) continue;
        const bool fresh = r.gen == m_annGen;
        if (r.image.isNull()) {
            if (fresh) {
                m_annEmpty.insert(r.key);
                m_annTiles.erase(r.key);  // nothing recorded this frame yet
            }
            continue;
        }
        AnnTile t = makeTile(r.image);
        t.stale = !fresh;
        m_annTiles[r.key] = std::move(t);
    }

    // While a zoom animation runs, the step it's heading to: the steps it
    // passes through would be painted only to be thrown away (what's shown
    // meanwhile is the last complete step, stretched).
    const int step = int(std::ceil(4 * std::log2(targetScale()) - 1e-9));
    auto tilesAt = [&](int k) {
        const double T = kAnnTile / annStepScale(k);
        const QSizeF half = slideHalfExtent();
        const double hw = half.width(), hh = half.height();
        const int x0 = int(std::floor((m_view.cx - hw) / T)), x1 = int(std::floor((m_view.cx + hw) / T));
        const int y0 = int(std::floor((m_view.cy - hh) / T)), y1 = int(std::floor((m_view.cy + hh) / T));
        std::vector<TileKey> out;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) out.push_back({k, x, y});
        auto dist = [&](const TileKey& t) { return std::hypot((t.x + 0.5) * T - m_view.cx, (t.y + 0.5) * T - m_view.cy); };
        std::sort(out.begin(), out.end(), [&](const TileKey& a, const TileKey& b) { return dist(a) < dist(b); });
        return out;
    };

    // Ask for missing or stale tiles at the current step.
    const qreal dpr = devicePixelRatio();
    const double s = annStepScale(step), T = kAnnTile / s;
    std::vector<SlideLayerPainter::Request> wanted;
    bool complete = true;
    for (const TileKey& k : tilesAt(step)) {
        if (m_annEmpty.count(k)) continue;
        auto it = m_annTiles.find(k);
        if (it == m_annTiles.end()) complete = false;
        else if (!it->second.stale) continue;
        wanted.push_back({k, QRectF(k.x * T, k.y * T, T, T), s, slideLayerMargin / s, int(std::lround(kAnnTile * dpr)), dpr, m_annGen, m_rot});
    }
    m_annPainter->setWanted(std::move(wanted));
    if (m_annPainter->busy()) m_workPending = true;
    // Switch to a new zoom step only once all of its visible tiles are ready,
    // so annotations never vanish or double up while zooming.
    if (complete || !m_annShownStep) m_annShownStep = step;

    const int shown = *m_annShownStep;
    const double ss = annStepScale(shown), TT = kAnnTile / ss;
    for (const TileKey& k : tilesAt(shown)) {
        auto it = m_annTiles.find(k);
        if (it == m_annTiles.end() || int(draws->size()) >= kMaxDraws + 1000) continue;
        it->second.lastUsed = m_frame;
        Draw d{k, {}, {1, 1}, it->second.srb.get(), PipeOverlay};
        clipRect(QRectF(k.x * TT, k.y * TT, TT, TT), d.rect);
        draws->push_back(d);
    }

    // Bound the caches.
    if (m_annTiles.size() > kAnnTileCache) {
        std::vector<std::pair<quint64, TileKey>> lru;
        for (const auto& [k, t] : m_annTiles)
            if (t.lastUsed < m_frame) lru.push_back({t.lastUsed, k});
        std::sort(lru.begin(), lru.end());
        for (const auto& [_, k] : lru) {
            if (m_annTiles.size() <= kAnnTileCache * 3 / 4) break;
            m_annTiles.erase(k);
        }
    }
    if (m_annEmpty.size() > 200000) m_annEmpty.clear();
}

// ---- navigator ------------------------------------------------------------

void SlideView::setNavigatorImage(const QImage& img) {
    m_navImg = img.isNull() ? QImage() : img.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    m_navImgDirty = true;
    requestUpdate();
}

void SlideView::setNavigatorVisible(bool on) {
    m_navVisible = on;
    if (!on && m_navHover) {
        m_navHover = false;
        setCursor(m_cursorBeforeNav);
    }
    m_navDragging = m_navDragging && on;
    requestUpdate();
}

QRectF SlideView::navigatorRect() const {
    if (!m_navVisible || !m_slide || m_navImg.isNull()) return {};
    QSizeF s = m_navImg.size();
    if (m_rot == 90 || m_rot == 270) s.transpose();  // shown turned with the view
    s.scale(navigatorSize, navigatorSize, Qt::KeepAspectRatio);
    s = QSizeF(std::round(s.width()), std::round(s.height()));
    return QRectF(QPointF(width() - navigatorMargin - s.width(), navigatorMargin), s);
}

QPointF SlideView::navToSlide(QPointF p) const {
    const QRectF r = navigatorRect();
    const QSizeF size = m_slide->size();
    const double qx = std::clamp((p.x() - r.left()) / r.width(), 0.0, 1.0);
    const double qy = std::clamp((p.y() - r.top()) / r.height(), 0.0, 1.0);
    // The thumbnail is shown turned with the view: back to the slide's axes.
    const QPointF u = m_rot == 90 ? QPointF(qy, 1 - qx) : m_rot == 180 ? QPointF(1 - qx, 1 - qy) : m_rot == 270 ? QPointF(1 - qy, qx) : QPointF(qx, qy);
    return {u.x() * size.width(), u.y() * size.height()};
}

void SlideView::appendNavigator(QRhiResourceUpdateBatch* u, std::vector<Quad>* quads) {
    if (!m_solidsUploaded) {
        // Premultiplied: QImage::fill premultiplies the QColor.
        const std::pair<Solid*, QColor> colors[] = {
            {&m_solidBox, QColor(40, 200, 90)},       // view outline (wsi-viewer's green)
            {&m_solidTint, QColor(40, 200, 90, 20)},  // view fill, ~8%
            {&m_solidEdge, QColor(0, 0, 0, 110)},     // hairline around the thumbnail
            {&m_solidBlack, QColor(0, 0, 0)},
        };
        for (const auto& [sol, c] : colors) {
            QImage px(1, 1, QImage::Format_RGBA8888_Premultiplied);
            px.fill(c);
            u->uploadTexture(sol->tex.get(), px);
        }
        m_solidsUploaded = true;
    }
    if (m_navImgDirty) {
        // Not yet referenced this frame (quads are recorded after this), so
        // replacing the texture here is safe.
        m_navSrb.reset();
        m_navTex.reset();
        if (!m_navImg.isNull()) {
            const QImage shown = m_rot ? m_navImg.transformed(QTransform().rotate(m_rot)) : m_navImg;
            m_navTex.reset(m_rhi->newTexture(QRhiTexture::RGBA8, shown.size()));
            mustCreate(m_navTex.get(), "navigator texture");
            u->uploadTexture(m_navTex.get(), shown);
            m_navSrb.reset(m_rhi->newShaderResourceBindings());
            m_navSrb->setBindings({
                QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, m_ubuf.get()),
                QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, m_navTex.get(), m_sampler.get()),
            });
            mustCreate(m_navSrb.get(), "navigator bindings");
        }
        m_navImgDirty = false;
    }
    const QRectF r = navigatorRect();
    if (r.isEmpty() || !m_navSrb) return;

    // A one-px hairline outside the thumbnail, so it separates from a white
    // slide background without being a frame.
    const QRectF o = r.adjusted(-1, -1, 1, 1);
    quads->push_back({QRectF(o.left(), o.top(), o.width(), 1), m_solidEdge.srb.get()});
    quads->push_back({QRectF(o.left(), o.bottom() - 1, o.width(), 1), m_solidEdge.srb.get()});
    quads->push_back({QRectF(o.left(), r.top(), 1, r.height()), m_solidEdge.srb.get()});
    quads->push_back({QRectF(o.right() - 1, r.top(), 1, r.height()), m_solidEdge.srb.get()});
    quads->push_back({r, m_navSrb.get()});

    // Visible region, as wsi-viewer draws it: light tint, 2 px outline,
    // small crosshair at the center. Clipped to the thumbnail.
    // The window's slide rect, in the turned thumbnail's coordinates.
    const QSizeF size = m_slide->size(), half = slideHalfExtent();
    auto onNav = [&](double sx, double sy) {
        const double u = sx / size.width(), w = sy / size.height();
        const QPointF q = m_rot == 90 ? QPointF(1 - w, u) : m_rot == 180 ? QPointF(1 - u, 1 - w) : m_rot == 270 ? QPointF(w, 1 - u) : QPointF(u, w);
        return QPointF(r.left() + q.x() * r.width(), r.top() + q.y() * r.height());
    };
    const QRectF v = QRectF(onNav(m_view.cx - half.width(), m_view.cy - half.height()),
                            onNav(m_view.cx + half.width(), m_view.cy + half.height())).normalized();
    auto add = [&](const QRectF& q, Solid& sol) {
        const QRectF c = q.intersected(r);
        if (!c.isEmpty()) quads->push_back({c, sol.srb.get()});
    };
    add(v, m_solidTint);
    const double lw = 2;
    add(QRectF(v.left(), v.top(), v.width(), lw), m_solidBox);
    add(QRectF(v.left(), v.bottom() - lw, v.width(), lw), m_solidBox);
    add(QRectF(v.left(), v.top(), lw, v.height()), m_solidBox);
    add(QRectF(v.right() - lw, v.top(), lw, v.height()), m_solidBox);
    const QPointF c = v.center();
    add(QRectF(c.x() - 5, c.y() - 0.5, 10, 1), m_solidBox);
    add(QRectF(c.x() - 0.5, c.y() - 5, 1, 10), m_solidBox);
}

// ---- input ----------------------------------------------------------------

void SlideView::mousePressEvent(QMouseEvent* e) {
    emit pressed();
    stopMotion();  // a click catches a fling or zoom where it is
    if (e->button() == Qt::LeftButton && navigatorRect().contains(e->position())) {
        m_navDragging = true;
        const QPointF p = navToSlide(e->position());
        centerOn(p.x(), p.y());
        return;
    }
    if (m_tool && m_tool->mousePress(e)) return;
    if (e->button() == Qt::RightButton) {
        emit contextMenuRequested(e->position(), e->globalPosition().toPoint());
        return;
    }
    if ((e->button() == Qt::LeftButton || e->button() == Qt::MiddleButton) && m_slide) {
        m_dragging = true;
        m_atFit = false;
        m_lastPos = e->position();
        m_panSamples.push_back({e->position(), m_clock.nsecsElapsed()});
    }
}

void SlideView::mouseMoveEvent(QMouseEvent* e) {
    if (m_navDragging) {
        const QPointF p = navToSlide(e->position());
        centerOn(p.x(), p.y());
        return;
    }
    const bool overNav = !m_dragging && navigatorRect().contains(e->position());
    if (overNav != m_navHover) {
        m_navHover = overNav;
        if (overNav) {
            m_cursorBeforeNav = cursor();
            setCursor(Qt::PointingHandCursor);
        } else {
            setCursor(m_cursorBeforeNav);
        }
    }
    if (overNav) return;
    if (m_slide) emit cursorMoved(toSlide(e->position()));
    if (!m_dragging && m_tool && m_tool->mouseMove(e)) return;
    if (m_dragging) {
        const QPointF d = e->position() - m_lastPos;
        m_lastPos = e->position();
        const qint64 now = m_clock.nsecsElapsed();
        m_panSamples.push_back({e->position(), now});
        while (m_panSamples.size() > 2 && now - m_panSamples.front().ns > kFlingWindowNs) m_panSamples.pop_front();
        const QPointF s = unturn(d) / m_view.scale;
        applyView({m_view.cx - s.x(), m_view.cy - s.y(), m_view.scale});
    }
}

void SlideView::mouseReleaseEvent(QMouseEvent* e) {
    if (m_navDragging && e->button() == Qt::LeftButton) {
        m_navDragging = false;
        return;
    }
    if ((e->button() == Qt::LeftButton || e->button() == Qt::MiddleButton) && m_dragging) {
        m_dragging = false;
        // Fling with the drag's recent velocity, unless the pointer was held
        // still before letting go.
        const qint64 now = m_clock.nsecsElapsed();
        while (!m_panSamples.empty() && now - m_panSamples.front().ns > kFlingWindowNs) m_panSamples.pop_front();
        if (inertia && m_panSamples.size() >= 2 && now - m_panSamples.back().ns < kFlingHoldNs) {
            const PanSample &a = m_panSamples.front(), &b = m_panSamples.back();
            const double ms = std::max(double(b.ns - a.ns) / 1e6, 5.0);
            QPointF v = (b.pos - a.pos) / ms;
            const double speed = std::hypot(v.x(), v.y());
            if (speed > kFlingMax) v *= kFlingMax / speed;
            if (speed > kFlingStart) {
                m_flingVel = v;
                m_flinging = true;
                m_motionNs = now;
                requestUpdate();
            }
        }
        m_panSamples.clear();
    }
    if (m_tool) m_tool->mouseRelease(e);
}

void SlideView::mouseDoubleClickEvent(QMouseEvent* e) {
    if (navigatorRect().contains(e->position())) {
        mousePressEvent(e);
        return;
    }
    if (m_tool && m_tool->mouseDoubleClick(e)) return;
    mousePressEvent(e);
}

void SlideView::wheelEvent(QWheelEvent* e) {
    if (!m_slide) return;
    if (m_tool && m_tool->wheel(e)) return;
    // 120 units per notch; 1.2x per notch, wheel up zooms in unless inverted.
    // Over the navigator, zoom about the view center.
    const int delta = invertWheel ? -e->angleDelta().y() : e->angleDelta().y();
    if (!delta) return;
    const QPointF at = navigatorRect().contains(e->position()) ? QPointF(width() / 2.0, height() / 2.0) : e->position();
    zoomAt(std::pow(1.2, delta / 120.0), at);
}

void SlideView::keyPressEvent(QKeyEvent* e) {
    if (m_tool && m_tool->keyPress(e)) return;
    if (e->key() == Qt::Key_Escape) {
        emit escapePressed();
        return;
    }
    if (!m_slide) return;
    const double step = 100.0 / m_view.scale;
    const QPointF c(width() / 2.0, height() / 2.0);
    switch (e->key()) {
    case Qt::Key_Plus:
    case Qt::Key_Equal: zoomAt(1.5, c); break;
    case Qt::Key_Minus: zoomAt(1 / 1.5, c); break;
    case Qt::Key_Home: fitToWindow(); break;
    // Arrows move the view as seen on screen, whatever its rotation.
    case Qt::Key_Left: { const QPointF d = unturn({-step, 0}); centerOn(m_view.cx + d.x(), m_view.cy + d.y()); break; }
    case Qt::Key_Right: { const QPointF d = unturn({step, 0}); centerOn(m_view.cx + d.x(), m_view.cy + d.y()); break; }
    case Qt::Key_Up: { const QPointF d = unturn({0, -step}); centerOn(m_view.cx + d.x(), m_view.cy + d.y()); break; }
    case Qt::Key_Down: { const QPointF d = unturn({0, step}); centerOn(m_view.cx + d.x(), m_view.cy + d.y()); break; }
    default: break;
    }
}
