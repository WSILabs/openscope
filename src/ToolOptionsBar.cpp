#include "ToolOptionsBar.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QSettings>
#include <QSpinBox>

#include <algorithm>
#include <cmath>

#include "PropertiesPanel.h"

namespace {

QWidget* page(QWidget* parent, std::initializer_list<QWidget*> widgets) {
    auto* w = new QWidget(parent);
    auto* row = new QHBoxLayout(w);
    row->setContentsMargins(4, 0, 4, 0);
    row->setSpacing(6);
    for (QWidget* c : widgets) row->addWidget(c);
    return w;
}

QDoubleSpinBox* sizeSpin() {
    auto* s = new QDoubleSpinBox;
    s->setKeyboardTracking(false);
    return s;
}

// The shape tools, in ToolOptions' and m_shapes' order.
struct ShapeInfo {
    AnnotationTool::Mode mode;
    const char* key;  // settings and object names
    bool twoSides;    // width x height; else one size, or an area
};
const ShapeInfo kShapes[] = {{AnnotationTool::Rectangle, "rect", true},
                             {AnnotationTool::Square, "square", false},
                             {AnnotationTool::Ellipse, "ellipse", true},
                             {AnnotationTool::Circle, "circle", false}};
constexpr double kPi = 3.14159265358979323846;

ToolOptions::FixedSize& shapeSize(ToolOptions& o, int i) { return *AnnotationTool::fixedSizeOf(o, kShapes[i].mode); }

// A square's or circle's area from its side or diameter, and back (in the
// unit squared).
double areaOf(int i, double w) { return kShapes[i].mode == AnnotationTool::Circle ? kPi * w * w / 4 : w * w; }
double sizeOf(int i, double area) { return kShapes[i].mode == AnnotationTool::Circle ? 2 * std::sqrt(area / kPi) : std::sqrt(area); }

QSpinBox* pxSpin(int min, int max) {
    auto* s = new QSpinBox;
    s->setRange(min, max);
    s->setSuffix(QStringLiteral(" px"));
    s->setKeyboardTracking(false);
    return s;
}

QIcon markerIcon(Feature::Marker m, const QColor& c) {
    QPixmap pm(16, 16);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(c, 1.5));
    p.setBrush(Qt::NoBrush);
    drawMarker(p, QPointF(8, 8), m, 11);
    return pm;
}

QString lengthUm(double um) {
    return um >= 1000 ? QObject::tr("%1 mm").arg(um / 1000, 0, 'f', 2) : QObject::tr("%1 µm").arg(um, 0, 'f', um < 10 ? 1 : 0);
}

const char* kGroup = "toolOptions/";

}  // namespace

