#include "ChannelsPanel.h"

#include <QColorDialog>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "VisibilityEye.h"

// ---- RangeSlider ----------------------------------------------------------

namespace {
constexpr double kHandle = 5;  // handle half-width, px
}

RangeSlider::RangeSlider(QWidget* parent) : QWidget(parent) {
    setMouseTracking(false);
    setCursor(Qt::SizeHorCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void RangeSlider::setRange(double lo, double hi) {
    m_lo = lo;
    m_hi = hi > lo ? hi : lo + 1;
    update();
}

void RangeSlider::setValues(double start, double end) {
    m_start = start;
    m_end = end;
    update();
}

void RangeSlider::setColor(const QColor& c) {
    m_color = c;
    update();
}

void RangeSlider::setHistogram(std::vector<quint32> counts, double lo, double hi) {
    m_hist = std::move(counts);
    m_histLo = lo;
    m_histHi = hi;
    update();
}

double RangeSlider::toPx(double v) const {
    const double w = width() - 2 * kHandle;
    return kHandle + (std::clamp(v, m_lo, m_hi) - m_lo) / (m_hi - m_lo) * w;
}

double RangeSlider::toValue(double px) const {
    const double w = std::max(1.0, width() - 2 * kHandle);
    return std::round(m_lo + std::clamp((px - kHandle) / w, 0.0, 1.0) * (m_hi - m_lo));
}

void RangeSlider::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const double cy = height() / 2.0;
    const QColor groove = palette().color(QPalette::Mid);
    p.setPen(Qt::NoPen);
    // The histogram behind it, on a log scale (background dwarfs signal).
    if (!m_hist.empty() && m_histHi > m_histLo) {
        const double top = std::log1p(double(*std::max_element(m_hist.begin(), m_hist.end())));
        if (top > 0) {
            QPainterPath path;
            const double base = height() - 1;
            path.moveTo(toPx(m_histLo), base);
            const double bw = (m_histHi - m_histLo) / double(m_hist.size());
            for (size_t i = 0; i < m_hist.size(); ++i) {
                const double y = base - std::log1p(double(m_hist[i])) / top * (height() - 3);
                path.lineTo(toPx(m_histLo + i * bw), y);
                path.lineTo(toPx(m_histLo + (i + 1) * bw), y);
            }
            path.lineTo(toPx(m_histHi), base);
            path.closeSubpath();
            QColor fill = palette().color(QPalette::WindowText);
            fill.setAlphaF(0.22f);
            p.setBrush(fill);
            p.drawPath(path);
        }
    }
    p.setBrush(groove);
    p.drawRoundedRect(QRectF(kHandle, cy - 2, width() - 2 * kHandle, 4), 2, 2);
    // The window: dark at start rising to the channel's color at end.
    const double x0 = toPx(m_start), x1 = toPx(m_end);
    QLinearGradient g(x0, 0, x1, 0);
    g.setColorAt(0, Qt::black);
    g.setColorAt(1, m_color);
    p.setBrush(g);
    p.drawRect(QRectF(std::min(x0, x1), cy - 3, std::abs(x1 - x0), 6));
    p.setPen(QPen(palette().color(QPalette::WindowText), 1));
    p.setBrush(palette().color(QPalette::Button));
    for (double x : {x0, x1}) p.drawRoundedRect(QRectF(x - kHandle + 1, 1, 2 * kHandle - 2, height() - 2), 2, 2);
}

void RangeSlider::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    const double x = e->position().x();
    m_drag = std::abs(x - toPx(m_start)) <= std::abs(x - toPx(m_end)) ? 0 : 1;
    if (m_start == m_end) m_drag = x < toPx(m_start) ? 0 : 1;
    mouseMoveEvent(e);
}

void RangeSlider::mouseMoveEvent(QMouseEvent* e) {
    if (m_drag < 0) return;
    const double v = toValue(e->position().x());
    if (m_drag == 0) m_start = std::min(v, m_end);
    else m_end = std::max(v, m_start);
    update();
    emit moved(m_start, m_end);
}

void RangeSlider::mouseReleaseEvent(QMouseEvent*) { m_drag = -1; }

void RangeSlider::mouseDoubleClickEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) emit resetRequested();
}

// ---- ChannelsPanel --------------------------------------------------------

namespace {
QIcon swatch(const QColor& c) {
    QPixmap pm(16, 16);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setPen(QColor(0, 0, 0, 120));
    p.setBrush(c);
    p.drawRect(QRect(1, 1, 13, 13));
    return QIcon(pm);
}

QString number(double v) { return QString::number(v, 'f', 0); }
}  // namespace

