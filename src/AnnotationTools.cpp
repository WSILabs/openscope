#include "AnnotationTools.h"

#include <QJsonArray>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QGuiApplication>
#include <QPainterPath>
#include <QDir>
#include <QElapsedTimer>
#include <QUndoStack>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <iterator>
#include <cmath>
#include <unordered_set>

#include "DisplayCache.h"
#include "PropertiesPanel.h"
#include "SlideLayerPainter.h"
#include "Slide.h"
#include "Wand.h"

namespace {

constexpr double kPi = 3.14159265358979323846;
const QColor kSelected(0x00, 0xFF, 0x00);  // wsi-viewer's selection color

void arrowHead(QPainter& p, QPointF a, QPointF b, double len) {
    const double ang = std::atan2(b.y() - a.y(), b.x() - a.x());
    p.drawLine(b, b - QPointF(len * std::cos(ang - kPi / 6), len * std::sin(ang - kPi / 6)));
    p.drawLine(b, b - QPointF(len * std::cos(ang + kPi / 6), len * std::sin(ang + kPi / 6)));
}

// Douglas-Peucker, as wsi-viewer's simplifyPath.
void simplify(const QPolygonF& in, int a, int b, double tol, QPolygonF* out) {
    double maxD = 0;
    int idx = a;
    const QPointF d = in[b] - in[a];
    const double len = std::hypot(d.x(), d.y());
    for (int i = a + 1; i < b; ++i) {
        const QPointF v = in[i] - in[a];
        const double dist = len > 0 ? std::abs(d.x() * v.y() - d.y() * v.x()) / len : std::hypot(v.x(), v.y());
        if (dist > maxD) maxD = dist, idx = i;
    }
    if (maxD > tol) {
        simplify(in, a, idx, tol, out);
        simplify(in, idx, b, tol, out);
    } else {
        out->append(in[b]);
    }
}

QPolygonF simplified(const QPolygonF& in, double tol) {
    if (in.size() < 3) return in;
    QPolygonF out{in[0]};
    simplify(in, 0, int(in.size()) - 1, tol, &out);
    return out;
}

}  // namespace

void drawMarker(QPainter& p, QPointF c, Feature::Marker m, double size) {
    const double r = size / 2;
    switch (m) {
    case Feature::Marker::Circle: p.drawEllipse(c, r, r); break;
    case Feature::Marker::Square: p.drawRect(QRectF(c - QPointF(r, r), c + QPointF(r, r))); break;
    case Feature::Marker::Diamond: p.drawPolygon(QPolygonF{c + QPointF(0, -r), c + QPointF(r, 0), c + QPointF(0, r), c + QPointF(-r, 0)}); break;
    case Feature::Marker::Cross:
        p.drawLine(c - QPointF(r, 0), c + QPointF(r, 0));
        p.drawLine(c - QPointF(0, r), c + QPointF(0, r));
        break;
    }
}

void drawMeasure(QPainter& p, const QPolygonF& line, const QString& label, int rotation) {
    if (line.size() < 2) return;
    auto tick = [&p](QPointF at, QPointF dir) {
        const double len = std::hypot(dir.x(), dir.y());
        if (len <= 0) return;
        const QPointF n(-dir.y() / len * 6, dir.x() / len * 6);
        p.drawLine(at - n, at + n);
    };
    tick(line.first(), line[1] - line[0]);
    tick(line.last(), line.last() - line[line.size() - 2]);
    if (label.isEmpty()) return;
    int best = 0;
    double bestLen = 0;
    for (int k = 0; k + 1 < line.size(); ++k) {
        const double len = QLineF(line[k], line[k + 1]).length();
        if (len > bestLen) {
            bestLen = len;
            best = k;
        }
    }
    QFont font = p.font();
    font.setPixelSize(11);
    const double tw = QFontMetricsF(font).horizontalAdvance(label);
    if (bestLen < tw + 24) return;  // no room: zoom in to read it
    const QPointF a = line[best], b = line[best + 1];
    // Along the segment, and never upside down as seen on screen (the view
    // may be turned `rotation` degrees clockwise).
    double deg = std::atan2(b.y() - a.y(), b.x() - a.x()) * 180 / kPi + rotation;
    while (deg > 180) deg -= 360;
    if (deg > 90) deg -= 180;
    else if (deg < -90) deg += 180;
    p.save();
    p.translate((a + b) / 2);
    p.rotate(deg - rotation);
    p.setFont(font);
    const QRectF box(-tw / 2 - 4, -8, tw + 8, 16);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 170));
    p.drawRoundedRect(box, 3, 3);
    p.setPen(Qt::white);
    p.drawText(box, Qt::AlignCenter, label);
    p.restore();
}

// A measurement's label: its length.
static QString measureLabel(const Feature& f, double umPerPx) {
    double len = 0;
    for (const auto& part : f.parts)
        for (int k = 1; k < part[0].size(); ++k) len += QLineF(part[0][k - 1], part[0][k]).length();
    return PropertiesPanel::formatLength(len, umPerPx);
}

void paintAnnotations(QPainter& p, const AnnotationModel& m, const QRectF& slideRect, double scale, int rotation, bool showSelection) {
    // Look a little beyond the rect so strokes and markers that cross into it
    // from outside are drawn too.
    QReadLocker lock(&m.lock());
    const double margin = 16 / scale;
    QElapsedTimer queryClock;
    queryClock.start();
    const std::vector<FeatureId> ids = m.visibleIn(slideRect.adjusted(-margin, -margin, margin, margin));
    slideLayerStats().queryNs += queryClock.nsecsElapsed();
    slideLayerStats().features += qint64(ids.size());
    if (ids.empty()) return;
    const QPointF o = slideRect.topLeft();
    auto map = [&](QPointF q) { return (q - o) * scale; };
    p.setRenderHint(QPainter::Antialiasing);
    LayerId cur = 0;
    const Layer* layer = nullptr;
    for (FeatureId id : ids) {
        const Feature& f = *m.feature(id);
        if (f.layer != cur) {
            cur = f.layer;
            layer = m.layer(cur);
            p.setOpacity(layer ? layer->opacity : 1.0);
        }
        const QColor c = m.colorOf(f);
        const bool sel = showSelection && m.isSelected(id);
        const double w = (layer ? layer->strokeWidth : 2) * (sel ? 1.5 : 1);
        QPen pen(sel ? kSelected : c, w);
        pen.setJoinStyle(Qt::RoundJoin);
        pen.setCapStyle(Qt::RoundCap);
        p.setPen(pen);
        QColor fill = c;
        fill.setAlphaF(float(f.fillOpacity(layer ? layer->fillOpacity : 0.3)));
        const QBrush brush = fill.alpha() ? QBrush(fill) : QBrush(Qt::NoBrush);  // 0: an outline only

        // Tiny on screen: a dot is all that would be visible anyway.
        const QRectF sb(map(f.bounds.topLeft()), map(f.bounds.bottomRight()));
        if (f.kind() != Feature::Kind::Point && sb.width() < 2 && sb.height() < 2) {
            p.setBrush(Qt::NoBrush);
            p.drawPoint(sb.center());
            continue;
        }
        // Big areas: only this tile's part of a copy simplified for the zoom.
        if (DisplayCache::wants(f)) {
            const QRectF need = slideRect.adjusted(-margin, -margin, margin, margin);
            QPen cut = pen;
            cut.setCapStyle(Qt::FlatCap);  // pieces meet at block edges: round caps would overlap
            const auto blocks = m.displayCache().blocks(id, f, scale, need);
            // Fills first, then borders, so no block's fill tints a
            // neighbor's border where the stroke crosses the block edge.
            if (fill.alpha()) {
                QPainterPath path;
                path.setFillRule(Qt::OddEvenFill);
                for (const auto& b : blocks)
                    for (const QPolygonF& ring : b->fill) {
                        QPolygonF r;
                        r.reserve(ring.size());
                        for (const QPointF& q : ring) r.append(map(q));
                        path.addPolygon(r);
                        path.closeSubpath();
                    }
                p.setPen(Qt::NoPen);
                p.setBrush(fill);
                p.drawPath(path);
            }
            p.setPen(cut);
            p.setBrush(Qt::NoBrush);
            for (const auto& b : blocks)
                for (const QPolygonF& line : b->lines) {
                    QPolygonF l;
                    l.reserve(line.size());
                    for (const QPointF& q : line) l.append(map(q));
                    // A whole ring inside the block: closed, so its first
                    // corner gets a join like the others.
                    if (l.size() > 3 && l.first() == l.last()) {
                        l.removeLast();
                        p.drawPolygon(l);
                    } else {
                        p.drawPolyline(l);
                    }
                }
            continue;
        }
        for (const auto& part : f.parts) {
            switch (f.kind()) {
            case Feature::Kind::Point:
                p.setBrush(brush);
                drawMarker(p, map(part[0][0]), f.markerShape(), f.markerSize());
                break;
            case Feature::Kind::Line: {
                QPolygonF line;
                line.reserve(part[0].size());
                for (const QPointF& q : part[0]) line.append(map(q));
                p.setBrush(Qt::NoBrush);
                p.drawPolyline(line);
                if (f.isArrow() && line.size() >= 2) arrowHead(p, line[line.size() - 2], line.last(), f.arrowSize());
                if (f.isMeasure()) drawMeasure(p, line, measureLabel(f, m.umPerPx()), rotation);
                break;
            }
            case Feature::Kind::Area: {
                p.setBrush(brush);
                if (part.size() == 1) {
                    // One ring (the usual case): a polygon, without building a
                    // path (the same pixels, less work).
                    QPolygonF r;
                    r.reserve(part[0].size());
                    for (const QPointF& q : part[0]) r.append(map(q));
                    p.drawPolygon(r, Qt::OddEvenFill);
                    break;
                }
                QPainterPath path;
                path.setFillRule(Qt::OddEvenFill);
                for (const QPolygonF& ring : part) {
                    QPolygonF r;
                    r.reserve(ring.size());
                    for (const QPointF& q : ring) r.append(map(q));
                    path.addPolygon(r);
                    path.closeSubpath();
                }
                p.drawPath(path);
                break;
            }
            }
        }
    }
    p.setOpacity(1);
}