ToolOptionsBar::ToolOptionsBar(AnnotationTool* tool, SlideView* view, QWidget* parent)
    : QToolBar(tr("Tool options"), parent), m_tool(tool), m_view(view) {
    setObjectName(QStringLiteral("toolOptions"));
    m_title = new QLabel;
    QFont bold = m_title->font();
    bold.setBold(true);
    m_title->setFont(bold);
    m_title->setContentsMargins(6, 0, 6, 0);
    addWidget(m_title);

    // Brush, eraser, nudge.
    m_brushSize = new QDoubleSpinBox;
    m_brushSize->setKeyboardTracking(false);
    m_brushSize->setToolTip(tr("Brush diameter (Alt+wheel)"));
    m_brushEquiv = new QLabel;
    m_brushFixed = new QCheckBox(tr("Fixed in µm"));
    m_brushFixed->setToolTip(tr("Keep the brush's physical size as you zoom, instead of its size on screen"));
    m_pages[BrushPage] = addWidget(page(this, {new QLabel(tr("Size:")), m_brushSize, m_brushEquiv, m_brushFixed}));

    // Point.
    m_marker = new QComboBox;
    const QColor fg = palette().color(QPalette::WindowText);
    const std::pair<Feature::Marker, QString> markers[] = {{Feature::Marker::Circle, tr("Circle")},
                                                           {Feature::Marker::Square, tr("Square")},
                                                           {Feature::Marker::Diamond, tr("Diamond")},
                                                           {Feature::Marker::Cross, tr("Cross")}};
    for (const auto& [m, name] : markers) m_marker->addItem(markerIcon(m, fg), name, int(m));
    m_markerSize = pxSpin(int(Feature::kMinMarkerSize), int(Feature::kMaxMarkerSize));
    m_markerSize->setToolTip(tr("Marker diameter on screen"));
    m_pages[PointPage] = addWidget(page(this, {new QLabel(tr("Marker:")), m_marker, new QLabel(tr("Size:")), m_markerSize}));

    // Arrow.
    m_arrowSize = pxSpin(int(Feature::kMinArrowSize), int(Feature::kMaxArrowSize));
    m_arrowSize->setToolTip(tr("Arrowhead length on screen"));
    m_pages[ArrowPage] = addWidget(page(this, {new QLabel(tr("Arrowhead:")), m_arrowSize}));

    // Freehand.
    m_tolerance = new QDoubleSpinBox;
    m_tolerance->setRange(0, 20);
    m_tolerance->setSingleStep(0.5);
    m_tolerance->setDecimals(1);
    m_tolerance->setSuffix(QStringLiteral(" px"));
    m_tolerance->setKeyboardTracking(false);
    m_tolerance->setToolTip(tr("How far the outline may stray from the stroke when it's simplified (0 keeps every point)"));
    m_penRedraw = new QCheckBox(tr("Pen redraws border"));
    m_penRedraw->setToolTip(tr("A stroke from the selected shape's border back to it redraws that stretch of border"));
    m_penSnap = pxSpin(2, 40);
    m_penSnap->setToolTip(tr("How close to the border the pen stroke must start and end"));
    m_penWithin = new QLabel(tr("within"));
    m_pages[FreehandPage] = addWidget(page(this, {new QLabel(tr("Smoothing:")), m_tolerance, m_penRedraw, m_penWithin, m_penSnap}));

    // Rectangle, square, ellipse, circle: a fixed size.
    const QString what[] = {tr("a rectangle"), tr("a square"), tr("an ellipse"), tr("a circle")};
    for (int i = 0; i < 4; ++i) {
        ShapeWidgets& s = m_shapes[i];
        s.fixed = new QCheckBox(tr("Fixed size:"));
        s.fixed->setToolTip(tr("Click to place %1 of this size, centered on the click").arg(what[i]));
        s.a = sizeSpin();
        s.unit = new QComboBox;
        s.unit->addItem(QStringLiteral("µm"), int(ToolOptions::Unit::Um));
        s.unit->addItem(QStringLiteral("px"), int(ToolOptions::Unit::Px));
        s.unit->setToolTip(tr("Micrometers, or the slide's own pixels (full resolution)"));
        s.info = new QLabel;
        QWidget* w;
        if (kShapes[i].twoSides) {
            s.a->setToolTip(tr("Width"));
            s.b = sizeSpin();
            s.b->setToolTip(tr("Height"));
            w = page(this, {s.fixed, s.a, new QLabel(QStringLiteral("×")), s.b, s.unit, s.info});
        } else {
            const bool circle = kShapes[i].mode == AnnotationTool::Circle;
            s.by = new QComboBox;
            s.by->addItem(circle ? tr("Diameter") : tr("Side"), false);
            s.by->addItem(tr("Area"), true);
            s.by->setToolTip(circle ? tr("Enter the diameter, or the area (a microscope's field of view, say)") : tr("Enter the side, or the area"));
            w = page(this, {s.fixed, s.by, s.a, s.unit, s.info});
        }
        m_pages[RectPage + i] = addWidget(w);
        const QString key = QLatin1String(kShapes[i].key);
        s.fixed->setObjectName(key + "Fixed");
        s.a->setObjectName(key + (kShapes[i].twoSides ? "Width" : "Size"));
        if (s.b) s.b->setObjectName(key + "Height");
        if (s.by) s.by->setObjectName(key + "By");
        s.unit->setObjectName(key + "Unit");
        s.info->setObjectName(key + "Info");
    }

    // Magic wand.
    m_wandTolerance = new QDoubleSpinBox;
    m_wandTolerance->setRange(1, 100);
    m_wandTolerance->setDecimals(0);
    m_wandTolerance->setSuffix(QStringLiteral(" ΔE"));
    m_wandTolerance->setKeyboardTracking(false);
    m_wandTolerance->setToolTip(tr("How different in color (CIELAB ΔE) a pixel may be from the sample and still be picked; "
                                   "about 2 is just noticeable"));
    m_wandSample = new QComboBox;
    for (int n : {1, 3, 5, 9}) m_wandSample->addItem(n == 1 ? tr("Point") : tr("%1 × %1 average").arg(n), n);
    m_wandSample->setToolTip(tr("The color to match: the clicked pixel, or the average of a square around it"));
    m_wandContiguous = new QCheckBox(tr("Contiguous"));
    m_wandContiguous->setToolTip(tr("Only pixels connected to the click; off: every matching pixel on screen"));
    m_pages[WandPage] = addWidget(page(this, {new QLabel(tr("Tolerance:")), m_wandTolerance, new QLabel(tr("Sample:")), m_wandSample, m_wandContiguous}));

    // Smart outline.
    m_samPrompt = new QComboBox;
    m_samPrompt->addItem(tr("Point"), int(ToolOptions::SamPrompt::Point));
    m_samPrompt->addItem(tr("Circle"), int(ToolOptions::SamPrompt::Circle));
    m_samPrompt->setToolTip(tr("What SAM is asked about: the object under the pointer, or the object containing the points of a circle "
                               "around it (steadier)"));
    m_samSize = new QComboBox;
    for (int sz : ToolOptions::kSamSizes) m_samSize->addItem(tr("%1 px").arg(sz), sz);
    m_samSize->setToolTip(tr("The circle's or square's size on screen (Alt+wheel)"));
    m_pages[SamPage] = addWidget(page(this, {new QLabel(tr("Prompt:")), m_samPrompt, new QLabel(tr("Size:")), m_samSize}));

    // Names for tests and style sheets.
    const std::pair<QObject*, const char*> names[] = {
        {m_brushSize, "brushSize"},   {m_brushFixed, "brushFixed"}, {m_brushEquiv, "brushEquiv"}, {m_marker, "marker"},
        {m_markerSize, "markerSize"}, {m_arrowSize, "arrowSize"},   {m_tolerance, "freehandTolerance"},
        {m_penRedraw, "penRedraw"},   {m_penSnap, "penSnap"},       {m_wandTolerance, "wandTolerance"},
        {m_wandSample, "wandSample"}, {m_wandContiguous, "wandContiguous"}, {m_samPrompt, "samPrompt"},
        {m_samSize, "samSize"}};
    for (const auto& [o, n] : names) o->setObjectName(QLatin1String(n));

    using DSpin = void (QDoubleSpinBox::*)(double);
    using ISpin = void (QSpinBox::*)(int);
    connect(m_brushSize, static_cast<DSpin>(&QDoubleSpinBox::valueChanged), this, [this](double v) {
        apply([&](ToolOptions& o) { (o.brushFixedUm && m_tool->umPerPx() > 0 ? o.brushUm : o.brushPx) = v; });
    });
    connect(m_brushFixed, &QCheckBox::toggled, this, [this](bool on) {
        // Keep the brush the size it is now in the other unit.
        apply([&](ToolOptions& o) {
            const double umPx = m_tool->umPerPx(), sc = m_view->viewport().scale;
            if (on && umPx > 0) o.brushUm = o.brushPx / sc * umPx;
            else if (!on && umPx > 0 && o.brushFixedUm) o.brushPx = std::clamp(o.brushUm / umPx * sc, ToolOptions::kMinBrushPx, ToolOptions::kMaxBrushPx);
            o.brushFixedUm = on;
        });
    });
    connect(m_marker, &QComboBox::activated, this, [this] {
        apply([&](ToolOptions& o) { o.marker = Feature::Marker(m_marker->currentData().toInt()); });
    });
    connect(m_markerSize, static_cast<ISpin>(&QSpinBox::valueChanged), this, [this](int v) { apply([&](ToolOptions& o) { o.markerSize = v; }); });
    connect(m_arrowSize, static_cast<ISpin>(&QSpinBox::valueChanged), this, [this](int v) { apply([&](ToolOptions& o) { o.arrowSize = v; }); });
    connect(m_tolerance, static_cast<DSpin>(&QDoubleSpinBox::valueChanged), this,
            [this](double v) { apply([&](ToolOptions& o) { o.freehandTolerance = v; }); });
    connect(m_penRedraw, &QCheckBox::toggled, this, [this](bool on) { apply([&](ToolOptions& o) { o.penRedraw = on; }); });
    connect(m_penSnap, static_cast<ISpin>(&QSpinBox::valueChanged), this, [this](int v) { apply([&](ToolOptions& o) { o.penSnap = v; }); });
    connect(m_wandTolerance, static_cast<DSpin>(&QDoubleSpinBox::valueChanged), this,
            [this](double v) { apply([&](ToolOptions& o) { o.wandTolerance = v; }); });
    connect(m_wandSample, &QComboBox::activated, this, [this] { apply([&](ToolOptions& o) { o.wandSample = m_wandSample->currentData().toInt(); }); });
    connect(m_wandContiguous, &QCheckBox::toggled, this, [this](bool on) { apply([&](ToolOptions& o) { o.wandContiguous = on; }); });
    connect(m_samPrompt, &QComboBox::activated, this, [this] {
        apply([&](ToolOptions& o) { o.samPrompt = ToolOptions::SamPrompt(m_samPrompt->currentData().toInt()); });
    });
    connect(m_samSize, &QComboBox::activated, this, [this] { apply([&](ToolOptions& o) { o.samSizePx = m_samSize->currentData().toInt(); }); });
    for (int i = 0; i < 4; ++i) {
        ShapeWidgets& s = m_shapes[i];
        connect(s.fixed, &QCheckBox::toggled, this, [this, i](bool on) { apply([&](ToolOptions& o) { shapeSize(o, i).on = on; }); });
        connect(s.a, static_cast<DSpin>(&QDoubleSpinBox::valueChanged), this, [this, i](double v) {
            apply([&](ToolOptions& o) {
                ToolOptions::FixedSize& fs = shapeSize(o, i);
                const bool area = !kShapes[i].twoSides && fs.byArea;
                // Areas are shown in mm² when the unit is µm.
                fs.w = area ? sizeOf(i, o.shapeUnit == ToolOptions::Unit::Um ? v * 1e6 : v) : v;
            });
        });
        if (s.b) connect(s.b, static_cast<DSpin>(&QDoubleSpinBox::valueChanged), this, [this, i](double v) { apply([&](ToolOptions& o) { shapeSize(o, i).h = v; }); });
        if (s.by) connect(s.by, &QComboBox::activated, this, [this, i, by = s.by] { apply([&](ToolOptions& o) { shapeSize(o, i).byArea = by->currentData().toBool(); }); });
        connect(s.unit, &QComboBox::activated, this, [this, unit = s.unit] {
            const auto to = ToolOptions::Unit(unit->currentData().toInt());
            apply([&](ToolOptions& o) {
                // Keep the sizes, in the new unit, when the slide says how.
                const double umPx = m_tool->umPerPx();
                if (to != o.shapeUnit && umPx > 0) {
                    const double k = to == ToolOptions::Unit::Px ? 1 / umPx : umPx;
                    for (int j = 0; j < 4; ++j) {
                        shapeSize(o, j).w *= k;
                        shapeSize(o, j).h *= k;
                    }
                }
                o.shapeUnit = to;
            });
        });
    }

    connect(m_tool, &AnnotationTool::modeChanged, this, &ToolOptionsBar::showPage);
    connect(m_tool, &AnnotationTool::optionsChanged, this, [this] {
        save(m_tool->options());
        refresh();
    });
    connect(m_view, &SlideView::viewChanged, this, &ToolOptionsBar::refresh);

    m_tool->setOptions(load());
    showPage();
}

