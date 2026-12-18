#include "TileLoader.h"

#include "Slide.h"

TileLoader::TileLoader(const Slide* slide, int threads, std::function<void()> notify)
    : m_slide(slide), m_notify(std::move(notify)) {
    for (int i = 0; i < qMax(1, threads); ++i) m_threads.emplace_back([this] { run(); });
}

TileLoader::~TileLoader() {
    {
        std::lock_guard<std::mutex> lk(m_mu);
        m_stop = true;
    }
    m_cv.notify_all();
    for (auto& t : m_threads) t.join();
}

void TileLoader::setWanted(const std::vector<TileKey>& wanted) {
    {
        std::lock_guard<std::mutex> lk(m_mu);
        m_queue.clear();
        // Skip tiles being decoded or decoded but not yet collected; queueing
        // those again would decode (and upload) them twice.
        std::set<TileKey> done;
        for (const auto& r : m_results) done.insert(r.key);
        for (const auto& k : wanted)
            if (!m_inflight.count(k) && !done.count(k)) m_queue.push_back(k);
    }
    if (!wanted.empty()) m_cv.notify_all();
}

std::vector<LoadedTile> TileLoader::takeResults() {
    std::lock_guard<std::mutex> lk(m_mu);
    std::vector<LoadedTile> out;
    out.swap(m_results);
    return out;
}

std::pair<size_t, size_t> TileLoader::backlog() const {
    std::lock_guard<std::mutex> lk(m_mu);
    return {m_queue.size(), m_inflight.size()};
}

void TileLoader::run() {
    for (;;) {
        TileKey key;
        {
            std::unique_lock<std::mutex> lk(m_mu);
            m_cv.wait(lk, [this] { return m_stop || !m_queue.empty(); });
            if (m_stop) return;
            key = m_queue.front();
            m_queue.pop_front();
            m_inflight.insert(key);
        }
        LoadedTile t;
        t.key = key;
        t.image = key.channel >= 0 ? m_slide->decodeChannelTile(key.channel, key.level, key.x, key.y, &t.error)
                                   : m_slide->decodeTile(key.level, key.x, key.y, &t.error);
        {
            // Publish the result and clear in-flight together, so the view
            // never sees the tile as neither in flight nor delivered.
            std::lock_guard<std::mutex> lk(m_mu);
            m_results.push_back(std::move(t));
            m_inflight.erase(key);
        }
        if (m_notify) m_notify();
    }
}
