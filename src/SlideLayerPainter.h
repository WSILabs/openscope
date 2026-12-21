// Paints slide-layer (annotation) tiles on worker threads, so rasterizing
// many annotations never stalls a frame. Like TileLoader: the view replaces
// the wanted list every frame and collects finished tiles.
//
// The paint callbacks run on the workers and must be thread-safe (the
// annotation model takes a read lock while painting).
#pragma once

#include <QImage>
#include <QRectF>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#include "TileLoader.h"  // TileKey

// Where the slide layer's time goes, for benchmarks (--bench prints them).
// Summed over all painter threads since the last reset().
struct SlideLayerStats {
    std::atomic<qint64> tiles{0};       // painted (with content)
    std::atomic<qint64> emptyTiles{0};  // skipped: no content
    std::atomic<qint64> probeNs{0};     // HasContentFn
    std::atomic<qint64> paintNs{0};     // PaintFn, including queryNs
    std::atomic<qint64> queryNs{0};     // finding the features (paintAnnotations)
    std::atomic<qint64> features{0};    // features drawn
    void reset() { tiles = 0, emptyTiles = 0, probeNs = 0, paintNs = 0, queryNs = 0, features = 0; }
};
SlideLayerStats& slideLayerStats();

class SlideLayerPainter {
public:
    using PaintFn = std::function<void(QPainter&, const QRectF& slideRect, double scale, int rotation)>;
    using HasContentFn = std::function<bool(const QRectF& slideRect)>;

    struct Request {
        TileKey key;
        QRectF rect;       // level-0 px covered by the tile
        double scale;      // logical px per level-0 px
        double margin;     // level-0 px around rect to test for content
        int px;            // tile edge, device px
        qreal dpr;
        quint64 gen;       // model generation when requested
        int rotation = 0;  // the view's, degrees clockwise
    };
    struct Result {
        TileKey key;
        quint64 gen;
        QImage image;      // null when the tile is empty
    };

    SlideLayerPainter(PaintFn paint, HasContentFn hasContent, int threads, std::function<void()> notify);
    ~SlideLayerPainter();

    // Replaces the queue (front = most urgent); tiles in flight aren't requeued.
    void setWanted(std::vector<Request> wanted);
    std::vector<Result> take();
    size_t busy() const;  // queued + in flight + uncollected

private:
    void run();

    PaintFn m_paint;
    HasContentFn m_hasContent;
    std::function<void()> m_notify;
    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::deque<Request> m_queue;
    std::set<TileKey> m_inflight;
    std::vector<Result> m_results;
    bool m_stop = false;
    std::vector<std::thread> m_threads;
};