bool ToolOptionsBar::hasOptions(AnnotationTool::Mode m) { return pageFor(m) >= 0; }

int ToolOptionsBar::pageFor(AnnotationTool::Mode m) {
    using T = AnnotationTool;
    switch (m) {
    case T::Brush:
    case T::Eraser:
    case T::Nudge: return BrushPage;
    case T::Point: return PointPage;
    case T::Arrow: return ArrowPage;
    case T::Freehand: return FreehandPage;
    case T::Rectangle: return RectPage;
    case T::Square: return SquarePage;
    case T::Ellipse: return EllipsePage;
    case T::Circle: return CirclePage;
    case T::Wand: return WandPage;
    case T::SmartOutline: return SamPage;
    case T::Select:
    case T::BoxSelect:
    case T::LassoSelect:
    case T::Line:
    case T::Measure:
    case T::Polygon:
    case T::Extract: break;
    }
    return -1;
}

void ToolOptionsBar::showPage() {
    using T = AnnotationTool;
    const T::Mode m = m_tool->mode();
    const int current = pageFor(m);
    for (int i = 0; i < PageCount; ++i) m_pages[i]->setVisible(i == current);
    QString title;
    switch (m) {
    case T::Brush: title = tr("Brush"); break;
    case T::Eraser: title = tr("Eraser"); break;
    case T::Nudge: title = tr("Nudge Border"); break;
    case T::Point: title = tr("Point"); break;
    case T::Arrow: title = tr("Arrow"); break;
    case T::Freehand: title = m_tool->closedFreehand() ? tr("Closed Freehand") : tr("Freehand"); break;
    case T::Rectangle: title = tr("Rectangle"); break;
    case T::Square: title = tr("Square"); break;
    case T::Ellipse: title = tr("Ellipse"); break;
    case T::Circle: title = tr("Circle"); break;
    case T::Wand: title = tr("Magic Wand"); break;
    case T::SmartOutline: title = tr("Smart Outline"); break;
    default: break;
    }
    m_title->setText(title);
    // The pen redraws only with plain Freehand: the closed and subtract
    // versions always make an area.
    const bool pen = m_tool->mode() == T::Freehand && !m_tool->closedFreehand() && !m_tool->subtract();
    for (QWidget* w : std::initializer_list<QWidget*>{m_penRedraw, m_penWithin, m_penSnap}) w->setVisible(pen);
    refresh();
}