// ---- tools ----------------------------------------------------------------

AnnotationTool::AnnotationTool(SlideView* view, AnnotationModel* model)
    : m_view(view), m_model(model), m_stroke(model), m_edit(view, model, this) {
    // Smart outline: encode the view once it has stopped moving.
    m_samSettle = new QTimer(this);
    m_samSettle->setSingleShot(true);
    m_samSettle->setInterval(300);
    connect(m_samSettle, &QTimer::timeout, this, &AnnotationTool::samUpdateField);
    connect(view, &SlideView::viewChanged, this, [this] {
        if (m_mode == SmartOutline) samViewChanged();
    });
    connect(view, &SlideView::slideAboutToChange, this, &AnnotationTool::samReset);
}

AnnotationTool::~AnnotationTool() {
    delete m_sam;  // joins its worker before the view (and slide) go
    m_sam = nullptr;
}

void AnnotationTool::setMode(Mode m) {
    cancel();
    m_edit.cancel();
    m_mode = m;
    samClearPreview();
    m_samCycle = {};
    if (m == SmartOutline) samViewChanged();
    m_edit.setHoverFeedback(m == Select);
    m_view->setCursor(m == Select ? Qt::ArrowCursor : Qt::CrossCursor);
    if (!isBrush()) m_cursorWin = {-1, -1};
    m_view->invalidateOverlay();
    // The selection stays: drawing tools will add to or cut from it.
    emit modeChanged(m);
}

void AnnotationTool::setOptions(const ToolOptions& o) {
    m_opt = o;
    m_opt.brushPx = std::clamp(o.brushPx, ToolOptions::kMinBrushPx, ToolOptions::kMaxBrushPx);
    m_opt.brushUm = std::clamp(o.brushUm, ToolOptions::kMinBrushUm, ToolOptions::kMaxBrushUm);
    m_opt.markerSize = std::clamp(o.markerSize, Feature::kMinMarkerSize, Feature::kMaxMarkerSize);
    m_opt.arrowSize = std::clamp(o.arrowSize, Feature::kMinArrowSize, Feature::kMaxArrowSize);
    m_opt.freehandTolerance = std::max(0.0, o.freehandTolerance);
    m_opt.penSnap = std::max(1.0, o.penSnap);
    m_opt.wandTolerance = std::clamp(o.wandTolerance, 1.0, 100.0);
    m_opt.wandSample = std::clamp(o.wandSample | 1, 1, 15);  // odd: centered on the click
    // The nearest preset size.
    double best = ToolOptions::kSamSizes[0];
    for (int sz : ToolOptions::kSamSizes)
        if (std::abs(sz - o.samSizePx) < std::abs(best - o.samSizePx)) best = sz;
    m_opt.samSizePx = best;
    for (ToolOptions::FixedSize* fs : {&m_opt.rect, &m_opt.square, &m_opt.ellipse, &m_opt.circle}) {
        fs->w = std::max(0.01, fs->w);
        fs->h = std::max(0.01, fs->h);
    }
    if (!fixedSizeMode() && !isBrush() && m_mode != Wand && m_mode != SmartOutline) m_cursorWin = {-1, -1};
    // Smart outline: a new prompt shape gets a new preview.
    if (m_mode == SmartOutline) {
        samClearPreview();
        m_samHoverWin = {-100, -100};
    }
    m_view->invalidateOverlay();
}

double AnnotationTool::umPerPx() const {
    const Slide* s = m_view->slide();
    return s && s->mppX() > 0 && s->mppY() > 0 ? std::sqrt(s->mppX() * s->mppY()) : 0;
}

double AnnotationTool::brushPx() const {
    const double um = umPerPx();
    if (m_opt.brushFixedUm && um > 0) return std::max(1.0, m_opt.brushUm / um * scale());
    return m_opt.brushPx;
}

ToolOptions::FixedSize* AnnotationTool::fixedSizeOf(ToolOptions& o, Mode m) {
    switch (m) {
    case Rectangle: return &o.rect;
    case Square: return &o.square;
    case Ellipse: return &o.ellipse;
    case Circle: return &o.circle;
    default: return nullptr;
    }
}

QPolygonF AnnotationTool::fixedShape(QPointF c, double* radius) const {
    const ToolOptions::FixedSize* fs = fixedSizeOf(m_opt, m_mode);
    if (!fs || !fs->on) return {};
    double perUnit = 1;  // level-0 px
    if (m_opt.shapeUnit == ToolOptions::Unit::Um) {
        const double um = umPerPx();
        if (um <= 0) return {};
        perUnit = 1 / um;
    }
    const bool twoSides = m_mode == Rectangle || m_mode == Ellipse;
    const double w = fs->w * perUnit, h = (twoSides ? fs->h : fs->w) * perUnit;
    if (m_mode == Rectangle || m_mode == Square) return geom::rectRing(QRectF(c - QPointF(w / 2, h / 2), QSizeF(w, h)));
    if (radius) *radius = w / 2;
    return geom::ellipseRing(c, w / 2, h / 2);
}

QPolygonF AnnotationTool::dragShape(QPointF a, QPointF b) const {
    switch (m_mode) {
    case Rectangle: return geom::rectRing(QRectF(a, b).normalized());
    case Square: {
        const QPointF d = b - a;
        const double side = std::max(std::abs(d.x()), std::abs(d.y()));
        return geom::rectRing(QRectF(a, a + QPointF(d.x() < 0 ? -side : side, d.y() < 0 ? -side : side)).normalized());
    }
    case Ellipse: {
        const QRectF r = QRectF(a, b).normalized();
        return geom::ellipseRing(r.center(), r.width() / 2, r.height() / 2);
    }
    case Circle: {
        const double radius = QLineF(a, b).length();
        return geom::ellipseRing(a, radius, radius);
    }
    default: return {};
    }
}

