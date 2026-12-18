// The stored value of each fluorescence channel at a point, for the status
// bar and the Channels dock: read on a worker thread (latest request only)
// from the level being shown, with a small cache of decoded channel tiles,
// so moving the pointer within a tile costs nothing.
#pragma once

#include <QObject>
#include <QPointF>
#include <QVector>

#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>

#include "Slide.h"
#include "TileLoader.h"

class ChannelProbe : public QObject {
    Q_OBJECT
public:
    explicit ChannelProbe(QObject* parent = nullptr);
    ~ChannelProbe() override;

    // The slide to read (nullptr: none). Waits for a read in progress, so
    // call it before the slide goes away.
    void setSlide(const Slide* slide);
    // Asks for the values at level-0 point `p`, read from `level`. A newer
    // request replaces one not yet started.
    void request(QPointF p, int level);

    // The values now, read on this thread (tests; the same as a request).
    QVector<double> valuesAt(QPointF p, int level);

signals:
    // One value per channel; NaN outside the image or where it failed.
    void values(QPointF p, int level, QVector<double> v);

private:
    void run();
    QImage tile(int channel, int level, int x, int y);

    std::thread m_thread;
    std::mutex m_mu;
    std::condition_variable m_cv;
    const Slide* m_slide = nullptr;
    bool m_stop = false, m_has = false, m_busy = false;
    QPointF m_p;
    int m_level = 0;
    // Decoded channel tiles, least recently used dropped past kCacheBytes.
    struct Cached {
        QImage img;
        quint64 used = 0;
    };
    std::mutex m_cacheMu;
    std::map<TileKey, Cached> m_cache;
    quint64 m_cacheBytes = 0, m_tick = 0;
    static constexpr quint64 kCacheBytes = 96ull << 20;
};