void ToolOptionsBar::apply(const std::function<void(ToolOptions&)>& edit) {
    if (m_refreshing) return;
    ToolOptions o = m_tool->options();
    edit(o);
    m_tool->setOptions(o);
    save(m_tool->options());
    refresh();
}

void ToolOptionsBar::refresh() {
    m_refreshing = true;
    const ToolOptions& o = m_tool->options();
    const double umPx = m_tool->umPerPx(), sc = m_view->viewport().scale;
    const bool known = umPx > 0;
    const QString noRes = tr("The slide's resolution is unknown");

    // Brush: the size in its own unit, and the other one alongside.
    const bool fixedUm = o.brushFixedUm && known;
    m_brushFixed->setChecked(o.brushFixedUm);
    m_brushFixed->setEnabled(known);
    m_brushFixed->setToolTip(known ? tr("Keep the brush's physical size as you zoom, instead of its size on screen") : noRes);
    if (fixedUm) {
        m_brushSize->setDecimals(1);
        m_brushSize->setRange(ToolOptions::kMinBrushUm, ToolOptions::kMaxBrushUm);
        m_brushSize->setSuffix(QStringLiteral(" µm"));
        m_brushSize->setValue(o.brushUm);
        m_brushEquiv->setText(tr("≈ %1 px").arg(int(std::lround(m_tool->brushPx()))));
    } else {
        m_brushSize->setDecimals(0);
        m_brushSize->setRange(ToolOptions::kMinBrushPx, ToolOptions::kMaxBrushPx);
        m_brushSize->setSuffix(QStringLiteral(" px"));
        m_brushSize->setValue(o.brushPx);
        m_brushEquiv->setText(known && sc > 0 ? tr("≈ %1").arg(lengthUm(o.brushPx / sc * umPx)) : QString());
    }

    m_marker->setCurrentIndex(m_marker->findData(int(o.marker)));
    m_markerSize->setValue(int(std::lround(o.markerSize)));
    m_arrowSize->setValue(int(std::lround(o.arrowSize)));
    m_tolerance->setValue(o.freehandTolerance);
    m_penRedraw->setChecked(o.penRedraw);
    m_penSnap->setValue(int(std::lround(o.penSnap)));
    m_penSnap->setEnabled(o.penRedraw);
    m_wandTolerance->setValue(o.wandTolerance);
    m_wandSample->setCurrentIndex(std::max(0, m_wandSample->findData(o.wandSample)));
    m_wandContiguous->setChecked(o.wandContiguous);
    m_samPrompt->setCurrentIndex(std::max(0, m_samPrompt->findData(int(o.samPrompt))));
    m_samSize->setCurrentIndex(std::max(0, m_samSize->findData(int(o.samSizePx))));
    m_samSize->setEnabled(o.samPrompt == ToolOptions::SamPrompt::Circle);

    for (int i = 0; i < 4; ++i) refreshShape(i);
    m_refreshing = false;
}