void AnnotationTool::finishShape(QPolygonF ring, double radius, Qt::KeyboardModifiers mods) {
    QJsonObject extra;
    switch (m_mode) {
    case Rectangle: finishArea(QStringLiteral("rectangle"), std::move(ring), tr("Rectangle"), extra, mods); break;
    case Square:
        extra[QStringLiteral("shape")] = QStringLiteral("square");
        finishArea(QStringLiteral("square"), std::move(ring), tr("Square"), extra, mods);
        break;
    case Ellipse:
        extra[QStringLiteral("shape")] = QStringLiteral("ellipse");
        finishArea(QStringLiteral("ellipse"), std::move(ring), tr("Ellipse"), extra, mods);
        break;
    case Circle:
        extra[QStringLiteral("radius")] = radius;
        finishArea(QStringLiteral("circle"), std::move(ring), tr("Circle"), extra, mods);
        break;
    default: break;
    }
}

QPointF AnnotationTool::toWin(QPointF s) const { return m_view->toWindow(s); }

void AnnotationTool::cancel() {
    m_stroke.cancel();
    m_drawing = false;
    m_banding = false;
    m_lassoing = false;
    m_lasso.clear();
    m_pts.clear();
    m_view->invalidateOverlay();
}

void AnnotationTool::commit(const QString& tool, const QString& geomType, std::vector<QPolygonF> rings, const QString& name, QJsonObject extra) {
    Feature f;
    f.geomType = geomType;
    f.parts = {std::move(rings)};
    f.id = newFeatureId(tool);
    extra[QStringLiteral("name")] = name;
    f.properties = extra;
    m_model->applyCurrentClass(f);
    // A new shape becomes the selection, as in QuPath.
    m_model->setSelected(m_model->add(std::move(f), tr("Add %1").arg(name.toLower())));
}

bool AnnotationTool::mousePress(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || !m_view->slide()) return false;
    const QPointF p = m_view->toSlide(e->position());
    m_pressWin = e->position();
    m_doubleClicked = false;
    m_edit.noteCursor(e->position());
    switch (m_mode) {

    case Select:
        // Handles, moving and the transform box first.
        if (m_edit.press(e)) return true;
        // Shift+drag: rubber-band selection (Ctrl+Shift adds to it).
        // Otherwise the view pans; a click without drag selects on release.
        if (e->modifiers() & Qt::ShiftModifier) {
            m_banding = true;
            m_bandEnd = e->position();
            m_view->invalidateOverlay();
            return true;
        }
        return false;
    case BoxSelect:
    case LassoSelect:
        // A selected vertex: drag them all. Otherwise a box or lasso.
        if (m_edit.pressSelectedVertex(e)) return true;
        if (m_mode == BoxSelect) {
            m_banding = true;
            m_bandEnd = e->position();
        } else {
            m_lassoing = true;
            m_lasso = {e->position()};
        }
        m_view->invalidateOverlay();
        return true;
    case Brush:
    case Eraser:
    case Nudge: {
        using Kind = BrushStroke::Kind;
        const Kind k = m_mode == Nudge ? Kind::Nudge : erasing(e->modifiers()) ? Kind::Erase : Kind::Paint;
        Feature proto;
        proto.geomType = QStringLiteral("Polygon");
        proto.id = newFeatureId(QStringLiteral("brush"));
        proto.properties[QStringLiteral("name")] = tr("Brush");
        m_model->applyCurrentClass(proto);
        m_cursorWin = e->position();
        if (!m_stroke.begin(k, p, brushPx() / 2 / scale(), proto)) flash(tr("Select a shape to nudge its border"));
        m_view->invalidateOverlay();
        return true;
    }
    case Wand:
        m_cursorWin = e->position();
        runWand(p, e->modifiers());
        return true;
    case SmartOutline:
        m_cursorWin = e->position();
        samClick(e->position(), e->modifiers());
        return true;
    case Point:
        commit(QStringLiteral("point"), QStringLiteral("Point"), {QPolygonF{p}}, tr("Point"),
               QJsonObject{{QStringLiteral("markerShape"), Feature::markerName(m_opt.marker)}, {QStringLiteral("markerSize"), m_opt.markerSize}});
        return true;
    case Polygon:
        if (!m_drawing) {
            m_drawing = true;
            m_startMods = e->modifiers();
            m_pts = {p};
        } else if (m_pts.size() >= 3 && QLineF(toWin(m_pts[0]), e->position()).length() < 8) {
            finishPolygon();  // clicked the first vertex
        } else {
            m_pts.append(p);
        }
        m_hover = p;
        m_view->invalidateOverlay();
        return true;
    case Rectangle:
    case Square:
    case Ellipse:
    case Circle: {
        // A fixed size: the click places it, centered.
        double radius = 0;
        if (QPolygonF ring = fixedShape(p, &radius); !ring.isEmpty()) {
            finishShape(std::move(ring), radius, e->modifiers());
            return true;
        }
    }
        [[fallthrough]];
    default:  // drag tools
        m_drawing = true;
        m_startMods = e->modifiers();
        m_pts = {p};
        m_hover = p;
        m_view->invalidateOverlay();
        return true;
    }
}

bool AnnotationTool::mouseMove(QMouseEvent* e) {
    m_edit.noteCursor(e->position());  // where Paste goes
    if (m_banding) {
        m_bandEnd = e->position();
        m_view->invalidateOverlay();
        return true;
    }
    if (m_lassoing) {
        if (QLineF(m_lasso.last(), e->position()).length() >= 2) m_lasso.append(e->position());
        m_view->invalidateOverlay();
        return true;
    }
    if (m_mode == Select || (isAreaSelect() && m_edit.dragging())) return m_edit.move(e);
    if (isBrush()) {
        m_cursorWin = e->position();
        if (m_stroke.active()) m_stroke.extend(m_view->toSlide(e->position()));
        m_view->invalidateOverlay();
        return m_stroke.active();
    }
    if (fixedSizeMode()) {
        m_cursorWin = e->position();
        m_view->invalidateOverlay();
        return false;
    }
    if (m_mode == Wand || m_mode == SmartOutline) {
        m_cursorWin = e->position();  // notes follow the pointer
        // Smart outline: preview the outline under the pointer (the engine
        // keeps only the latest request), but not right after a click,
        // which shows what it applied.
        if (m_mode == SmartOutline && m_samReady && !m_samClickId &&
            QLineF(e->position(), m_samHoverWin).length() >= 2 &&
            !(m_samCycle.field && QLineF(e->position(), m_samCycle.win).length() <= 4)) {
            m_samHoverWin = e->position();
            samHover(e->position());
        }
        m_view->invalidateOverlay();
        return false;
    }
    if (!m_drawing) return false;
    if (isAreaTool()) m_view->invalidateOverlay();  // the preview's color follows the modifiers
    const QPointF p = m_view->toSlide(e->position());
    m_hover = p;
    if (m_mode == Freehand && QLineF(toWin(m_pts.last()), e->position()).length() >= 2) m_pts.append(p);
    m_view->invalidateOverlay();
    return true;
}

