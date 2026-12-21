#include "Bench.h"

#include "SlideLayerPainter.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

constexpr double kPanMs = 20000.0;

// p50 / p95 / p99 / max of a set of times (ms); empty when there are none.
QJsonObject spread(std::vector<double> v) {
    if (v.empty()) return {};
    std::sort(v.begin(), v.end());
    auto at = [&](double p) { return v[std::min(v.size() - 1, size_t(v.size() * p))]; };
    auto r = [](double x) { return std::round(x * 1000) / 1000; };
    return QJsonObject{{"n", int(v.size())}, {"p50", r(at(0.5))}, {"p95", r(at(0.95))}, {"p99", r(at(0.99))}, {"max", r(v.back())}};
}
constexpr double kPi = 3.14159265358979323846;

std::vector<Viewport> tourStops(double w, double h) {
    const double pts[6][2] = {{0.30, 0.35}, {0.62, 0.40}, {0.45, 0.62}, {0.70, 0.70}, {0.38, 0.50}, {0.55, 0.28}};
    const double scales[4] = {1.0, 0.5, 0.25, 0.125};
    std::vector<Viewport> v;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 6; ++j)
            v.push_back({w * std::fmod(pts[j][0] + i * 0.031 + j * 0.007, 1.0), h * std::fmod(pts[j][1] + i * 0.027, 1.0), scales[i]});
    return v;
}

Viewport panAt(double t, double w, double h) {
    return {w * (0.25 + 0.5 * t / kPanMs), h * (0.5 + 0.15 * std::sin(2 * kPi * t / 7000.0)),
            std::pow(2.0, -1.75 + 1.75 * std::cos(2 * kPi * t / 10000.0))};
}

}  // namespace

Bench::Bench(SlideView* view, Kind kind, QString outPath)
    : m_view(view), m_kind(kind), m_out(std::move(outPath)), m_state(kind == Tour ? Warmup : PanPrep) {
    m_clock.start();
    m_view->setContinuous(true);
}

void Bench::step() {
    if (m_state == Done || !m_view->slide()) return;
    const qint64 now = m_clock.elapsed();
    const QSizeF s = m_view->slide()->size();
    if (m_stops.empty()) m_stops = tourStops(s.width(), s.height());
    if (m_recording) {
        if (m_lastFrame >= 0) m_gaps.push_back(double(m_clock.nsecsElapsed()) / 1e6 - double(m_lastFrame) / 1e6);
        m_renderMs.push_back(m_view->lastRenderMs());
        if (const double gpu = m_view->lastGpuMs(); gpu > 0) m_gpuMs.push_back(gpu);
        m_lastFrame = m_clock.nsecsElapsed();
    }
    const bool settled = m_view->settled();
    const quint64 tiles = m_view->tilesLoaded();
    switch (m_state) {
    case Warmup:
        if (m_until < 0 && settled) {
            m_until = now + 500;
        } else if (m_until >= 0 && now >= m_until) {
            m_recording = true;
            slideLayerStats().reset();
            m_lastFrame = m_clock.nsecsElapsed();
            m_view->setViewport(m_stops[0]);
            m_stop = 0;
            m_t0 = now;
            m_tiles0 = tiles;
            m_state = TourStop;
        }
        break;
    case TourStop:
        if (settled) {
            m_results.push_back({m_stops[m_stop].scale, now - m_t0, tiles - m_tiles0});
            if (m_stop + 1 == int(m_stops.size())) {
                finish();
            } else {
                m_until = now + 150;
                m_state = TourPause;
            }
        }
        break;
    case TourPause:
        if (now >= m_until) {
            ++m_stop;
            m_view->setViewport(m_stops[m_stop]);
            m_t0 = now;
            m_tiles0 = tiles;
            m_state = TourStop;
        }
        break;
    case PanPrep:
        if (m_until < 0 && settled) {
            m_view->setViewport(panAt(0, s.width(), s.height()));
            m_until = now + 1500;
        } else if (m_until >= 0 && now >= m_until && settled) {
            m_recording = true;
            slideLayerStats().reset();
            m_lastFrame = m_clock.nsecsElapsed();
            m_tiles0 = tiles;
            m_t0 = now;
            m_state = Panning;
        }
        break;
    case Panning: {
        const double t = double(now - m_t0);
        if (t >= kPanMs) {
            m_recording = false;
            m_t0 = now;
            m_state = PanCatchUp;
        } else {
            m_view->setViewport(panAt(t, s.width(), s.height()));
            if (++m_frameNo % 6 == 0) m_backlog.push_back(m_view->backlog());
        }
        break;
    }
    case PanCatchUp:
        if (settled) {
            m_catchUp = now - m_t0;
            finish();
        }
        break;
    case Done:
        break;
    }
}

