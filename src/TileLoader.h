// TileLoader: decodes tiles on a pool of worker threads. The view replaces
// the queue every frame with the tiles it currently wants (most important
// first), so tiles the view has moved away from are dropped, not decoded.
#pragma once

#include <QImage>
#include <QString>

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

class Slide;

// A tile of a level; `channel` >= 0 for one channel of a fluorescence slide
// (Slide::decodeChannelTile), -1 for the RGB (or composite) tile.
struct TileKey {
    int level = 0, x = 0, y = 0;
    int channel = -1;
    bool operator<(const TileKey& o) const {
        return level != o.level ? level < o.level : x != o.x ? x < o.x : y != o.y ? y < o.y : channel < o.channel;
    }
    bool operator==(const TileKey& o) const { return level == o.level && x == o.x && y == o.y && channel == o.channel; }
    // The tile's place, whatever its channel.
    TileKey position() const { return {level, x, y}; }
};

struct LoadedTile {
    TileKey key;
    QImage image;  // null if decoding failed
    QString error;
};

class TileLoader {
public:
    // `notify` is called from a worker thread whenever a tile is ready.
    TileLoader(const Slide* slide, int threads, std::function<void()> notify);
    ~TileLoader();

    void setWanted(const std::vector<TileKey>& wanted);
    std::vector<LoadedTile> takeResults();
    // (queued, in flight)
    std::pair<size_t, size_t> backlog() const;

private:
    void run();

    const Slide* m_slide;
    std::function<void()> m_notify;
    mutable std::mutex m_mu;
    std::condition_variable m_cv;
    std::deque<TileKey> m_queue;
    std::set<TileKey> m_inflight;
    std::vector<LoadedTile> m_results;
    bool m_stop = false;
    std::vector<std::thread> m_threads;
};