ChannelsPanel::ChannelsPanel(QWidget* parent) : QWidget(parent) {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(4, 4, 4, 4);
    m_stack = new QStackedWidget;
    outer->addWidget(m_stack);

    auto* none = new QLabel(tr("Channels appear here for a fluorescence slide."));
    none->setWordWrap(true);
    none->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    none->setObjectName("noChannels");
    m_stack->addWidget(none);

    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 0, 0);
    auto* top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Combine:")));
    m_combineBox = new QComboBox;
    m_combineBox->setObjectName("combine");
    m_combineBox->addItem(tr("Add"));
    m_combineBox->addItem(tr("Max"));
    m_combineBox->setToolTip(tr("Add: colors sum, as in OMERO; many channels saturate toward white.\n"
                                "Max: each pixel takes the brightest channel's color."));
    connect(m_combineBox, &QComboBox::activated, this, [this](int i) {
        m_combine = i == 1 ? ChannelCombine::Max : ChannelCombine::Add;
        apply();
    });
    top->addWidget(m_combineBox);
    top->addStretch();
    auto button = [&](const QString& text, const QString& name, const QString& tip, auto fn) {
        auto* b = new QPushButton(text);
        b->setObjectName(name);
        b->setToolTip(tip);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, fn);
        top->addWidget(b);
    };
    button(tr("All"), "allOn", tr("Show every channel"), [this] {
        for (auto& d : m_display) d.visible = true;
        apply();
    });
    button(tr("None"), "allOff", tr("Hide every channel"), [this] {
        for (auto& d : m_display) d.visible = false;
        apply();
    });
    button(tr("Reset"), "reset", tr("The slide's default colors, windows and combining"), [this] {
        if (!m_slide) return;
        m_display = m_slide->displayDefaults();
        m_combine = m_slide->defaultCombine();
        apply();
    });
    v->addLayout(top);

    m_warning = new QLabel;
    m_warning->setObjectName("warning");
    m_warning->setWordWrap(true);
    m_warning->setStyleSheet(QStringLiteral("QLabel { color: #e0a030; }"));
    m_warning->hide();
    v->addWidget(m_warning);

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list = new QWidget;
    m_listLayout = new QVBoxLayout(m_list);
    m_listLayout->setContentsMargins(0, 0, 0, 0);
    m_listLayout->setSpacing(2);
    m_listLayout->addStretch();
    scroll->setWidget(m_list);
    v->addWidget(scroll, 1);
    m_stack->addWidget(page);
}

ChannelsPanel::~ChannelsPanel() { stopHistograms(); }

void ChannelsPanel::setSlide(Slide* slide) {
    stopHistograms();  // it may be reading the slide that's going
    m_slide = slide && slide->isFluorescence() ? slide : nullptr;
    if (m_slide) {
        m_display = m_slide->display();
        m_combine = m_slide->combine();
    } else {
        m_display.clear();
    }
    rebuild();
    if (m_slide) startHistograms();
}

void ChannelsPanel::stopHistograms() {
    if (m_histCancel) *m_histCancel = true;
    if (m_histThread.joinable()) m_histThread.join();
    m_histCancel.reset();
}