void ToolOptionsBar::refreshShape(int i) {
    ShapeWidgets& s = m_shapes[i];
    ToolOptions o = m_tool->options();
    const ToolOptions::FixedSize& fs = shapeSize(o, i);
    const double umPx = m_tool->umPerPx();
    const bool um = o.shapeUnit == ToolOptions::Unit::Um;
    const bool usable = !um || umPx > 0;  // µm needs the slide's resolution
    const bool area = !kShapes[i].twoSides && fs.byArea;

    s.fixed->setChecked(fs.on);
    s.fixed->setEnabled(usable);
    if (!usable) s.fixed->setToolTip(tr("The slide's resolution is unknown: use px"));
    s.unit->setCurrentIndex(s.unit->findData(int(o.shapeUnit)));
    if (s.by) {
        s.by->setCurrentIndex(fs.byArea ? 1 : 0);
        s.by->setEnabled(usable && fs.on);
    }
    // Lengths in µm or px; areas in mm² or px².
    auto setup = [&](QDoubleSpinBox* spin, bool isArea) {
        if (isArea && um) {
            spin->setDecimals(4);
            spin->setRange(0.0001, 10000);
            spin->setSuffix(QStringLiteral(" mm²"));
        } else if (isArea) {
            spin->setDecimals(0);
            spin->setRange(1, 1e12);
            spin->setSuffix(QStringLiteral(" px²"));
        } else {
            spin->setDecimals(um ? 1 : 0);
            spin->setRange(um ? 0.1 : 1, 1e6);
            spin->setSuffix(um ? QStringLiteral(" µm") : QStringLiteral(" px"));
        }
        spin->setEnabled(usable && fs.on);
    };
    setup(s.a, area);
    s.a->setValue(area ? areaOf(i, fs.w) / (um ? 1e6 : 1) : fs.w);
    if (s.b) {
        setup(s.b, false);
        s.b->setValue(fs.h);
    }

    // The other measure alongside: the area, or the side or diameter.
    // Physical units when the slide's resolution is known, even in px.
    const double um2PerUnit2 = um ? 1 : umPx * umPx;  // 0 when unknown
    auto length = [&](double v) { return um ? lengthUm(v) : umPx > 0 ? lengthUm(v * umPx) : tr("%1 px").arg(v, 0, 'f', 0); };
    QString info;
    if (usable && fs.on) {
        const bool circle = kShapes[i].mode == AnnotationTool::Circle;
        if (kShapes[i].twoSides) {
            const double a = kShapes[i].mode == AnnotationTool::Ellipse ? kPi * fs.w * fs.h / 4 : fs.w * fs.h;
            info = QStringLiteral("= ") + PropertiesPanel::formatArea(a, um2PerUnit2);
        } else if (area) {
            info = (circle ? tr("⌀ %1") : tr("side %1")).arg(length(fs.w));
        } else {
            info = QStringLiteral("= ") + PropertiesPanel::formatArea(areaOf(i, fs.w), um2PerUnit2);
        }
    }
    s.info->setText(info);
}

