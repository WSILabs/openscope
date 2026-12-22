// Built-in benchmarks: tour (time to settle at 24 fixed viewports over four
// zoom levels) and pan (frame times over a scripted pan-and-zoom).
// With --novsync frames aren't held to the display's refresh, so the pan's
// frame times show the headroom (144 Hz needs p99 under 6.9 ms); GPU time
// per frame is reported either way.
#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QString>

#include <vector>

#include "SlideView.h"

class Bench {
public:
    enum Kind { Tour, Pan };
    Bench(SlideView* view, Kind kind, QString outPath);
    // Called after every rendered frame.
    void step();
    QJsonObject extra;  // merged into the result

private:
    enum State { Warmup, TourStop, TourPause, PanPrep, Panning, PanCatchUp, Done };
    void finish();

    SlideView* m_view;
    Kind m_kind;
    QString m_out;
    State m_state;
    QElapsedTimer m_clock;
    qint64 m_t0 = 0, m_until = -1;
    std::vector<Viewport> m_stops;
    int m_stop = 0;
    quint64 m_tiles0 = 0;
    struct StopResult { double scale; qint64 ms; quint64 tiles; };
    std::vector<StopResult> m_results;
    std::vector<double> m_gaps;
    std::vector<double> m_renderMs;
    std::vector<double> m_gpuMs;  // GPU time per frame (when the backend says)
    bool m_recording = false;
    qint64 m_lastFrame = -1;
    std::vector<size_t> m_backlog;
    quint64 m_frameNo = 0;
    qint64 m_catchUp = 0;
};