// Each channel's histogram over its data range, on a worker thread (the
// overview level of every channel: a few hundred ms for dozens of 16-bit
// channels), delivered row by row.
void ChannelsPanel::startHistograms() {
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    m_histCancel = cancel;
    const Slide* s = m_slide;
    const std::vector<ChannelDisplay> defs = s->displayDefaults();
    QPointer<ChannelsPanel> self(this);
    m_histThread = std::thread([self, s, defs, cancel] {
        for (const ChannelDisplay& d : defs) {
            if (*cancel) return;
            const double lo = d.min, hi = std::max(d.max, d.min + 1);
            std::vector<quint32> h = s->channelHistogram(d.channel, lo, hi + 1, kHistBins);
            QMetaObject::invokeMethod(self, [self, cancel, c = d.channel, h = std::move(h), lo, hi]() mutable {
                if (!self || *cancel) return;
                for (size_t i = 0; i < self->m_display.size(); ++i)
                    if (self->m_display[i].channel == c && i < self->m_rows.size()) self->m_rows[i].range->setHistogram(std::move(h), lo, hi + 1);
            }, Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(self, [self, cancel] {
            if (self && !*cancel) emit self->histogramsReady();
        }, Qt::QueuedConnection);
    });
}

void ChannelsPanel::setPointerValues(const QVector<double>& values) {
    for (size_t i = 0; i < m_rows.size(); ++i) {
        const int c = m_display[i].channel;
        const bool has = c >= 0 && c < values.size() && !std::isnan(values[c]);
        m_rows[i].pointer->setText(has ? number(values[c]) : QString());
    }
}

QString ChannelsPanel::channelName(int channel) const {
    const auto& info = m_slide->channels();
    const QString name = channel >= 0 && channel < int(info.size()) ? info[size_t(channel)].name : QString();
    return name.isEmpty() ? tr("Channel %1").arg(channel + 1) : name;
}

void ChannelsPanel::rebuild() {
    for (Row& r : m_rows) delete r.widget;
    m_rows.clear();
    m_stack->setCurrentIndex(m_slide ? 1 : 0);
    if (!m_slide) return;
    m_combineBox->setCurrentIndex(m_combine == ChannelCombine::Max ? 1 : 0);
    for (size_t i = 0; i < m_display.size(); ++i) {
        Row r;
        r.widget = new QWidget;
        r.widget->setObjectName(QStringLiteral("channel%1").arg(i));
        auto* g = new QVBoxLayout(r.widget);
        g->setContentsMargins(0, 2, 0, 2);
        g->setSpacing(1);
        auto* line = new QHBoxLayout;
        r.show = eyeButton();
        r.show->setToolTip(tr("Show or hide this channel (right-click the row to show only it)"));
        connect(r.show, &QToolButton::clicked, this, [this, i] {
            m_display[i].visible = !m_display[i].visible;
            apply();
        });
        r.name = new QLabel(channelName(m_display[i].channel));
        r.color = new QToolButton;
        r.color->setAutoRaise(true);
        r.color->setToolTip(tr("Color"));
        connect(r.color, &QToolButton::clicked, this, [this, i] {
            const QColor c = QColorDialog::getColor(m_display[i].color, this, tr("Channel Color"));
            if (!c.isValid()) return;
            m_display[i].color = c;
            apply();
        });
        r.pointer = new QLabel;
        r.pointer->setObjectName("pointerValue");
        r.pointer->setToolTip(tr("The channel's value under the pointer"));
        r.pointer->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        r.pointer->setMinimumWidth(QFontMetrics(r.pointer->font()).horizontalAdvance(QStringLiteral("00000")));
        line->addWidget(r.show);
        line->addWidget(r.color);
        line->addWidget(r.name, 1);
        line->addWidget(r.pointer);
        g->addLayout(line);
        // Start, the window over the histogram, end.
        const ChannelDisplay& d0 = m_display[i];
        const int bits = m_slide->channels()[size_t(d0.channel)].bits;
        auto spin = [&](const char* name, const QString& tip) {
            auto* sb = new QSpinBox;
            sb->setObjectName(name);
            sb->setRange(0, (1 << bits));  // one above the top: a constant channel's end
            sb->setButtonSymbols(QAbstractSpinBox::NoButtons);
            sb->setKeyboardTracking(false);  // applied on Enter or leaving it
            sb->setAlignment(Qt::AlignRight);
            sb->setFixedWidth(QFontMetrics(sb->font()).horizontalAdvance(QStringLiteral("000000")) + 8);
            sb->setToolTip(tip);
            return sb;
        };
        r.start = spin("start", tr("Window start: at or below it, the channel is black"));
        r.end = spin("end", tr("Window end: at or above it, the channel is at full color"));
        connect(r.start, &QSpinBox::valueChanged, this, [this, i](int v) {
            m_display[i].start = v;
            m_display[i].end = std::max(m_display[i].end, double(v));
            apply();
        });
        connect(r.end, &QSpinBox::valueChanged, this, [this, i](int v) {
            m_display[i].end = v;
            m_display[i].start = std::min(m_display[i].start, double(v));
            apply();
        });
        auto* windowLine = new QHBoxLayout;
        windowLine->setSpacing(4);
        r.range = new RangeSlider;
        r.range->setToolTip(tr("Display window over the channel's histogram: drag the ends (double-click for the default)"));
        connect(r.range, &RangeSlider::moved, this, [this, i](double s, double e) {
            m_display[i].start = s;
            m_display[i].end = e;
            apply();
        });
        connect(r.range, &RangeSlider::resetRequested, this, [this, i] {
            const auto& defs = m_slide->displayDefaults();
            for (const ChannelDisplay& d : defs)
                if (d.channel == m_display[i].channel) {
                    m_display[i].start = d.start;
                    m_display[i].end = d.end;
                }
            apply();
        });
        windowLine->addWidget(r.start);
        windowLine->addWidget(r.range, 1);
        windowLine->addWidget(r.end);
        g->addLayout(windowLine);
        r.widget->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(r.widget, &QWidget::customContextMenuRequested, this, [this, i](const QPoint& at) {
            QMenu menu;
            menu.addAction(tr("Show Only This Channel"), this, [this, i] {
                for (size_t j = 0; j < m_display.size(); ++j) m_display[j].visible = j == i;
                apply();
            });
            menu.exec(m_rows[i].widget->mapToGlobal(at));
        });
        m_listLayout->insertWidget(int(i), r.widget);
        m_rows.push_back(r);
    }
    for (size_t i = 0; i < m_rows.size(); ++i) refreshRow(i);
    refreshWarning();
}

void ChannelsPanel::refreshRow(size_t i) {
    const ChannelDisplay& d = m_display[i];
    Row& r = m_rows[i];
    setEye(r.show, d.visible);
    r.name->setEnabled(d.visible);  // dimmed when hidden
    r.color->setIcon(swatch(d.color));
    r.range->setColor(d.color);
    r.range->setRange(std::min(d.min, d.start), std::max(d.max, d.end));
    r.range->setValues(d.start, d.end);
    for (auto [box, v] : {std::pair{r.start, d.start}, std::pair{r.end, d.end}}) {
        const QSignalBlocker b(box);
        box->setValue(int(std::lround(v)));
    }
}

void ChannelsPanel::refreshWarning() {
    const int shown = int(std::count_if(m_display.begin(), m_display.end(), [](const ChannelDisplay& d) { return d.visible; }));
    m_warning->setVisible(shown > kWarnChannels);
    m_warning->setText(tr("%1 channels shown: each is read separately, so tiles load about %1× slower and use %1× the memory.")
                           .arg(shown));
}

void ChannelsPanel::apply() {
    if (!m_slide) return;
    m_slide->setDisplay(m_display, m_combine);
    {
        const QSignalBlocker b(m_combineBox);
        m_combineBox->setCurrentIndex(m_combine == ChannelCombine::Max ? 1 : 0);
    }
    for (size_t i = 0; i < m_rows.size(); ++i) refreshRow(i);
    refreshWarning();
    emit displayChanged();
}

// ---- per-slide settings ---------------------------------------------------

namespace channelsettings {

void restore(const QString& key, Slide& slide) {
    if (key.isEmpty() || !slide.isFluorescence()) return;
    const QVariantMap saved = QSettings().value("channels/displays").toMap().value(key).toMap();
    if (saved.isEmpty()) return;
    std::vector<ChannelDisplay> d = slide.displayDefaults();
    const QVariantList list = saved.value("channels").toList();
    if (list.size() != qsizetype(d.size())) return;  // not this slide's channels
    std::vector<ChannelDisplay> out;
    for (const QVariant& v : list) {
        const QVariantMap m = v.toMap();
        const int c = m.value("channel", -1).toInt();
        auto it = std::find_if(d.begin(), d.end(), [c](const ChannelDisplay& e) { return e.channel == c; });
        if (it == d.end()) return;
        ChannelDisplay e = *it;
        const QColor color(m.value("color").toString());
        if (color.isValid()) e.color = color;
        e.visible = m.value("visible", true).toBool();
        e.start = m.value("start", e.start).toDouble();
        e.end = m.value("end", e.end).toDouble();
        out.push_back(e);
    }
    slide.setDisplay(out, saved.value("combine").toString() == QLatin1String("max") ? ChannelCombine::Max : ChannelCombine::Add);
}

void save(const QString& key, const Slide& slide) {
    if (key.isEmpty() || !slide.isFluorescence()) return;
    QSettings st;
    QVariantMap all = st.value("channels/displays").toMap();
    const std::vector<ChannelDisplay> d = slide.display();
    if (d == slide.displayDefaults() && slide.combine() == slide.defaultCombine()) {
        all.remove(key);
    } else {
        QVariantList list;
        for (const ChannelDisplay& e : d)
            list << QVariantMap{{"channel", e.channel}, {"color", e.color.name()}, {"visible", e.visible}, {"start", e.start}, {"end", e.end}};
        all.insert(key, QVariantMap{{"combine", slide.combine() == ChannelCombine::Max ? "max" : "add"}, {"channels", list}});
    }
    if (all.isEmpty()) st.remove("channels/displays");
    else st.setValue("channels/displays", all);
}

}  // namespace channelsettings