void ToolOptionsBar::save(const ToolOptions& o) {
    QSettings st;
    st.setValue(QStringLiteral("annotations/brushSize"), o.brushPx);  // where it was kept before the bar
    const QString g = QLatin1String(kGroup);
    st.setValue(g + "brushFixedUm", o.brushFixedUm);
    st.setValue(g + "brushUm", o.brushUm);
    st.setValue(g + "marker", Feature::markerName(o.marker));
    st.setValue(g + "markerSize", o.markerSize);
    st.setValue(g + "arrowSize", o.arrowSize);
    st.setValue(g + "freehandTolerance", o.freehandTolerance);
    st.setValue(g + "penRedraw", o.penRedraw);
    st.setValue(g + "penSnap", o.penSnap);
    st.setValue(g + "wandTolerance", o.wandTolerance);
    st.setValue(g + "wandSample", o.wandSample);
    st.setValue(g + "wandContiguous", o.wandContiguous);
    static const char* const kPrompts[] = {"point", "circle"};
    st.setValue(g + "samPrompt", QLatin1String(kPrompts[int(o.samPrompt)]));
    st.setValue(g + "samSize", o.samSizePx);
    st.setValue(g + "shapeUnit", o.shapeUnit == ToolOptions::Unit::Px ? QStringLiteral("px") : QStringLiteral("um"));
    ToolOptions c = o;
    for (int i = 0; i < 4; ++i) {
        const ToolOptions::FixedSize& fs = shapeSize(c, i);
        const QString k = g + QLatin1String(kShapes[i].key) + '/';
        st.setValue(k + "fixed", fs.on);
        st.setValue(k + "w", fs.w);
        if (kShapes[i].twoSides) st.setValue(k + "h", fs.h);
        else st.setValue(k + "byArea", fs.byArea);
    }
}