bool AnnotationTool::mouseRelease(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return false;
    if (isAreaSelect()) {
        if (m_edit.release(e)) return true;
        if (m_banding || m_lassoing) {
            finishAreaSelect(e);
            return true;
        }
        return false;
    }
    if (m_mode == Select) {
        if (m_banding) {
            m_bandEnd = e->position();
            const QRectF band = QRectF(m_view->toSlide(m_pressWin), m_view->toSlide(m_bandEnd)).normalized();
            std::vector<FeatureId> ids = m_model->visibleWithin(band);
            if (e->modifiers() & Qt::ControlModifier) {
                std::vector<FeatureId> s = m_model->selection();
                s.insert(s.end(), ids.begin(), ids.end());
                ids = std::move(s);
            }
            m_model->setSelection(std::move(ids));
            cancel();
            return true;
        }
        if (m_edit.release(e)) return true;
        if (m_doubleClicked) return false;  // the editor's (an inserted vertex)
        if (QLineF(m_pressWin, e->position()).length() < 4 && m_view->slide()) {
            const bool ctrl = e->modifiers() & Qt::ControlModifier;
            const FeatureId hit = clickPick(e->position(), !ctrl);
            if (ctrl) m_model->toggleSelected(hit);  // Ctrl+click: add or remove
            else m_model->setSelected(hit);
        }
        return false;
    }
    if (isBrush()) {
        if (!m_stroke.active()) return false;
        m_stroke.extend(m_view->toSlide(e->position()));
        m_stroke.finish(0.5 / scale());  // half a screen px
        return true;
    }
    if (!m_drawing || m_mode == Polygon) return m_drawing;
    const QPointF a = m_pts[0], b = m_view->toSlide(e->position());
    const Qt::KeyboardModifiers mods = m_startMods | e->modifiers();
    const double dragPx = QLineF(toWin(a), e->position()).length();
    m_drawing = false;
    switch (m_mode) {
    case Measure:
        if (dragPx >= 3)
            commit(QStringLiteral("measurement"), QStringLiteral("LineString"), {QPolygonF{a, b}}, tr("Measurement"),
                   QJsonObject{{QStringLiteral("type"), QStringLiteral("measure")}});
        break;
    case Line:
    case Arrow:
        if (dragPx >= 3) {
            const bool arrow = m_mode == Arrow;
            QJsonObject extra{{QStringLiteral("type"), arrow ? QStringLiteral("arrow") : QStringLiteral("line")}};
            if (arrow) extra[QStringLiteral("arrowSize")] = m_opt.arrowSize;
            commit(arrow ? QStringLiteral("arrow") : QStringLiteral("line"), QStringLiteral("LineString"), {QPolygonF{a, b}},
                   arrow ? tr("Arrow") : tr("Line"), extra);
        }
        break;
    case Rectangle:
    case Square:
    case Ellipse:
        if (dragPx >= 3) finishShape(dragShape(a, b), 0, mods);
        break;
    case Extract:
        if (dragPx >= 3) emit extractRegionDrawn(QRectF(a, b).normalized());
        break;
    case Circle: {
        const double radius = QLineF(a, b).length();
        if (radius * scale() >= 1) finishShape(dragShape(a, b), radius, mods);
        break;
    }
    case Freehand: {
        m_pts.append(b);
        const QPolygonF s = simplified(m_pts, m_opt.freehandTolerance / scale());
        if (m_closed && areaOp(mods) == areaedit::Op::New) {  // always an area
            if (s.size() >= 3) {
                QPolygonF ring = s;
                ring.append(ring.first());
                commit(QStringLiteral("freehand"), QStringLiteral("Polygon"), {ring}, tr("Freehand Polygon"));
            }
            break;
        }
        if (areaOp(mods) != areaedit::Op::New) {
            if (s.size() >= 3) {
                QPolygonF ring = s;
                ring.append(ring.first());
                finishArea(QStringLiteral("freehand"), ring, tr("Freehand Polygon"), {}, mods);
            }
            break;
        }
        // The pen: from the selected shape's border back to it redraws
        // that stretch of border.
        if (m_opt.penRedraw && s.size() >= 2 && m_model->selection().size() == 1) {
            if (const FeatureId t = areaedit::unionTarget(*m_model)) {
                Feature f = *m_model->feature(t);
                if (areaedit::redrawBorder(f, s, m_opt.penSnap / scale())) {
                    m_model->modify(t, std::move(f), tr("Redraw border"));
                    break;
                }
            }
        }
        if (s.size() >= 2) {
            if (s.size() >= 3 && QLineF(s.first(), s.last()).length() < 20 / scale()) {
                QPolygonF ring = s;
                ring.append(ring.first());
                commit(QStringLiteral("freehand"), QStringLiteral("Polygon"), {ring}, tr("Freehand Polygon"));
            } else {
                commit(QStringLiteral("freehand"), QStringLiteral("LineString"), {s}, tr("Freehand Line"));
            }
        }
        break;
    }
    default:
        break;
    }
    cancel();
    return true;
}

void AnnotationTool::finishAreaSelect(QMouseEvent* e) {
    const Qt::KeyboardModifiers mods = e->modifiers();
    using Combine = SelectEditor::Combine;
    const Combine how = (mods & Qt::AltModifier)                              ? Combine::Remove
                      : (mods & (Qt::ShiftModifier | Qt::ControlModifier)) ? Combine::Add
                                                                             : Combine::Replace;
    QPolygonF area;  // level-0 px
    if (m_banding) {
        m_bandEnd = e->position();
        if (QLineF(m_pressWin, m_bandEnd).length() >= 4) area = QPolygonF(QRectF(m_view->toSlide(m_pressWin), m_view->toSlide(m_bandEnd)).normalized());
    } else {
        m_lasso.append(e->position());
        if (m_lasso.boundingRect().width() >= 4 || m_lasso.boundingRect().height() >= 4)
            for (const QPointF& q : m_lasso) area.append(m_view->toSlide(q));
        if (area.size() < 3) area.clear();
    }
    cancel();
    if (!m_view->slide()) return;

    if (area.isEmpty()) {
        // A click: the shape under it, as in the Select tool.
        const FeatureId hit = clickPick(e->position(), how == Combine::Replace);
        if (how == Combine::Replace) {
            m_edit.clearVertexSelection();
            m_model->setSelected(hit);
        } else if (hit && (how == Combine::Add) != m_model->isSelected(hit)) {
            m_model->toggleSelected(hit);
        }
        return;
    }
    if (m_vertexMode) {
        m_edit.selectVertices(area, how);
        return;
    }
    // Whole shapes: those entirely inside.
    std::vector<FeatureId> ids;
    const QRectF b = area.boundingRect();
    for (FeatureId id : m_model->visibleWithin(b)) {
        const Feature& f = *m_model->feature(id);
        bool inside = true;
        for (const auto& part : f.parts) {
            for (const QPolygonF& ring : part)
                for (const QPointF& q : ring)
                    if (!area.containsPoint(q, Qt::OddEvenFill)) {
                        inside = false;
                        break;
                    }
            if (!inside) break;
        }
        if (inside) ids.push_back(id);
    }
    std::vector<FeatureId> sel;
    if (how == Combine::Replace) {
        sel = std::move(ids);
    } else if (how == Combine::Add) {
        sel = m_model->selection();
        sel.insert(sel.end(), ids.begin(), ids.end());
    } else {
        const std::unordered_set<FeatureId> drop(ids.begin(), ids.end());
        for (FeatureId id : m_model->selection())
            if (!drop.count(id)) sel.push_back(id);
    }
    m_model->setSelection(std::move(sel));
}

FeatureId AnnotationTool::clickPick(QPointF win, bool cycle) {
    const std::vector<FeatureId> stack = m_model->hitStack(m_view->toSlide(win), 6 / scale(), 1 / scale());
    const bool again = QLineF(win, m_lastClickWin).length() < 4;
    m_lastClickWin = win;
    if (stack.empty()) return 0;
    // Clicking again where the selected shape was picked: the next one down.
    const std::vector<FeatureId>& sel = m_model->selection();
    if (cycle && again && sel.size() == 1) {
        const auto it = std::find(stack.begin(), stack.end(), sel[0]);
        if (it != stack.end()) return stack[size_t(it - stack.begin() + 1) % stack.size()];
    }
    return stack.front();
}

