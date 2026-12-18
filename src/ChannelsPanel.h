// The Channels dock: how a fluorescence slide's channels are shown.
//
// One row per channel: an eye to show or hide it (any number can be on or
// off), its color (click to change), its name and its value under the
// pointer; below, its display window as a range slider over the channel's
// data range, drawn over the channel's histogram (from the overview level),
// with the start and end to type in on either side (double-click the
// slider for the default window). Above them: how channels combine (Add or Max), All /
// None / Reset, and a warning when many channels are shown at once, since
// each is read and kept separately. Right-click a row to show only it.
//
// Edits go to the slide (Slide::setDisplay) and are announced with
// displayChanged(); MainWindow redraws, saves them per slide and refreshes
// the navigator. For a brightfield slide the panel says there's nothing to
// show.
#pragma once

#include <QSettings>
#include <QVariantMap>
#include <QWidget>

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

#include "Slide.h"

class QComboBox;
class QLabel;
class QSpinBox;
class QToolButton;
class QVBoxLayout;
class QStackedWidget;

// A slider with two handles: the display window [start, end] within the
// range [lo, hi].
class RangeSlider : public QWidget {
    Q_OBJECT
public:
    explicit RangeSlider(QWidget* parent = nullptr);
    void setRange(double lo, double hi);
    void setValues(double start, double end);
    void setColor(const QColor& c);
    // Sample counts in equal bins over [lo, hi], drawn behind the window.
    void setHistogram(std::vector<quint32> counts, double lo, double hi);
    double start() const { return m_start; }
    double end() const { return m_end; }
    QSize sizeHint() const override { return {160, 24}; }
    QSize minimumSizeHint() const override { return {60, 24}; }

signals:
    void moved(double start, double end);  // while dragging
    void resetRequested();                 // double-click

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;

private:
    double toValue(double px) const;
    double toPx(double v) const;
    double m_lo = 0, m_hi = 255, m_start = 0, m_end = 255;
    QColor m_color = Qt::white;
    int m_drag = -1;  // 0 start, 1 end
    std::vector<quint32> m_hist;
    double m_histLo = 0, m_histHi = 0;
};

class ChannelsPanel : public QWidget {
    Q_OBJECT
public:
    explicit ChannelsPanel(QWidget* parent = nullptr);
    ~ChannelsPanel() override;

    // The slide whose channels to show (nullptr: none). Reads its display.
    void setSlide(Slide* slide);
    // Channels shown at once above which the panel warns about speed.
    static constexpr int kWarnChannels = 8;
    // Each channel's value under the pointer (ChannelProbe), or none.
    void setPointerValues(const QVector<double>& values);
    // Histogram bins per channel (tests).
    static constexpr int kHistBins = 128;

signals:
    void displayChanged();
    void histogramsReady();  // all computed (tests)

private:
    struct Row {
        QWidget* widget = nullptr;
        QToolButton* show = nullptr;  // the eye
        QLabel* name = nullptr;
        QToolButton* color = nullptr;
        RangeSlider* range = nullptr;
        QLabel* pointer = nullptr;  // value under the pointer
        QSpinBox* start = nullptr;
        QSpinBox* end = nullptr;
    };
    void startHistograms();
    void stopHistograms();
    std::thread m_histThread;
    std::shared_ptr<std::atomic<bool>> m_histCancel;
    void rebuild();
    void refreshRow(size_t i);
    void refreshWarning();
    void apply();  // to the slide, then displayChanged
    QString channelName(int channel) const;

    Slide* m_slide = nullptr;
    std::vector<ChannelDisplay> m_display;
    ChannelCombine m_combine = ChannelCombine::Add;
    std::vector<Row> m_rows;
    QStackedWidget* m_stack = nullptr;
    QComboBox* m_combineBox = nullptr;
    QLabel* m_warning = nullptr;
    QWidget* m_list = nullptr;
    QVBoxLayout* m_listLayout = nullptr;
};

// Display settings remembered per slide (by its autosave key), when they
// differ from the slide's defaults.
namespace channelsettings {
// Applies the saved settings for `key` to the slide, if any match its channels.
void restore(const QString& key, Slide& slide);
void save(const QString& key, const Slide& slide);
}  // namespace channelsettings