ToolOptions ToolOptionsBar::load() {
    QSettings st;
    ToolOptions o;
    const QString g = QLatin1String(kGroup);
    o.brushPx = st.value(QStringLiteral("annotations/brushSize"), o.brushPx).toDouble();
    o.brushFixedUm = st.value(g + "brushFixedUm", o.brushFixedUm).toBool();
    o.brushUm = st.value(g + "brushUm", o.brushUm).toDouble();
    o.marker = Feature::markerFromName(st.value(g + "marker").toString());
    o.markerSize = st.value(g + "markerSize", o.markerSize).toDouble();
    o.arrowSize = st.value(g + "arrowSize", o.arrowSize).toDouble();
    o.freehandTolerance = st.value(g + "freehandTolerance", o.freehandTolerance).toDouble();
    o.penRedraw = st.value(g + "penRedraw", o.penRedraw).toBool();
    o.penSnap = st.value(g + "penSnap", o.penSnap).toDouble();
    o.wandTolerance = st.value(g + "wandTolerance", o.wandTolerance).toDouble();
    o.wandSample = st.value(g + "wandSample", o.wandSample).toInt();
    o.wandContiguous = st.value(g + "wandContiguous", o.wandContiguous).toBool();
    const QString prompt = st.value(g + "samPrompt").toString();
    o.samPrompt = prompt == QLatin1String("circle") ? ToolOptions::SamPrompt::Circle : ToolOptions::SamPrompt::Point;
    o.samSizePx = st.value(g + "samSize", o.samSizePx).toDouble();
    o.shapeUnit = st.value(g + "shapeUnit").toString() == QLatin1String("px") ? ToolOptions::Unit::Px : ToolOptions::Unit::Um;
    for (int i = 0; i < 4; ++i) {
        ToolOptions::FixedSize& fs = shapeSize(o, i);
        const QString k = g + QLatin1String(kShapes[i].key) + '/';
        fs.on = st.value(k + "fixed", fs.on).toBool();
        fs.w = st.value(k + "w", fs.w).toDouble();
        fs.h = st.value(k + "h", fs.h).toDouble();
        fs.byArea = st.value(k + "byArea", fs.byArea).toBool();
    }
    return o;
}