bool AnnotationTool::mouseDoubleClick(QMouseEvent* e) {
    if (m_mode == Select) {
        // Unused, it's a second click (which may step down to the next shape).
        m_doubleClicked = m_edit.doubleClick(e);
        return m_doubleClicked;
    }
    if (isAreaSelect()) return true;
    if (m_mode == SmartOutline) {
        // A quick second click on the same spot (stepping to the next outline).
        if (e->button() == Qt::LeftButton) samClick(e->position(), e->modifiers());
        return true;
    }
    if (m_mode != Polygon || !m_drawing || e->button() != Qt::LeftButton) return true;
    finishPolygon();
    return true;
}

void AnnotationTool::finishPolygon() {
    QPolygonF ring = m_pts;
    // A double-click adds the same vertex twice.
    while (ring.size() >= 2 && QLineF(toWin(ring[ring.size() - 1]), toWin(ring[ring.size() - 2])).length() < 3) ring.removeLast();
    if (ring.size() >= 3) {
        ring.append(ring.first());
        finishArea(QStringLiteral("polygon"), ring, tr("Polygon"), {}, m_startMods | QGuiApplication::keyboardModifiers());
    }
    cancel();
}

areaedit::Op AnnotationTool::areaOp(Qt::KeyboardModifiers mods) const {
    using Op = areaedit::Op;
    if ((mods & Qt::ControlModifier) && (mods & Qt::ShiftModifier)) return Op::Clip;
    if (mods & Qt::ShiftModifier) return Op::Union;
    return bool(mods & Qt::AltModifier) != m_subtract ? Op::Subtract : Op::New;
}

// Subtracting shows red, adding to a shape green, clipping cyan.
QColor AnnotationTool::previewColor(Qt::KeyboardModifiers mods) const {
    switch (areaOp(mods)) {
    case areaedit::Op::Subtract: return QColor(0xFF, 0x50, 0x50);
    case areaedit::Op::Union: return QColor(0x40, 0xE0, 0x60);
    case areaedit::Op::Clip: return QColor(0x40, 0xD0, 0xFF);
    case areaedit::Op::New: break;
    }
    return QColor(0xFF, 0xD0, 0x00);
}

void AnnotationTool::finishArea(const QString& tool, QPolygonF ring, const QString& name, QJsonObject extra, Qt::KeyboardModifiers mods) {
    using Op = areaedit::Op;
    const Op op = areaOp(mods);
    if (op == Op::New) {
        commit(tool, QStringLiteral("Polygon"), {std::move(ring)}, name, std::move(extra));
        return;
    }
    Feature proto;
    proto.geomType = QStringLiteral("Polygon");
    proto.id = newFeatureId(tool);
    geom::dropShapeHints(extra);  // the result is a polygon
    extra[QStringLiteral("name")] = name;
    proto.properties = extra;
    m_model->applyCurrentClass(proto);
    const QString what = name.toLower();
    const QString text = op == Op::Subtract ? tr("Subtract %1").arg(what) : op == Op::Union ? tr("Add %1 to annotation").arg(what) : tr("Add clipped %1").arg(what);
    if (!areaedit::apply(*m_model, op, {{std::move(ring)}}, std::move(proto), text) && op == Op::Subtract)
        flash(tr("Nothing to subtract from here"));
}

void AnnotationTool::runWand(QPointF p, Qt::KeyboardModifiers mods) {
    const Slide* s = m_view->slide();
    if (!s) return;
    if (!QRectF(QPointF(0, 0), s->size()).contains(p)) {
        flash(tr("Click on the slide"));
        return;
    }
    // The region on screen, at the level shown, so the detail follows the zoom.
    const int level = std::clamp(m_view->targetLevel(), 0, int(s->levels().size()) - 1);
    const LevelInfo& li = s->levels()[level];
    const double ds = li.downsample;  // level-0 px per level px
    const QRectF vis = QRectF(m_view->toSlide(QPointF(0, 0)), m_view->toSlide(QPointF(m_view->width(), m_view->height()))).normalized();
    QRect region = QRectF(vis.topLeft() / ds, vis.bottomRight() / ds).toAlignedRect() & QRect(0, 0, li.width, li.height);
    // Big windows: at most kMaxSide level px across, around the click.
    constexpr int kMaxSide = 4096;
    const QPoint seedLevel(int(std::floor(p.x() / ds)), int(std::floor(p.y() / ds)));
    if (region.width() > kMaxSide) {
        const int left = std::clamp(seedLevel.x() - kMaxSide / 2, region.left(), region.right() + 1 - kMaxSide);
        region = QRect(left, region.top(), kMaxSide, region.height());
    }
    if (region.height() > kMaxSide) {
        const int top = std::clamp(seedLevel.y() - kMaxSide / 2, region.top(), region.bottom() + 1 - kMaxSide);
        region = QRect(region.left(), top, region.width(), kMaxSide);
    }
    if (!region.contains(seedLevel)) return;

    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    QString err;
    const QImage img = s->readRegion(level, region, &err);
    geom::MultiPolygon shape;
    if (!img.isNull()) {
        wand::Params wp;
        wp.tolerance = m_opt.wandTolerance;
        wp.sample = m_opt.wandSample;
        wp.contiguous = m_opt.wandContiguous;
        const std::vector<uint8_t> mask = wand::select(img, seedLevel - region.topLeft(), wp);
        // Specks and pinholes under 3x3 level px are noise; the outline is
        // smoothed to about a level pixel (it runs along pixel edges, in
        // steps). areaedit::apply normalizes it.
        shape = wand::outline(mask, img.width(), img.height(), 9, 0.75);
        for (geom::Polygon& poly : shape)  // to level-0 px
            for (QPolygonF& ring : poly)
                for (QPointF& q : ring) q = (q + QPointF(region.topLeft())) * ds;
    }
    QGuiApplication::restoreOverrideCursor();
    if (img.isNull()) {
        flash(tr("Couldn't read the slide: %1").arg(err));
        return;
    }
    if (shape.empty()) {
        flash(tr("Nothing picked: raise the tolerance"));
        return;
    }
    using Op = areaedit::Op;
    const Op op = areaOp(mods);
    Feature proto;
    proto.geomType = QStringLiteral("Polygon");
    proto.id = newFeatureId(QStringLiteral("wand"));
    proto.properties[QStringLiteral("name")] = tr("Wand");
    m_model->applyCurrentClass(proto);
    const QString text = op == Op::Subtract ? tr("Subtract wand selection")
                         : op == Op::Union  ? tr("Add wand selection to annotation")
                         : op == Op::Clip   ? tr("Add clipped wand selection")
                                            : tr("Add wand selection");
    if (!areaedit::apply(*m_model, op, shape, std::move(proto), text) && op == Op::Subtract)
        flash(tr("Nothing to subtract from here"));
}

// ---- smart outline ---------------------------------------------------------

void AnnotationTool::samViewChanged() {
    m_samSettle->start();
    samClearPreview();
    m_samHoverWin = {-100, -100};
    m_view->invalidateOverlay();
}

