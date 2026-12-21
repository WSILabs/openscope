#include "SlideLayerPainter.h"

#include <QElapsedTimer>
#include <QPainter>

SlideLayerStats& slideLayerStats() {
    static SlideLayerStats s;
    return s;
}

SlideLayerPainter::SlideLayerPainter(PaintFn paint, HasContentFn hasContent, int threads, std::function<void()> notify)
    : m_paint(std::move(paint)), m_hasContent(std::move(hasContent)), m_notify(std::move(notify)) {
    for (int i = 0; i < threads; ++i) m_threads.emplace_back([this] { run(); });
}

SlideLayerPainter::~SlideLayerPainter() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
        m_queue.clear();
    }
    m_cv.notify_all();
    for (auto& t : m_threads) t.join();
}

void SlideLayerPainter::setWanted(std::vector<Request> wanted) {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_queue.clear();
        // Skip tiles being painted or painted but not yet collected.
        std::set<TileKey> done;
        for (const auto& r : m_results) done.insert(r.key);
        for (auto& r : wanted)
            if (!m_inflight.count(r.key) && !done.count(r.key)) m_queue.push_back(std::move(r));
    }
    m_cv.notify_all();
}

std::vector<SlideLayerPainter::Result> SlideLayerPainter::take() {
    std::lock_guard<std::mutex> lock(m_mutex);
    return std::exchange(m_results, {});
}

size_t SlideLayerPainter::busy() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_queue.size() + m_inflight.size() + m_results.size();
}

void SlideLayerPainter::run() {
    for (;;) {
        Request r;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_cv.wait(lock, [this] { return m_stop || !m_queue.empty(); });
            if (m_stop) return;
            r = std::move(m_queue.front());
            m_queue.pop_front();
            m_inflight.insert(r.key);
        }
        Result res{r.key, r.gen, {}};
        const QRectF probe = r.rect.adjusted(-r.margin, -r.margin, r.margin, r.margin);
        SlideLayerStats& st = slideLayerStats();
        QElapsedTimer clock;
        clock.start();
        const bool content = !m_hasContent || m_hasContent(probe);
        st.probeNs += clock.nsecsElapsed();
        if (content) {
            clock.restart();
            // Painted in QPainter's own format (others convert every span,
            // ~40% slower on big fills), then turned into the texture's once.
            QImage img(r.px, r.px, QImage::Format_ARGB32_Premultiplied);
            img.setDevicePixelRatio(r.dpr);
            img.fill(Qt::transparent);
            {
                QPainter p(&img);
                m_paint(p, r.rect, r.scale, r.rotation);
            }
            img.convertTo(QImage::Format_RGBA8888_Premultiplied);
            res.image = std::move(img);
            st.paintNs += clock.nsecsElapsed();
            ++st.tiles;
        } else {
            ++st.emptyTiles;
        }
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_inflight.erase(r.key);
            m_results.push_back(std::move(res));
        }
        if (m_notify) m_notify();
    }
}
