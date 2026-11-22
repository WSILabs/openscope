#include "AnnotationTools.h"

#include <QJsonArray>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QGuiApplication>
#include <QPainterPath>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <unordered_set>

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

void paintAnnotations(QPainter& p, const AnnotationModel& m, const QRectF& slideRect, double scale) {
    // Look a little beyond the rect so strokes and markers that cross into it
    // from outside are drawn too.
    QReadLocker lock(&m.lock());
    const double margin = 16 / scale;
    const std::vector<FeatureId> ids = m.visibleIn(slideRect.adjusted(-margin, -margin, margin, margin));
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
        const bool sel = m.isSelected(id);
        const double w = (layer ? layer->strokeWidth : 2) * (sel ? 1.5 : 1);
        QPen pen(sel ? kSelected : c, w);
        pen.setJoinStyle(Qt::RoundJoin);
        pen.setCapStyle(Qt::RoundCap);
        p.setPen(pen);
        QColor fill = c;
        fill.setAlphaF(float(layer ? layer->fillOpacity : 0.3));

        // Tiny on screen: a dot is all that would be visible anyway.
        const QRectF sb(map(f.bounds.topLeft()), map(f.bounds.bottomRight()));
        if (f.kind() != Feature::Kind::Point && sb.width() < 2 && sb.height() < 2) {
            p.setBrush(Qt::NoBrush);
            p.drawPoint(sb.center());
            continue;
        }
        for (const auto& part : f.parts) {
            switch (f.kind()) {
            case Feature::Kind::Point:
                p.setBrush(fill);
                p.drawEllipse(map(part[0][0]), 5, 5);
                break;
            case Feature::Kind::Line: {
                QPolygonF line;
                line.reserve(part[0].size());
                for (const QPointF& q : part[0]) line.append(map(q));
                p.setBrush(Qt::NoBrush);
                p.drawPolyline(line);
                if (f.isArrow() && line.size() >= 2) arrowHead(p, line[line.size() - 2], line.last(), 15);
                break;
            }
            case Feature::Kind::Area: {
                QPainterPath path;
                path.setFillRule(Qt::OddEvenFill);
                for (const QPolygonF& ring : part) {
                    QPolygonF r;
                    r.reserve(ring.size());
                    for (const QPointF& q : ring) r.append(map(q));
                    path.addPolygon(r);
                    path.closeSubpath();
                }
                p.setBrush(fill);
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
    : m_view(view), m_model(model), m_stroke(model), m_edit(view, model, this) {}

void AnnotationTool::setMode(Mode m) {
    cancel();
    m_edit.cancel();
    m_mode = m;
    m_edit.setHoverFeedback(m == Select);
    m_view->setCursor(m == Select ? Qt::ArrowCursor : Qt::CrossCursor);
    if (!isBrush()) m_cursorWin = {-1, -1};
    m_view->invalidateOverlay();
    // The selection stays: drawing tools will add to or cut from it.
}

QPointF AnnotationTool::toWin(QPointF s) const {
    const Viewport v = m_view->viewport();
    return {(s.x() - v.cx) * v.scale + m_view->width() / 2.0, (s.y() - v.cy) * v.scale + m_view->height() / 2.0};
}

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
        if (!m_stroke.begin(k, p, m_brushPx / 2 / scale(), proto)) flash(tr("Select a shape to nudge its border"));
        m_view->invalidateOverlay();
        return true;
    }
    case Point:
        commit(QStringLiteral("point"), QStringLiteral("Point"), {QPolygonF{p}}, tr("Point"));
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
        if (QLineF(m_pressWin, e->position()).length() < 4 && m_view->slide()) {
            const FeatureId hit = m_model->hitTest(m_view->toSlide(e->position()), 6 / scale());
            if (e->modifiers() & Qt::ControlModifier) m_model->toggleSelected(hit);  // Ctrl+click: add or remove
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
    case Line:
    case Arrow:
        if (dragPx >= 3) {
            const bool arrow = m_mode == Arrow;
            commit(arrow ? QStringLiteral("arrow") : QStringLiteral("line"), QStringLiteral("LineString"), {QPolygonF{a, b}},
                   arrow ? tr("Arrow") : tr("Line"), QJsonObject{{QStringLiteral("type"), arrow ? QStringLiteral("arrow") : QStringLiteral("line")}});
        }
        break;
    case Rectangle:
        if (dragPx >= 3) {
            const QRectF r = QRectF(a, b).normalized();
            finishArea(QStringLiteral("rectangle"), QPolygonF{r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft(), r.topLeft()},
                       tr("Rectangle"), {}, mods);
        }
        break;
    case Circle: {
        const double radius = QLineF(a, b).length();
        if (radius * scale() >= 1) {
            QPolygonF ring;
            for (int i = 0; i <= 32; ++i) {
                const double t = 2 * kPi * (i % 32) / 32;
                ring.append(a + QPointF(std::cos(t), std::sin(t)) * radius);
            }
            finishArea(QStringLiteral("circle"), ring, tr("Circle"), QJsonObject{{QStringLiteral("radius"), radius}}, mods);
        }
        break;
    }
    case Freehand: {
        m_pts.append(b);
        const QPolygonF s = simplified(m_pts, 2 / scale());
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
        if (s.size() >= 2 && m_model->selection().size() == 1) {
            if (const FeatureId t = areaedit::unionTarget(*m_model)) {
                Feature f = *m_model->feature(t);
                if (areaedit::redrawBorder(f, s, 10 / scale())) {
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
        const FeatureId hit = m_model->hitTest(m_view->toSlide(e->position()), 6 / scale());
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

bool AnnotationTool::mouseDoubleClick(QMouseEvent* e) {
    if (m_mode == Select) return m_edit.doubleClick(e);
    if (isAreaSelect()) return true;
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
    extra.remove(QStringLiteral("radius"));  // the result is a polygon
    extra[QStringLiteral("name")] = name;
    proto.properties = extra;
    m_model->applyCurrentClass(proto);
    const QString what = name.toLower();
    const QString text = op == Op::Subtract ? tr("Subtract %1").arg(what) : op == Op::Union ? tr("Add %1 to annotation").arg(what) : tr("Add clipped %1").arg(what);
    if (!areaedit::apply(*m_model, op, {{std::move(ring)}}, std::move(proto), text) && op == Op::Subtract)
        flash(tr("Nothing to subtract from here"));
}

void AnnotationTool::setBrushSize(double px) {
    px = std::clamp(px, 4.0, 800.0);
    if (px == m_brushPx) return;
    m_brushPx = px;
    m_view->invalidateOverlay();
    emit brushSizeChanged(px);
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
    if (!isBrush() || !(e->modifiers() & Qt::AltModifier)) return false;
    // Alt turns the wheel horizontal on some platforms.
    const int d = e->angleDelta().y() ? e->angleDelta().y() : e->angleDelta().x();
    if (d) setBrushSize(m_brushPx * std::pow(1.15, d / 120.0));
    m_cursorWin = e->position();
    QString size = tr("Brush %1 px").arg(int(std::lround(m_brushPx)));
    if (const Slide* sl = m_view->slide(); sl && sl->mppX() > 0) {
        const double um = m_brushPx / scale() * sl->mppX();
        size += um >= 1000 ? tr(" (%1 mm)").arg(um / 1000, 0, 'f', 2) : tr(" (%1 µm)").arg(um, 0, 'f', um < 10 ? 1 : 0);
    }
    flash(size);
    return true;
}

void AnnotationTool::leave() {
    if (!isBrush() || m_stroke.active()) return;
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
        // Only consumed when there's something to cancel, so a spare Esc can
        // leave full screen.
        if (m_drawing || m_banding) cancel();
        else if (m_model->selected()) m_model->setSelected(0);
        else return false;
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

QRect AnnotationTool::previewRect() const {
    if (isBrush()) {
        if (m_cursorWin.x() < 0) return {};
        const double r = m_brushPx / 2 + 4;
        QRectF b(m_cursorWin - QPointF(r, r), m_cursorWin + QPointF(r, r));
        if (!m_note.isEmpty()) b = b.united(QRectF(m_cursorWin + QPointF(r - 4, r - 4), QSizeF(260, 30)));
        return b.toAlignedRect();
    }
    const QRect edit = m_mode == Select || isAreaSelect() ? m_edit.previewRect() : QRect();
    if (m_lassoing) return edit.united(m_lasso.boundingRect().toAlignedRect().adjusted(-4, -4, 4, 4));
    if (m_banding) return edit.united(QRectF(m_pressWin, m_bandEnd).normalized().toAlignedRect().adjusted(-4, -4, 4, 4));
    if (!m_drawing) return edit;
    QPolygonF w;
    for (const QPointF& p : m_pts) w.append(toWin(p));
    w.append(toWin(m_hover));
    QRectF r = w.boundingRect();
    if (m_mode == Circle) {
        const double rad = QLineF(w.first(), w.last()).length();
        r = QRectF(w.first() - QPointF(rad, rad), w.first() + QPointF(rad, rad));
    }
    return r.toAlignedRect().adjusted(-24, -24, 24, 24);
}

void AnnotationTool::paintPreview(QPainter& p) {
    if (isBrush()) {
        if (m_cursorWin.x() < 0) return;
        const double r = m_brushPx / 2;
        const Qt::KeyboardModifiers mods = QGuiApplication::queryKeyboardModifiers();
        QColor c = Qt::white;
        if (m_mode == Nudge) c = QColor(0xFF, 0xD0, 0x00);
        else if (m_stroke.active() ? m_stroke.kind() == BrushStroke::Kind::Erase : erasing(mods)) c = QColor(0xFF, 0x50, 0x50);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 0, 0, 140), 3));
        p.drawEllipse(m_cursorWin, r, r);
        p.setPen(QPen(c, 1.5));
        p.drawEllipse(m_cursorWin, r, r);
        if (!m_note.isEmpty()) {
            const QRectF box(m_cursorWin + QPointF(r, r), QSizeF(QFontMetricsF(p.font()).horizontalAdvance(m_note) + 14, 22));
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, 160));
            p.drawRoundedRect(box, 4, 4);
            p.setPen(Qt::white);
            p.drawText(box, Qt::AlignCenter, m_note);
        }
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

    // Subtracting shows red, adding to a shape green, clipping cyan.
    QColor col(0xFF, 0xD0, 0x00);
    if (isAreaTool()) {
        switch (areaOp(m_startMods | QGuiApplication::queryKeyboardModifiers())) {
        case areaedit::Op::Subtract: col = QColor(0xFF, 0x50, 0x50); break;
        case areaedit::Op::Union: col = QColor(0x40, 0xE0, 0x60); break;
        case areaedit::Op::Clip: col = QColor(0x40, 0xD0, 0xFF); break;
        case areaedit::Op::New: break;
        }
    }
    QPen pen(col, 2);
    pen.setCosmetic(true);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    const QPointF a = toWin(m_pts[0]), h = toWin(m_hover);
    switch (m_mode) {
    case Line: p.drawLine(a, h); break;
    case Arrow:
        p.drawLine(a, h);
        if (QLineF(a, h).length() > 1) arrowHead(p, a, h, 15);
        break;
    case Rectangle: p.drawRect(QRectF(a, h).normalized()); break;
    case Circle: {
        const double r = QLineF(a, h).length();
        p.drawEllipse(a, r, r);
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
        break;
    }
    default: break;
    }
}