void AnnotationTool::samUpdateField() {
    m_samSettle->stop();
    const Slide* s = m_view->slide();
    if (m_mode != SmartOutline || !s) return;
    if (!sam::available()) {
        m_samError = tr("Smart outline needs its model files in %1").arg(QDir::toNativeSeparators(sam::modelDir()));
        m_view->invalidateOverlay();
        return;
    }
    // What's on screen (of the slide), from the coarsest level that still
    // has at least SAM's 1024 px across it: finer would only be scaled down.
    const QRectF vis = QRectF(m_view->toSlide(QPointF(0, 0)), m_view->toSlide(QPointF(m_view->width(), m_view->height()))).normalized()
                           & QRectF(QPointF(0, 0), s->size());
    if (vis.isEmpty()) return;
    int level = 0;
    for (int l = 0; l < int(s->levels().size()); ++l) {
        const double ds = s->levels()[l].downsample;
        if (std::max(vis.width(), vis.height()) / ds >= sam::kSide) level = l;
    }
    const LevelInfo& li = s->levels()[level];
    const QRect rect = QRectF(vis.topLeft() / li.downsample, vis.bottomRight() / li.downsample).toAlignedRect() & QRect(0, 0, li.width, li.height);
    if (rect.isEmpty()) return;
    const SamField desc{s, level, rect};
    if (desc == m_samDesc && m_samField) return;
    m_samDesc = desc;
    m_samField = ++m_samKeys;
    m_samReady = false;
    m_samError.clear();
    m_samCycle = {};
    if (!m_sam) {
        m_sam = new sam::Engine;
        connect(m_sam, &sam::Engine::fieldReady, this, [this](quint64 key, double) {
            if (key != m_samField) return;
            m_samReady = true;
            m_samHoverWin = {-100, -100};  // preview where the pointer is now
            if (m_cursorWin.x() >= 0 && !m_samClickId) samHover(m_cursorWin);
            m_view->invalidateOverlay();
        });
        connect(m_sam, &sam::Engine::fieldFailed, this, [this](quint64 key, const QString& err) {
            if (key != m_samField) return;
            m_samError = err;
            if (m_samClickId) {
                m_samClickId = 0;
                flash(tr("Smart outline failed: %1").arg(err));
            }
            m_view->invalidateOverlay();
        });
        connect(m_sam, &sam::Engine::decoded, this, &AnnotationTool::samResult);
    }
    m_sam->setField(m_samField, s, level, rect);
    m_view->invalidateOverlay();
}

void AnnotationTool::samReset() {
    if (m_sam) m_sam->clearField();
    m_samSettle->stop();
    m_samDesc = {};
    m_samField = 0;
    m_samReady = false;
    m_samError.clear();
    m_samClickId = 0;
    m_samCycle = {};
    samClearPreview();
}

void AnnotationTool::samClearPreview() {
    if (m_samPreview.empty()) return;
    m_samPreview.clear();
    m_view->invalidateOverlay();
}

QString AnnotationTool::samStatus() const {
    if (m_mode != SmartOutline) return {};
    if (!m_samError.isEmpty()) return m_samError;
    if (m_samClickId) return tr("Outlining…");
    if (m_samField && !m_samReady) return tr("Analyzing the view…");
    return {};
}

void AnnotationTool::samClick(QPointF win, Qt::KeyboardModifiers mods) {
    if (!m_view->slide()) return;
    if (!sam::available()) {
        flash(tr("Smart outline needs its model files in %1").arg(QDir::toNativeSeparators(sam::modelDir())));
        return;
    }
    // Again on the same spot, with nothing done since: the next outline.
    QUndoStack* undo = m_model->undoStack();
    if (m_samCycle.field && m_samCycle.field == m_samField && QLineF(m_samCycle.win, win).length() <= 4 && m_samCycle.outlines.size() > 1) {
        if (m_samCycle.undoIndex < 0 || (undo->index() == m_samCycle.undoIndex && undo->canUndo())) {
            if (m_samCycle.undoIndex >= 0) undo->undo();
            samApply((m_samCycle.index + 1) % int(m_samCycle.outlines.size()));
            return;
        }
    }
    m_samCycle = {};
    // Before the view settled: encode it now (the click waits for it).
    if (m_samSettle->isActive() || !m_samField) samUpdateField();
    const std::vector<QPointF> points = samPromptAt(win);
    if (!m_samField || points.empty()) {
        flash(tr("Click on the slide"));
        return;
    }
    m_samClickId = ++m_samRequests;
    m_samClickWin = win;
    m_samClickMods = mods;
    samClearPreview();
    m_sam->decode(m_samField, m_samClickId, points, true, true);
    m_view->invalidateOverlay();
}

std::vector<QPointF> AnnotationTool::samCirclePoints(QPointF win) const {
    std::vector<QPointF> pts{win};
    const double r = m_opt.samSizePx / 2;
    for (int i = 0; i < 6; ++i) {
        const double t = kPi / 2 + i * kPi / 3;  // the first straight up
        pts.push_back(win + QPointF(r * std::cos(t), -r * std::sin(t)));
    }
    return pts;
}

std::vector<QPointF> AnnotationTool::samPromptAt(QPointF win) const {
    const QRectF field = samFieldRect();
    std::vector<QPointF> points;
    if (!field.contains(m_view->toSlide(win))) return points;
    if (m_opt.samPrompt == ToolOptions::SamPrompt::Circle) {
        // Points off the field (the slide's edge, the window's) are left out.
        for (const QPointF& q : samCirclePoints(win))
            if (field.contains(m_view->toSlide(q))) points.push_back(m_view->toSlide(q));
    } else {
        points.push_back(m_view->toSlide(win));
    }
    return points;
}

void AnnotationTool::samHover(QPointF win) {
    if (!m_sam || !m_samReady) return;
    const std::vector<QPointF> points = samPromptAt(win);
    if (!points.empty()) m_sam->decode(m_samField, ++m_samRequests, points, false, false);
}

QRectF AnnotationTool::samFieldRect() const {
    const Slide* s = m_view->slide();
    if (!s || m_samDesc.level < 0) return {};
    const double ds = s->levels()[m_samDesc.level].downsample;
    return QRectF(QPointF(m_samDesc.rect.topLeft()) * ds, QSizeF(m_samDesc.rect.size()) * ds);
}

void AnnotationTool::samResult(const sam::Engine::Result& r) {
    if (r.field != m_samField || m_mode != SmartOutline) return;
    if (r.id == m_samClickId) {
        m_samClickId = 0;
        if (!r.ok || r.outlines.empty()) {
            flash(tr("No outline here"));
            return;
        }
        m_samCycle = {};
        m_samCycle.field = r.field;
        m_samCycle.win = m_samClickWin;
        m_samCycle.outlines = r.outlines;
        m_samCycle.op = areaOp(m_samClickMods);
        samApply(0);
        return;
    }
    // A hover preview: only a newer one than shown, and not over a click.
    if (r.id < m_samHoverShown || m_samClickId || m_cursorWin.x() < 0) return;
    m_samHoverShown = r.id;
    if (m_samCycle.field && QLineF(m_cursorWin, m_samCycle.win).length() <= 4) return;
    m_samPreview = r.ok && !r.outlines.empty() ? r.outlines[0] : geom::MultiPolygon{};
    m_samPreviewBounds = {};
    for (const geom::Polygon& poly : m_samPreview)
        if (!poly.empty()) m_samPreviewBounds = m_samPreviewBounds.united(poly[0].boundingRect());
    m_view->invalidateOverlay();
}

void AnnotationTool::samApply(int index) {
    using Op = areaedit::Op;
    SamCycle& c = m_samCycle;
    c.index = index;
    Feature proto;
    proto.geomType = QStringLiteral("Polygon");
    proto.id = newFeatureId(QStringLiteral("sam"));
    proto.properties[QStringLiteral("name")] = tr("Smart outline");
    m_model->applyCurrentClass(proto);
    const QString text = c.op == Op::Subtract ? tr("Subtract smart outline")
                         : c.op == Op::Union  ? tr("Add smart outline to annotation")
                         : c.op == Op::Clip   ? tr("Add clipped smart outline")
                                              : tr("Add smart outline");
    const bool changed = areaedit::apply(*m_model, c.op, c.outlines[size_t(index)], std::move(proto), text);
    c.undoIndex = changed ? m_model->undoStack()->index() : -1;
    samClearPreview();
    const int n = int(c.outlines.size());
    if (!changed && c.op == Op::Subtract) flash(tr("Nothing to subtract from here"));
    else if (n > 1) flash(tr("Outline %1 of %2: click again for the next").arg(index + 1).arg(n));
}

void AnnotationTool::drawNote(QPainter& p, QPointF at, const QString& text) const {
    const QRectF box(at, QSizeF(QFontMetricsF(p.font()).horizontalAdvance(text) + 14, 22));
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 160));
    p.drawRoundedRect(box, 4, 4);
    p.setPen(Qt::white);
    p.drawText(box, Qt::AlignCenter, text);
}