void Bench::finish() {
    m_state = Done;
    std::vector<double> g = m_gaps;
    if (m_kind == Tour && !g.empty()) g.erase(g.begin());
    std::vector<double> sorted = g;
    std::sort(sorted.begin(), sorted.end());
    auto pct = [&](double p) { return sorted.empty() ? 0.0 : sorted[std::min(sorted.size() - 1, size_t(sorted.size() * p))]; };
    auto over = [&](double ms) { return int(std::count_if(g.begin(), g.end(), [ms](double x) { return x > ms; })); };

    QJsonObject o;
    o["label"] = "Q";
    o["engine"] = "native/qt-rhi";
    o["backend"] = "libwsireader (wsireader)";
    o["adapter"] = m_view->adapterInfo();
    o["gpuCacheMB"] = double(m_view->gpuBudget() >> 20);  // in effect: the preference, capped by the GPU
    o["gpuCapMB"] = double(m_view->gpuCap() >> 20);
    o["colorManaged"] = m_view->slide()->colorManaged();
    o["viewport"] = QJsonArray{m_view->width(), m_view->height(), m_view->devicePixelRatio()};
    o["vsync"] = m_view->vsync();
    // GPU time per frame: what a frame costs the GPU, whatever the refresh.
    if (!m_gpuMs.empty()) o["gpuMs"] = spread(m_gpuMs);
    o["valid"] = true;
    if (m_kind == Tour) {
        qint64 total = 0;
        quint64 tiles = 0;
        QJsonArray viewMs;
        for (const auto& r : m_results) {
            total += r.ms;
            tiles += r.tiles;
            viewMs.append(double(r.ms));
        }
        QJsonObject by;
        for (double sc : {1.0, 0.5, 0.25, 0.125}) {
            qint64 ms = 0;
            quint64 t = 0;
            int n = 0;
            for (const auto& r : m_results)
                if (r.scale == sc) ms += r.ms, t += r.tiles, ++n;
            by[QString::number(sc)] = QJsonObject{{"views", n}, {"tiles", double(t)}, {"avgSettleMs", double(n ? ms / n : 0)}};
        }
        o["test"] = "tour";
        o["totalSettleMs"] = double(total);
        o["tiles"] = double(tiles);
        o["viewMs"] = viewMs;
        o["byScale"] = by;
        o["frames"] = QJsonObject{{"n", int(sorted.size())}, {"p50", pct(0.5)}, {"p95", pct(0.95)}, {"p99", pct(0.99)},
                                  {"max", sorted.empty() ? 0.0 : sorted.back()}, {"over50", over(50)}};
    } else {
        size_t sum = 0, mx = 0;
        for (size_t b : m_backlog) sum += b, mx = std::max(mx, b);
        o["test"] = "pan";
        o["frames"] = int(g.size());
        o["fps"] = std::round(g.size() / (kPanMs / 1000.0) * 10) / 10;
        o["over25"] = over(25);
        o["over33"] = over(33);
        o["over50"] = over(50);
        o["over100"] = over(100);
        o["p99"] = pct(0.99);
        o["frameMs"] = spread(g);  // with --novsync, the headroom
        o["max"] = sorted.empty() ? 0.0 : sorted.back();
        o["tiles"] = double(m_view->tilesLoaded() - m_tiles0);
        o["backlogMean"] = double(m_backlog.empty() ? 0 : sum / m_backlog.size());
        o["backlogMax"] = double(mx);
        o["catchUpMs"] = double(m_catchUp);
        if (!m_renderMs.empty()) o["renderCpuMs"] = spread(m_renderMs);
    }
    // The slide layer (annotations): painter thread time, summed.
    const SlideLayerStats& sl = slideLayerStats();
    o["slideLayer"] = QJsonObject{{"tiles", double(sl.tiles)}, {"emptyTiles", double(sl.emptyTiles)},
                                  {"probeMs", double(sl.probeNs) / 1e6}, {"paintMs", double(sl.paintNs) / 1e6},
                                  {"queryMs", double(sl.queryNs) / 1e6}, {"features", double(sl.features)}};
    for (auto it = extra.begin(); it != extra.end(); ++it) o[it.key()] = it.value();
    const QByteArray json = QJsonDocument(o).toJson(QJsonDocument::Compact);
    std::fwrite(json.constData(), 1, size_t(json.size()), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
    if (!m_out.isEmpty()) {
        QFile f(m_out);
        if (f.open(QIODevice::WriteOnly)) f.write(json + '\n');
    }
    QCoreApplication::exit(0);
}
