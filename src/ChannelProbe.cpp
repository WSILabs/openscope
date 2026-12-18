#include "ChannelProbe.h"

#include <cmath>
#include <limits>

ChannelProbe::ChannelProbe(QObject* parent) : QObject(parent) {
    m_thread = std::thread([this] { run(); });
}

ChannelProbe::~ChannelProbe() {
    {
        std::lock_guard<std::mutex> lk(m_mu);
        m_stop = true;
    }
    m_cv.notify_all();
    m_thread.join();
}

void ChannelProbe::setSlide(const Slide* slide) {
    std::unique_lock<std::mutex> lk(m_mu);
    m_has = false;
    m_cv.wait(lk, [this] { return !m_busy; });
    m_slide = slide && slide->isFluorescence() ? slide : nullptr;
    std::lock_guard<std::mutex> ck(m_cacheMu);
    m_cache.clear();
    m_cacheBytes = 0;
}

void ChannelProbe::request(QPointF p, int level) {
    {
        std::lock_guard<std::mutex> lk(m_mu);
        if (!m_slide) return;
        m_p = p;
        m_level = level;
        m_has = true;
    }
    m_cv.notify_all();
}

void ChannelProbe::run() {
    for (;;) {
        QPointF p;
        int level = 0;
        {
            std::unique_lock<std::mutex> lk(m_mu);
            m_cv.wait(lk, [this] { return m_stop || m_has; });
            if (m_stop) return;
            p = m_p;
            level = m_level;
            m_has = false;
            m_busy = true;
        }
        const QVector<double> v = valuesAt(p, level);
        {
            std::lock_guard<std::mutex> lk(m_mu);
            m_busy = false;
        }
        m_cv.notify_all();
        emit values(p, level, v);
    }
}

QImage ChannelProbe::tile(int channel, int level, int x, int y) {
    const TileKey k{level, x, y, channel};
    {
        std::lock_guard<std::mutex> lk(m_cacheMu);
        auto it = m_cache.find(k);
        if (it != m_cache.end()) {
            it->second.used = ++m_tick;
            return it->second.img;
        }
    }
    const QImage img = m_slide->decodeChannelTile(channel, level, x, y);
    std::lock_guard<std::mutex> lk(m_cacheMu);
    m_cache[k] = {img, ++m_tick};
    m_cacheBytes += quint64(img.sizeInBytes());
    while (m_cacheBytes > kCacheBytes && m_cache.size() > 1) {
        auto oldest = std::min_element(m_cache.begin(), m_cache.end(), [](const auto& a, const auto& b) { return a.second.used < b.second.used; });
        m_cacheBytes -= quint64(oldest->second.img.sizeInBytes());
        m_cache.erase(oldest);
    }
    return img;
}

QVector<double> ChannelProbe::valuesAt(QPointF p, int level) {
    const Slide* s = m_slide;
    if (!s || level < 0 || level >= s->levels().size()) return {};
    const int n = int(s->channels().size());
    QVector<double> out(n, std::numeric_limits<double>::quiet_NaN());
    const LevelInfo& l = s->levels()[level];
    const int px = int(std::floor(p.x() / l.downsample)), py = int(std::floor(p.y() / l.downsample));
    if (px < 0 || py < 0 || px >= l.width || py >= l.height) return out;
    const int tx = px / l.tileW, ty = py / l.tileH, ix = px - tx * l.tileW, iy = py - ty * l.tileH;
    for (int c = 0; c < n; ++c) {
        const QImage t = tile(c, level, tx, ty);
        if (t.isNull() || ix >= t.width() || iy >= t.height()) continue;
        const uchar* row = t.constScanLine(iy);
        out[c] = t.format() == QImage::Format_Grayscale16 ? reinterpret_cast<const quint16*>(row)[ix] : row[ix];
    }
    return out;
}