void AnnotationTool::flash(const QString& text) {
    m_note = text;
    m_noteClock.restart();
    m_view->invalidateOverlay();
    QTimer::singleShot(1600, this, [this] {
        if (m_noteClock.isValid() && m_noteClock.elapsed() >= 1500) {
            m_note.clear();
            m_view->invalidateOverlay();
        }
    });
}

bool AnnotationTool::wheel(QWheelEvent* e) {
    // Smart outline's circle or square: Alt+wheel steps through the sizes.
    if (m_mode == SmartOutline && m_opt.samPrompt == ToolOptions::SamPrompt::Circle && (e->modifiers() & Qt::AltModifier)) {
        const int d = e->angleDelta().y() ? e->angleDelta().y() : e->angleDelta().x();
        if (d) {
            const int* sizes = ToolOptions::kSamSizes;
            const int n = int(std::size(ToolOptions::kSamSizes));
            int i = int(std::find(sizes, sizes + n, int(m_opt.samSizePx)) - sizes);
            i = std::clamp(i + (d > 0 ? 1 : -1), 0, n - 1);
            ToolOptions o = m_opt;
            o.samSizePx = sizes[i];
            setOptions(o);
            emit optionsChanged();
        }
        m_cursorWin = e->position();
        flash(tr("Size %1 px").arg(int(m_opt.samSizePx)));
        m_samHoverWin = {-100, -100};
        samHover(m_cursorWin);
        return true;
    }
    if (!isBrush() || !(e->modifiers() & Qt::AltModifier)) return false;
    // Alt turns the wheel horizontal on some platforms.
    const int d = e->angleDelta().y() ? e->angleDelta().y() : e->angleDelta().x();
    const double umPx = umPerPx();
    const bool fixedUm = m_opt.brushFixedUm && umPx > 0;
    if (d) {
        ToolOptions o = m_opt;
        const double f = std::pow(1.15, d / 120.0);
        if (fixedUm) o.brushUm *= f;
        else o.brushPx *= f;
        setOptions(o);
        emit optionsChanged();
    }
    m_cursorWin = e->position();
    auto um = [](double v) {
        return v >= 1000 ? tr("%1 mm").arg(v / 1000, 0, 'f', 2) : tr("%1 µm").arg(v, 0, 'f', v < 10 ? 1 : 0);
    };
    const QString px = tr("%1 px").arg(int(std::lround(brushPx())));
    QString size;
    if (fixedUm) size = tr("Brush %1 (%2)").arg(um(m_opt.brushUm), px);
    else if (umPx > 0) size = tr("Brush %1 (%2)").arg(px, um(brushPx() / scale() * umPx));
    else size = tr("Brush %1").arg(px);
    flash(size);
    return true;
}

void AnnotationTool::leave() {
    if (m_mode == SmartOutline) samClearPreview();
    if (!(isBrush() || fixedSizeMode() || m_mode == Wand || m_mode == SmartOutline) || m_stroke.active()) return;
    m_cursorWin = {-1, -1};
    m_view->invalidateOverlay();
}

bool AnnotationTool::keyPress(QKeyEvent* e) {
    if (e->key() == Qt::Key_Shift || e->key() == Qt::Key_Alt || e->key() == Qt::Key_Control) {
        m_view->invalidateOverlay();  // previews show what the modifiers do
        return false;
    }
    if (e->key() == Qt::Key_Escape && m_stroke.active()) {
        m_stroke.cancel();
        return true;
    }
    if (e->key() == Qt::Key_Escape && (m_banding || m_lassoing)) {
        cancel();
        return true;
    }
    if ((m_mode == Select || isAreaSelect()) && m_edit.key(e)) return true;
    switch (e->key()) {
    case Qt::Key_Escape:
        // Cancels the shape being drawn, then clears the selection, then
        // drops back to Select / Pan. Only consumed when it does one of
        // those, so a spare Esc can leave full screen.
        if (m_drawing || m_banding) {
            cancel();
        } else if (m_model->selected()) {
            m_model->setSelected(0);
        } else if (m_mode != Select) {
            m_vertexMode = m_subtract = m_closed = false;
            setMode(Select);
        } else {
            return false;
        }
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (m_mode == Polygon && m_drawing) {
            finishPolygon();
            return true;
        }
        return false;
    case Qt::Key_Backspace:
        if (m_mode == Polygon && m_drawing) {
            m_pts.removeLast();
            if (m_pts.isEmpty()) cancel();
            m_view->invalidateOverlay();
            return true;
        }
        [[fallthrough]];
    case Qt::Key_Delete: {
        if (!m_model->selected()) return false;
        // Locked ones stay (and stay selected).
        const std::vector<FeatureId> ids = m_model->editableSelection();
        if (!ids.empty()) m_model->remove(ids, ids.size() == 1 ? tr("Delete annotation") : tr("Delete %1 annotations").arg(ids.size()));
        return true;
    }
    default:
        return false;
    }
}

void AnnotationTool::setExtractRegion(const QRectF& requested, const QRectF& written) {
    m_extractAsked = requested;
    m_extractWritten = written;
    m_view->invalidateOverlay();
}

QPolygonF AnnotationTool::extractOutline(const QRectF& r) const {
    QPolygonF w;
    for (const QPointF& q : {r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft(), r.topLeft()}) w.append(toWin(q));
    return w;
}

QRect AnnotationTool::previewRect() const {
    QRect r = toolPreviewRect();
    for (const QRectF& e : {m_extractAsked, m_extractWritten})
        if (!e.isEmpty()) r = r.united(extractOutline(e).boundingRect().toAlignedRect().adjusted(-3, -3, 3, 3));
    return r;
}

void AnnotationTool::paintPreview(QPainter& p) {
    if (!m_extractAsked.isEmpty()) {
        // As ImageScope marks its extract region: a dashed outline, here
        // over a dark one so it shows on any stain; the snapped rectangle
        // (what a lossless crop writes) solid.
        p.setBrush(Qt::NoBrush);
        if (!m_extractWritten.isEmpty() && m_extractWritten != m_extractAsked) {
            p.setPen(QPen(QColor(0, 0, 0, 150), 3));
            p.drawPolyline(extractOutline(m_extractWritten));
            p.setPen(QPen(QColor(0x30, 0xC0, 0xFF), 1.5));
            p.drawPolyline(extractOutline(m_extractWritten));
        }
        const QPolygonF w = extractOutline(m_extractAsked);
        p.setPen(QPen(QColor(0, 0, 0, 150), 3));
        p.drawPolyline(w);
        p.setPen(QPen(Qt::white, 1.5, Qt::DashLine));
        p.drawPolyline(w);
    }
    paintToolPreview(p);
}

QRect AnnotationTool::toolPreviewRect() const {
    if (isBrush()) {
        if (m_cursorWin.x() < 0) return {};
        const double r = brushPx() / 2 + 4;
        QRectF b(m_cursorWin - QPointF(r, r), m_cursorWin + QPointF(r, r));
        if (!m_note.isEmpty()) b = b.united(QRectF(m_cursorWin + QPointF(r - 4, r - 4), QSizeF(260, 30)));
        return b.toAlignedRect();
    }
    if (m_mode == Wand || m_mode == SmartOutline) {
        QRectF b;
        if (!m_samPreview.empty()) {
            QPolygonF corners;
            for (const QPointF& q : {m_samPreviewBounds.topLeft(), m_samPreviewBounds.topRight(), m_samPreviewBounds.bottomLeft(), m_samPreviewBounds.bottomRight()})
                corners.append(toWin(q));
            b = corners.boundingRect().adjusted(-4, -4, 4, 4);
        }
        if (m_mode == SmartOutline && m_opt.samPrompt == ToolOptions::SamPrompt::Circle && m_cursorWin.x() >= 0) {
            const double h = m_opt.samSizePx / 2 + 6;
            b = b.united(QRectF(m_cursorWin - QPointF(h, h), m_cursorWin + QPointF(h, h)));
        }
        if (m_cursorWin.x() >= 0) b = b.united(QRectF(m_cursorWin + QPointF(10, 10), QSizeF(520, 32)));
        return b.toAlignedRect();
    }
    if (fixedSizeMode()) {
        if (m_cursorWin.x() < 0) return {};
        QPolygonF w;
        for (const QPointF& q : fixedShape(m_view->toSlide(m_cursorWin))) w.append(toWin(q));
        return w.boundingRect().toAlignedRect().adjusted(-4, -4, 4, 4);
    }
    const QRect edit = m_mode == Select || isAreaSelect() ? m_edit.previewRect() : QRect();
    if (m_lassoing) return edit.united(m_lasso.boundingRect().toAlignedRect().adjusted(-4, -4, 4, 4));
    if (m_banding) return edit.united(QRectF(m_pressWin, m_bandEnd).normalized().toAlignedRect().adjusted(-4, -4, 4, 4));
    if (!m_drawing) return edit;
    QPolygonF w;
    for (const QPointF& p : m_pts) w.append(toWin(p));
    w.append(toWin(m_hover));
    QRectF r = w.boundingRect();
    if (isShapeTool()) {
        QPolygonF s;
        for (const QPointF& q : dragShape(m_pts[0], m_hover)) s.append(toWin(q));
        r = s.boundingRect();
    }
    return r.toAlignedRect().adjusted(-24, -24, 24, 24);
}

void AnnotationTool::paintToolPreview(QPainter& p) {
    if (isBrush()) {
        if (m_cursorWin.x() < 0) return;
        const double r = brushPx() / 2;
        const Qt::KeyboardModifiers mods = QGuiApplication::queryKeyboardModifiers();
        QColor c = Qt::white;
        if (m_mode == Nudge) c = QColor(0xFF, 0xD0, 0x00);
        else if (m_stroke.active() ? m_stroke.kind() == BrushStroke::Kind::Erase : erasing(mods)) c = QColor(0xFF, 0x50, 0x50);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 0, 0, 140), 3));
        p.drawEllipse(m_cursorWin, r, r);
        p.setPen(QPen(c, 1.5));
        p.drawEllipse(m_cursorWin, r, r);
        if (!m_note.isEmpty()) drawNote(p, m_cursorWin + QPointF(r, r), m_note);
        return;
    }
    if (m_mode == Wand || m_mode == SmartOutline) {
        if (m_mode == SmartOutline && m_opt.samPrompt == ToolOptions::SamPrompt::Circle && m_cursorWin.x() >= 0) {
            // The circle and its points.
            const double h = m_opt.samSizePx / 2;
            const QRectF sq(m_cursorWin - QPointF(h, h), m_cursorWin + QPointF(h, h));
            const QColor c = previewColor(QGuiApplication::queryKeyboardModifiers());
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(0, 0, 0, 140), 3));
            p.drawEllipse(sq);
            p.setPen(QPen(c, 1.5, Qt::DashLine));
            p.drawEllipse(sq);
            p.setPen(QPen(QColor(0, 0, 0, 160), 1));
            p.setBrush(c);
            for (const QPointF& q : samCirclePoints(m_cursorWin)) p.drawEllipse(q, 2.5, 2.5);
        }
        if (!m_samPreview.empty()) {
            QPainterPath path;
            for (const geom::Polygon& poly : m_samPreview)
                for (const QPolygonF& ring : poly) {
                    QPolygonF w;
                    w.reserve(ring.size());
                    for (const QPointF& q : ring) w.append(toWin(q));
                    path.addPolygon(w);
                    path.closeSubpath();
                }
            const QColor c = previewColor(QGuiApplication::queryKeyboardModifiers());
            QColor fill = c;
            fill.setAlpha(40);
            p.fillPath(path, fill);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(0, 0, 0, 140), 3.5));
            p.drawPath(path);
            p.setPen(QPen(c, 1.5));
            p.drawPath(path);
        }
        if (m_cursorWin.x() < 0) return;
        const QString note = !m_note.isEmpty() ? m_note : samStatus();
        if (!note.isEmpty()) drawNote(p, m_cursorWin + QPointF(14, 14), note);
        return;
    }
    if (fixedSizeMode()) {
        // Where a click would place the shape, colored by what it would do.
        if (m_cursorWin.x() < 0) return;
        QPen pen(previewColor(QGuiApplication::queryKeyboardModifiers()), 1.5, Qt::DashLine);
        pen.setCosmetic(true);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        QPolygonF w;
        for (const QPointF& q : fixedShape(m_view->toSlide(m_cursorWin))) w.append(toWin(q));
        p.drawPolygon(w);
        return;
    }
    if (m_mode == Select || isAreaSelect()) m_edit.paint(p);
    if (m_lassoing) {
        QPen pen(QColor(0xFF, 0xFF, 0xFF), 1, Qt::DashLine);
        pen.setCosmetic(true);
        p.setPen(pen);
        p.setBrush(QColor(0xFF, 0xFF, 0xFF, 40));
        p.drawPolygon(m_lasso);
        return;
    }
    if (m_banding) {

        QPen pen(QColor(0xFF, 0xFF, 0xFF), 1, Qt::DashLine);
        pen.setCosmetic(true);
        p.setPen(pen);
        p.setBrush(QColor(0xFF, 0xFF, 0xFF, 40));
        p.drawRect(QRectF(m_pressWin, m_bandEnd).normalized());
        return;
    }
    if (!m_drawing) return;

    const QColor col = isAreaTool() ? previewColor(m_startMods | QGuiApplication::queryKeyboardModifiers()) : QColor(0xFF, 0xD0, 0x00);
    QPen pen(col, 2);
    pen.setCosmetic(true);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    const QPointF a = toWin(m_pts[0]), h = toWin(m_hover);
    switch (m_mode) {
    case Line: p.drawLine(a, h); break;
    case Measure:
        p.drawLine(a, h);
        if (QLineF(a, h).length() > 1) drawMeasure(p, QPolygonF{a, h}, PropertiesPanel::formatLength(QLineF(m_pts[0], m_hover).length(), umPerPx()));
        break;
    case Arrow:
        p.drawLine(a, h);
        if (QLineF(a, h).length() > 1) arrowHead(p, a, h, m_opt.arrowSize);
        break;
    case Rectangle:
    case Square:
    case Ellipse:
    case Circle: {
        QPolygonF w;
        for (const QPointF& q : dragShape(m_pts[0], m_hover)) w.append(toWin(q));
        p.drawPolygon(w);
        break;
    }
    case Extract: {
        const QPolygonF w = extractOutline(QRectF(m_pts[0], m_hover).normalized());
        p.setPen(QPen(QColor(0, 0, 0, 150), 3));
        p.drawPolyline(w);
        p.setPen(QPen(Qt::white, 1.5, Qt::DashLine));
        p.drawPolyline(w);
        break;
    }
    case Polygon:
    case Freehand: {
        QPolygonF w;
        for (const QPointF& q : m_pts) w.append(toWin(q));
        if (m_mode == Polygon) {
            w.append(h);
            for (const QPointF& q : m_pts) p.drawEllipse(toWin(q), 3, 3);
        }
        p.drawPolyline(w);
        // A stroke that will close: the closing edge, dashed.
        if (m_mode == Freehand && w.size() >= 2 && (m_closed || areaOp(m_startMods | QGuiApplication::keyboardModifiers()) != areaedit::Op::New)) {
            QPen dashed = p.pen();
            dashed.setStyle(Qt::DashLine);
            p.save();
            p.setPen(dashed);
            p.drawLine(w.last(), w.first());
            p.restore();
        }
        break;
    }
    default: break;
    }
}
