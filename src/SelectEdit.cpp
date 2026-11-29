#include "SelectEdit.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLineF>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <tuple>

#include "SlideView.h"

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kHandleHit = 6;     // window px
constexpr double kEdgeHit = 5;
constexpr double kMinSpacing = 8;    // vertex handles need this much room on average
constexpr double kRotateOffset = 28; // rotate handle above the box
constexpr int kNudgeKey = 7;         // consecutive nudges are one undo step
constexpr int kVertexNudgeKey = 8;
constexpr int kMaxLiveCommit = 50;   // more shapes than this: commit on release only
const QColor kOutline(0xFF, 0xD0, 0x00);
const QColor kVertexSelected(0x00, 0xB4, 0xFF);
const QString kMime = QStringLiteral("application/geo+json");

int nextKey() {
    static int key = 1000;
    return ++key;
}

QPointF ringCenter(const QPolygonF& r) {
    QPointF c;
    const int n = geom::distinctCount(r);
    for (int i = 0; i < n; ++i) c += r[i];
    return n ? c / n : c;
}

// A circle's quarter points (e s w n) are every quarter of its ring.
int circleQuarter(const QPolygonF& ring) { return (int(ring.size()) - 1) / 4; }

// Rect handle positions: 0-3 corners tl tr br bl, 4-7 edge midpoints t r b l.
QPointF rectHandle(const QRectF& r, int i) {
    const QPointF c = r.center();
    switch (i) {
    case 0: return r.topLeft();
    case 1: return r.topRight();
    case 2: return r.bottomRight();
    case 3: return r.bottomLeft();
    case 4: return {c.x(), r.top()};
    case 5: return {r.right(), c.y()};
    case 6: return {c.x(), r.bottom()};
    default: return {r.left(), c.y()};
    }
}
int oppositeHandle(int i) { return i < 4 ? (i + 2) % 4 : 4 + (i - 4 + 2) % 4; }

QRectF boundsOf(const Feature& f) {
    QRectF r;
    bool first = true;
    for (const auto& part : f.parts)
        for (const QPolygonF& ring : part) {
            const QRectF b = ring.boundingRect();
            r = first ? b : r.united(b);
            first = false;
        }
    return r;
}

double segDist(QPointF p, QPointF a, QPointF b, QPointF* at) {
    const QPointF d = b - a;
    const double len2 = d.x() * d.x() + d.y() * d.y();
    const double t = len2 > 0 ? std::clamp(((p.x() - a.x()) * d.x() + (p.y() - a.y()) * d.y()) / len2, 0.0, 1.0) : 0;
    *at = a + t * d;
    return QLineF(p, *at).length();
}

// A pasted or duplicated feature gets a new id of the same style.
QString freshId(const QString& old) {
    static const QRegularExpression re(QStringLiteral("^([A-Za-z]+)_\\d+$"));
    const QRegularExpressionMatch m = re.match(old);
    if (m.hasMatch()) return newFeatureId(m.captured(1));
    return old.isEmpty() ? QString() : QUuid::createUuid().toString(QUuid::WithoutBraces);
}

bool validRef(const Feature& f, geom::VertexRef v) {
    return v.part >= 0 && v.part < int(f.parts.size()) && v.ring >= 0 && v.ring < int(f.parts[size_t(v.part)].size()) && v.index >= 0 &&
           v.index < int(f.parts[size_t(v.part)][size_t(v.ring)].size());
}
QPointF vertexAt(const Feature& f, geom::VertexRef v) { return f.parts[size_t(v.part)][size_t(v.ring)][v.index]; }
bool refLess(const geom::VertexRef& a, const geom::VertexRef& b) {
    return std::tie(a.part, a.ring, a.index) < std::tie(b.part, b.ring, b.index);
}
int totalVertices(const Feature& f) {
    int n = 0;
    for (const auto& part : f.parts)
        for (const QPolygonF& ring : part) n += geom::distinctCount(ring);
    return n;
}

void drawHandle(QPainter& p, QPointF c, bool hot, bool round = false) {
    p.setPen(QPen(QColor(0, 0, 0, 200), 1));
    p.setBrush(hot ? kOutline : QColor(Qt::white));
    const QRectF r(c - QPointF(3.5, 3.5), QSizeF(7, 7));
    if (round) p.drawEllipse(r);
    else p.drawRect(r);
}

}  // namespace

SelectEditor::SelectEditor(SlideView* view, AnnotationModel* model, QObject* parent) : QObject(parent), m_view(view), m_model(model) {
    connect(m_model, &AnnotationModel::selectionChanged, this, [this] {
        // A different selection ends the transform box (keeping the result).
        if (m_xform && m_drag == Drag::None) {
            std::vector<FeatureId> ids;
            for (const auto& e : m_xformStart) ids.push_back(e.first);
            if (ids != m_model->editableSelection()) endTransform(false);
        }
        // Vertices stay selected only on selected, editable shapes.
        m_vsel.erase(std::remove_if(m_vsel.begin(), m_vsel.end(),
                                    [this](const VertexSel& v) { return !m_model->isSelected(v.id) || m_model->isLocked(v.id); }),
                     m_vsel.end());
        m_view->invalidateOverlay();
    });
    connect(m_model, &AnnotationModel::changed, this, [this] { m_view->invalidateOverlay(); });
    // Any other edit (or an undo) may renumber the vertices.
    connect(m_model, &AnnotationModel::modified, this, [this] {
        if (!m_keepVsel) clearVertexSelection();
    });
}

double SelectEditor::scale() const { return m_view->viewport().scale; }

QPointF SelectEditor::toWin(QPointF s) const {
    const Viewport v = m_view->viewport();
    return {(s.x() - v.cx) * v.scale + m_view->width() / 2.0, (s.y() - v.cy) * v.scale + m_view->height() / 2.0};
}

SelectEditor::Shape SelectEditor::shapeOf(const Feature& f) {
    switch (f.kind()) {
    case Feature::Kind::Point: return Shape::Point;
    case Feature::Kind::Line: return Shape::Line;
    case Feature::Kind::Area: break;
    }
    if (f.parts.size() != 1 || f.parts[0].size() != 1) return Shape::Polygon;
    const QPolygonF& r = f.parts[0][0];
    const int n = int(r.size());
    if (!geom::isClosed(r)) return Shape::Polygon;
    const QRectF box = r.boundingRect();
    const double tol = 1e-6 * std::max({1.0, box.width(), box.height()});
    const QString hint = f.properties.value(QLatin1String("shape")).toString();
    if (hint == QLatin1String("ellipse") && n == geom::kEllipseSegments + 1) {
        // Still axis-aligned: its east and south points where its box says.
        const QPointF e = r[0], s = r[geom::kEllipseSegments / 4];
        if (std::abs(e.x() - box.right()) <= tol && std::abs(e.y() - box.center().y()) <= tol && std::abs(s.y() - box.bottom()) <= tol &&
            std::abs(s.x() - box.center().x()) <= tol)
            return Shape::Ellipse;
    }
    // Circles had 32 points before they had kEllipseSegments.
    if (f.properties.contains(QLatin1String("radius")) && (n == 33 || n == geom::kEllipseSegments + 1)) return Shape::Circle;
    if (n == 5) {
        for (int i = 0; i < 4; ++i) {
            const QPointF a = r[i], b = r[i + 1];
            if (a == b || (a.x() != b.x() && a.y() != b.y())) return Shape::Polygon;
        }
        if (r[0].x() == r[1].x() && r[1].x() == r[2].x()) return Shape::Polygon;  // degenerate
        return hint == QLatin1String("square") && std::abs(box.width() - box.height()) <= tol ? Shape::Square : Shape::Rect;
    }
    return Shape::Polygon;
}

FeatureId SelectEditor::target() const {
    const std::vector<FeatureId>& sel = m_model->selection();
    if (sel.size() != 1 || m_model->isLocked(sel[0])) return 0;
    return sel[0];
}

bool SelectEditor::showsHandles(const Feature& f) const {
    const double s = scale();
    switch (shapeOf(f)) {
    case Shape::Point: return false;
    case Shape::Rect:
    case Shape::Square:
    case Shape::Ellipse:
    case Shape::Circle: return f.bounds.width() * s >= 12 && f.bounds.height() * s >= 12;
    case Shape::Line: {
        double len = 0;
        int n = 0;
        for (const auto& part : f.parts) {
            len += geom::length(part[0]);
            n += int(part[0].size());
        }
        return n > 0 && len * s / n >= kMinSpacing;
    }
    case Shape::Polygon: {
        const geom::MultiPolygon mp = geom::fromFeature(f);
        const int n = geom::vertexCount(mp);
        return n > 0 && geom::perimeter(mp) * s / n >= kMinSpacing;
    }
    }
    return false;
}

bool SelectEditor::handlesShown() const {
    const FeatureId t = target();
    return t && showsHandles(*m_model->feature(t));
}

std::vector<QPointF> SelectEditor::transformHandles() const {
    const QPolygonF box = m_boxT.map(QPolygonF(m_box));  // tl tr br bl tl
    std::vector<QPointF> h;
    for (int i = 0; i < 4; ++i) h.push_back(toWin(box[i]));
    for (int i = 0; i < 4; ++i) h.push_back((h[size_t(i)] + h[size_t((i + 1) % 4)]) / 2);
    // Rotate: above the top edge's midpoint, away from the center.
    const QPointF c = (h[0] + h[2]) / 2;
    QPointF d = h[4] - c;
    const double len = std::hypot(d.x(), d.y());
    d = len > 0 ? d / len : QPointF(0, -1);
    h.push_back(h[4] + d * kRotateOffset);
    return h;
}

SelectEditor::Pick SelectEditor::pick(QPointF win) const {
    Pick r;
    if (!m_view->slide()) return r;
    if (m_xform) {
        const std::vector<QPointF> h = transformHandles();
        if (QLineF(h[8], win).length() <= kHandleHit + 2) {
            r.type = Hit::XRotate;
            return r;
        }
        for (int i = 0; i < 8; ++i)
            if (QLineF(h[size_t(i)], win).length() <= kHandleHit) {
                r.type = Hit::XScale;
                r.handle = i;
                return r;
            }
        if (QPolygonF({h[0], h[1], h[2], h[3]}).containsPoint(win, Qt::OddEvenFill)) r.type = Hit::XMove;
        return r;
    }
    if (!m_vsel.empty()) {
        const auto [id, v] = pickSelectedVertex(win);
        if (id) {
            r.type = Hit::SelectedVertex;
            r.id = id;
            r.v = v;
            return r;
        }
    }
    const QPointF slide = m_view->toSlide(win);
    if (const FeatureId t = target()) {
        const Feature& f = *m_model->feature(t);
        const Shape s = shapeOf(f);
        if (showsHandles(f)) {
            if (s == Shape::Rect || s == Shape::Square || s == Shape::Ellipse) {
                // A square resizes from its corners only.
                const QRectF box = s == Shape::Ellipse ? geom::ellipseBox(f.parts[0][0]) : f.bounds;
                for (int i = 0; i < (s == Shape::Square ? 4 : 8); ++i)
                    if (QLineF(toWin(rectHandle(box, i)), win).length() <= kHandleHit) {
                        r.type = i < 4 ? Hit::RectCorner : Hit::RectEdge;
                        r.handle = i;
                        return r;
                    }
            } else if (s == Shape::Circle) {
                const QPolygonF& ring = f.parts[0][0];
                const int q = circleQuarter(ring);
                for (int i = 0; i < 4; ++i)
                    if (QLineF(toWin(ring[i * q]), win).length() <= kHandleHit) {
                        r.type = Hit::CircleRadius;
                        r.handle = i;
                        r.v = {0, 0, i * q};
                        return r;
                    }
            } else {
                double best = kHandleHit;
                for (int pi = 0; pi < int(f.parts.size()); ++pi)
                    for (int ri = 0; ri < int(f.parts[size_t(pi)].size()); ++ri) {
                        const QPolygonF& ring = f.parts[size_t(pi)][size_t(ri)];
                        for (int k = 0; k < geom::distinctCount(ring); ++k) {
                            const double d = QLineF(toWin(ring[k]), win).length();
                            if (d <= best) {
                                best = d;
                                r.type = Hit::Vertex;
                                r.v = {pi, ri, k};
                            }
                        }
                    }
                if (r.type == Hit::Vertex) return r;
            }
            // Edges, for inserting vertices.
            double best = kEdgeHit;
            const bool area = f.kind() == Feature::Kind::Area;
            for (int pi = 0; pi < int(f.parts.size()); ++pi)
                for (int ri = 0; ri < int(f.parts[size_t(pi)].size()); ++ri) {
                    const QPolygonF& ring = f.parts[size_t(pi)][size_t(ri)];
                    const int n = int(ring.size());
                    const int segs = area && !geom::isClosed(ring) ? n : n - 1;  // an unclosed ring's last edge
                    for (int k = 0; k < segs; ++k) {
                        QPointF at;
                        const double d = segDist(win, toWin(ring[k]), toWin(ring[(k + 1) % n]), &at);
                        if (d <= best) {
                            best = d;
                            r.type = Hit::Edge;
                            r.v = {pi, ri, k};
                            r.at = m_view->toSlide(at);
                        }
                    }
                }
            if (r.type == Hit::Edge) return r;
        }
    }
    // Inside (or on) any selected shape that can be edited.
    const double tol = 4 / scale();
    for (FeatureId id : m_model->visibleIn(QRectF(slide.x() - tol, slide.y() - tol, 2 * tol, 2 * tol)))
        if (m_model->isSelected(id) && !m_model->isLocked(id) && hitsFeature(*m_model->feature(id), slide, tol)) {
            r.type = Hit::Inside;
            return r;
        }
    return r;
}

std::vector<std::pair<FeatureId, Feature>> SelectEditor::snapshot(const std::vector<FeatureId>& ids) const {
    std::vector<std::pair<FeatureId, Feature>> out;
    out.reserve(ids.size());
    for (FeatureId id : ids)
        if (const Feature* f = m_model->feature(id)) out.emplace_back(id, *f);
    return out;
}

void SelectEditor::begin(Drag d, std::vector<FeatureId> ids, QPointF win) {
    m_drag = d;
    m_pressWin = win;
    m_startSlide = m_view->toSlide(win);
    m_orig = snapshot(ids);
    m_work = m_orig;
    m_key = m_xform ? m_xformKey : nextKey();
    m_boxT = QTransform();
    m_hover = Pick();  // no hover feedback (e.g. the insert point) while dragging
    m_commitClock.invalidate();
    m_uncommitted = false;
    switch (d) {
    case Drag::Vertex: m_text = tr("Move vertex"); break;
    case Drag::Rect:
    case Drag::Circle: m_text = tr("Resize"); break;
    case Drag::Transform: m_text = tr("Transform"); break;
    default: m_text = tr("Move"); break;
    }
}

void SelectEditor::update(QPointF win, Qt::KeyboardModifiers mods) {
    const QPointF p = m_view->toSlide(win);
    m_work = m_orig;
    switch (m_drag) {
    case Drag::Move: {
        const QPointF d = p - m_startSlide;
        const QTransform t = QTransform::fromTranslate(d.x(), d.y());
        for (auto& e : m_work) geom::transform(e.second, t);
        break;
    }
    case Drag::Vertex:
        geom::moveVertex(m_work[0].second, m_pick.v, p);
        break;
    case Drag::Vertices: {
        const QPointF d = p - m_startSlide;
        for (size_t i = 0; i < m_work.size(); ++i)
            if (const VertexSel* s = vselOf(m_work[i].first))
                for (const geom::VertexRef& v : s->v)
                    if (validRef(m_orig[i].second, v)) geom::moveVertex(m_work[i].second, v, vertexAt(m_orig[i].second, v) + d);
        break;
    }
    case Drag::Rect: {
        const Feature& f0 = m_orig[0].second;
        const Shape shape = shapeOf(f0);
        const QRectF b0 = shape == Shape::Ellipse ? geom::ellipseBox(f0.parts[0][0]) : f0.bounds;
        QRectF r = b0;
        const int h = m_pick.handle;
        if (h < 4) {
            const QPointF a = rectHandle(b0, oppositeHandle(h));
            QPointF q = p;
            if (shape == Shape::Square) {
                // The larger of the two sides, toward the cursor.
                const QPointF d = p - a;
                const double side = std::max(std::abs(d.x()), std::abs(d.y()));
                q = a + QPointF(d.x() < 0 ? -side : side, d.y() < 0 ? -side : side);
            }
            r = QRectF(a, q).normalized();
        } else {
            if (h == 4) r.setTop(p.y());
            else if (h == 5) r.setRight(p.x());
            else if (h == 6) r.setBottom(p.y());
            else r.setLeft(p.x());
            r = r.normalized();
        }
        const double minSide = 1;  // level-0 px; keeps it a rectangle
        if (r.width() < minSide) r.setWidth(minSide);
        if (r.height() < minSide) r.setHeight(minSide);
        if (shape == Shape::Square) r.setSize(QSizeF(std::max(r.width(), r.height()), std::max(r.width(), r.height())));
        m_work[0].second.parts = {{shape == Shape::Ellipse ? geom::ellipseRing(r.center(), r.width() / 2, r.height() / 2) : geom::rectRing(r)}};
        break;
    }
    case Drag::Circle: {
        Feature& f = m_work[0].second;
        const QPointF c = ringCenter(f.parts[0][0]);
        const double radius = std::max(QLineF(c, p).length(), 0.5);
        f.parts = {{geom::ellipseRing(c, radius, radius)}};
        f.properties[QStringLiteral("radius")] = radius;
        break;
    }
    case Drag::Transform: {
        QTransform t;
        double radiusScale = 1;
        bool uniform = true, rotated = false;
        if (m_pick.type == Hit::XMove) {
            const QPointF d = p - m_startSlide;
            t = QTransform::fromTranslate(d.x(), d.y());
        } else if (m_pick.type == Hit::XRotate) {
            const QPointF c = m_box.center();
            const QPointF a = m_startSlide - c, b = p - c;
            double deg = (std::atan2(b.y(), b.x()) - std::atan2(a.y(), a.x())) * 180 / kPi;
            if (mods & Qt::ShiftModifier) deg = std::round(deg / 15) * 15;
            rotated = std::fmod(deg, 360) != 0;
            t.translate(c.x(), c.y());
            t.rotate(deg);
            t.translate(-c.x(), -c.y());
        } else {
            const int h = m_pick.handle;
            const QPointF s = rectHandle(m_box, h);
            const QPointF a = (mods & Qt::AltModifier) ? m_box.center() : rectHandle(m_box, oppositeHandle(h));
            const bool affectsX = h < 4 || h == 5 || h == 7, affectsY = h < 4 || h == 4 || h == 6;
            double sx = 1, sy = 1;
            if (affectsX && std::abs(s.x() - a.x()) > 1e-9) sx = (p.x() - a.x()) / (s.x() - a.x());
            if (affectsY && std::abs(s.y() - a.y()) > 1e-9) sy = (p.y() - a.y()) / (s.y() - a.y());
            if (mods & Qt::ShiftModifier) {
                if (h < 4) sx = sy = std::abs(sx) > std::abs(sy) ? sx : sy;
                else if (affectsX) sy = sx;
                else sx = sy;
            }
            t.translate(a.x(), a.y());
            t.scale(sx, sy);
            t.translate(-a.x(), -a.y());
            uniform = std::abs(std::abs(sx) - std::abs(sy)) < 1e-9;
            radiusScale = std::abs(sx);
        }
        m_boxT = t;
        for (auto& e : m_work) {
            Feature& f = e.second;
            const Shape before = shapeOf(f);
            geom::transform(f, t);
            QJsonObject& props = f.properties;
            // Rebuilt from their new box, so a flip keeps their points in order.
            auto asEllipse = [&f] {
                const QRectF box = geom::ellipseBox(f.parts[0][0]);
                f.parts = {{geom::ellipseRing(box.center(), box.width() / 2, box.height() / 2)}};
            };
            if (before == Shape::Circle) {
                if (uniform) {
                    props[QStringLiteral("radius")] = props.value(QLatin1String("radius")).toDouble() * radiusScale;
                } else if (!rotated) {  // stretched: an ellipse
                    geom::dropShapeHints(props);
                    asEllipse();
                    props[QStringLiteral("shape")] = QStringLiteral("ellipse");
                }
            } else if (before == Shape::Ellipse) {
                if (rotated) geom::dropShapeHints(props);
                else asEllipse();
            } else if (before == Shape::Square && (rotated || !uniform)) {
                geom::dropShapeHints(props);
            } else if (before == Shape::Polygon || before == Shape::Rect) {
                geom::dropShapeHints(props);  // stale hints
            }
        }
        break;
    }
    default:
        return;
    }
    commit(false);
}

void SelectEditor::commit(bool final) {
    if (m_work.empty()) return;
    if (!final && (m_work.size() > kMaxLiveCommit || (m_commitClock.isValid() && m_commitClock.elapsed() < 30))) {
        m_uncommitted = true;
        return;
    }
    m_keepVsel = m_drag == Drag::Vertices;
    m_model->modify(m_work, m_text, m_key);
    m_keepVsel = false;
    m_commitClock.restart();
    m_uncommitted = false;
}

void SelectEditor::endDrag() {
    m_drag = Drag::None;
    m_orig.clear();
    m_work.clear();
    m_boxT = QTransform();
    m_hover = m_hoverOn ? pick(m_hoverWin) : Pick();
    m_view->invalidateOverlay();
}

void SelectEditor::setHoverFeedback(bool on) {
    m_hoverOn = on;
    m_hover = on ? pick(m_hoverWin) : Pick();
    m_view->invalidateOverlay();
}

void SelectEditor::endTransform(bool revert) {
    if (!m_xform) return;
    if (revert) {
        bool changed = false;
        for (const auto& e : m_xformStart)
            if (const Feature* f = m_model->feature(e.first)) changed = changed || f->parts != e.second.parts;
        if (changed) m_model->modify(m_xformStart, tr("Transform"), m_xformKey);
    }
    m_xform = false;
    m_xformStart.clear();
    m_view->invalidateOverlay();
}

void SelectEditor::startTransform() {
    endDrag();
    endTransform(false);
    const std::vector<FeatureId> ids = m_model->editableSelection();
    if (ids.empty()) return;
    m_xformStart = snapshot(ids);
    m_box = QRectF();
    for (const auto& e : m_xformStart) m_box = m_box.isNull() ? e.second.bounds : m_box.united(e.second.bounds);
    // A point or a straight horizontal line: give the box some size.
    if (m_box.width() <= 0) m_box.adjust(-1, 0, 1, 0);
    if (m_box.height() <= 0) m_box.adjust(0, -1, 0, 1);
    m_xformKey = nextKey();
    m_boxT = QTransform();
    m_xform = true;
    m_view->invalidateOverlay();
}

void SelectEditor::cancel() {
    if (m_drag != Drag::None && m_drag != Drag::Pending) {
        m_work = m_orig;
        commit(true);
    }
    endDrag();
    endTransform(false);
    m_cursor = -1;
}

void SelectEditor::setCursorFor(const Pick& p) {
    Qt::CursorShape c = Qt::ArrowCursor;
    switch (p.type) {
    case Hit::SelectedVertex:
    case Hit::Vertex:
    case Hit::RectCorner:
    case Hit::RectEdge:
    case Hit::CircleRadius:
    case Hit::XScale: c = Qt::CrossCursor; break;
    case Hit::XRotate: c = Qt::OpenHandCursor; break;
    case Hit::Edge:
    case Hit::Inside:
    case Hit::XMove: c = Qt::SizeAllCursor; break;
    case Hit::None: break;
    }
    if (int(c) != m_cursor) {
        m_cursor = int(c);
        m_view->setCursor(c);
    }
}

bool SelectEditor::press(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || !m_view->slide()) return false;
    const QPointF win = e->position();
    const Qt::KeyboardModifiers mods = e->modifiers();
    Pick p = pick(win);
    if (m_xform) {
        if (p.type == Hit::XScale || p.type == Hit::XRotate || p.type == Hit::XMove) {
            std::vector<FeatureId> ids;
            for (const auto& x : m_xformStart) ids.push_back(x.first);
            m_pick = p;
            begin(Drag::Transform, ids, win);
            return true;
        }
        endTransform(false);  // clicked outside the box: keep it
        p = pick(win);
    }
    const FeatureId t = target();
    m_pick = p;
    switch (p.type) {
    case Hit::SelectedVertex:
        if (mods & (Qt::ShiftModifier | Qt::ControlModifier)) {  // take it out
            toggleVertex(p.id, p.v);
            m_drag = Drag::Consumed;
            return true;
        }
        if (mods & Qt::AltModifier) {
            Feature f = *m_model->feature(p.id);
            geom::dropShapeHints(f.properties);
            if (geom::deleteVertex(f, p.v)) m_model->modify(p.id, f, tr("Delete vertex"));
            m_hover = Pick();
            m_drag = Drag::Consumed;
            return true;
        }
        beginVertices(win);
        return true;
    case Hit::Vertex:
        if (mods & (Qt::ShiftModifier | Qt::ControlModifier)) {  // add it to the vertex selection
            toggleVertex(t, p.v);
            m_drag = Drag::Consumed;
            return true;
        }
        if (mods & Qt::AltModifier) {
            Feature f = *m_model->feature(t);
            if (geom::deleteVertex(f, p.v)) m_model->modify(t, f, tr("Delete vertex"));
            m_hover = Pick();
            m_drag = Drag::Consumed;
            return true;
        }
        begin(Drag::Vertex, {t}, win);
        return true;
    case Hit::RectCorner:
        if ((mods & Qt::ControlModifier) && shapeOf(*m_model->feature(t)) != Shape::Ellipse) {
            // Free vertex edit: the corner's vertex; it becomes a polygon.
            const QPolygonF& ring = m_model->feature(t)->parts[0][0];
            const QPointF corner = rectHandle(m_model->feature(t)->bounds, p.handle);
            int best = 0;
            for (int k = 1; k < 4; ++k)
                if (QLineF(ring[k], corner).length() < QLineF(ring[best], corner).length()) best = k;
            m_pick.type = Hit::Vertex;
            m_pick.v = {0, 0, best};
            begin(Drag::Vertex, {t}, win);
            geom::dropShapeHints(m_orig[0].second.properties);
            m_work = m_orig;
            return true;
        }
        begin(Drag::Rect, {t}, win);
        return true;
    case Hit::RectEdge:
        if ((mods & Qt::ControlModifier) && shapeOf(*m_model->feature(t)) == Shape::Ellipse) {
            // An ellipse's edge handles are vertices (t r b l): edit freely.
            const int q = geom::kEllipseSegments / 4;
            const int at[] = {3 * q, 0, q, 2 * q};
            m_pick.type = Hit::Vertex;
            m_pick.v = {0, 0, at[p.handle - 4]};
            begin(Drag::Vertex, {t}, win);
            geom::dropShapeHints(m_orig[0].second.properties);
            m_work = m_orig;
            return true;
        }
        begin(Drag::Rect, {t}, win);
        return true;
    case Hit::CircleRadius:
        if (mods & Qt::ControlModifier) {
            m_pick.type = Hit::Vertex;
            begin(Drag::Vertex, {t}, win);
            geom::dropShapeHints(m_orig[0].second.properties);  // now a polygon
            m_work = m_orig;
            return true;
        }
        begin(Drag::Circle, {t}, win);
        return true;
    case Hit::Edge:
        if (mods & Qt::ShiftModifier) {
            // Insert a vertex there and drag it.
            begin(Drag::Vertex, {t}, win);
            Feature& f = m_orig[0].second;
            geom::dropShapeHints(f.properties);
            m_pick.type = Hit::Vertex;
            m_pick.v = geom::insertVertex(f, p.v, p.at);
            m_work = m_orig;
            m_text = tr("Insert vertex");
            commit(true);
            return true;
        }
        [[fallthrough]];
    case Hit::Inside:
        if (mods & (Qt::ControlModifier | Qt::ShiftModifier)) return false;  // toggle / rubber band
        begin(Drag::Pending, m_model->editableSelection(), win);
        return true;
    default:
        return false;
    }
}

bool SelectEditor::move(QMouseEvent* e) {
    const QPointF win = e->position();
    if (m_drag == Drag::None) {
        // Hover: highlight the handle under the cursor.
        m_hoverWin = win;
        const Pick p = pick(win);
        if (p.type != m_hover.type || !(p.v == m_hover.v) || p.handle != m_hover.handle) m_view->invalidateOverlay();
        m_hover = p;
        setCursorFor(p);
        return false;
    }
    if (!(e->buttons() & Qt::LeftButton)) {  // lost the release
        commit(true);
        endDrag();
        return false;
    }
    if (m_drag == Drag::Consumed) return true;
    if (m_drag == Drag::Pending) {
        if (QLineF(m_pressWin, win).length() < 3) return true;
        m_drag = Drag::Move;
        m_text = m_orig.size() == 1 ? tr("Move annotation") : tr("Move %1 annotations").arg(m_orig.size());
    }
    update(win, e->modifiers());
    m_view->invalidateOverlay();
    return true;
}

bool SelectEditor::release(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || m_drag == Drag::None) return false;
    if (m_drag == Drag::Pending) {  // no drag: a click, which selects
        endDrag();
        return false;
    }
    if (m_drag == Drag::Consumed) {
        endDrag();
        return true;
    }

    update(e->position(), e->modifiers());
    commit(true);
    if (m_drag == Drag::Transform) {
        m_box = QRectF();
        for (const auto& w : m_work) m_box = m_box.isNull() ? boundsOf(w.second) : m_box.united(boundsOf(w.second));
        if (m_box.width() <= 0) m_box.adjust(-1, 0, 1, 0);
        if (m_box.height() <= 0) m_box.adjust(0, -1, 0, 1);
    }
    endDrag();
    return true;
}

bool SelectEditor::doubleClick(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || m_xform) return m_xform;
    const Pick p = pick(e->position());
    const FeatureId t = target();
    if (p.type == Hit::Edge) {
        Feature f = *m_model->feature(t);
        geom::dropShapeHints(f.properties);
        geom::insertVertex(f, p.v, p.at);
        m_model->modify(t, f, tr("Insert vertex"));
        return true;
    }
    return p.type == Hit::Vertex || p.type == Hit::SelectedVertex || p.type == Hit::RectCorner || p.type == Hit::RectEdge || p.type == Hit::CircleRadius;
}

bool SelectEditor::key(QKeyEvent* e) {
    switch (e->key()) {
    case Qt::Key_Escape:
        if (m_drag != Drag::None && m_drag != Drag::Pending) {
            m_work = m_orig;  // put it back
            commit(true);
            endDrag();
            return true;
        }
        if (m_xform) {
            endTransform(true);
            return true;
        }
        if (!m_vsel.empty()) {
            clearVertexSelection();
            return true;
        }
        return false;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (!m_xform) return false;
        endTransform(false);
        return true;
    case Qt::Key_Delete:
    case Qt::Key_Backspace: {
        if (m_drag == Drag::None && !m_vsel.empty()) {
            deleteSelectedVertices();
            return true;
        }
        // Over a vertex handle: that vertex.
        const FeatureId t = target();
        if (m_drag != Drag::None || !t) return false;
        const Pick under = pick(m_hoverWin);
        if (under.type != Hit::Vertex) return false;
        Feature f = *m_model->feature(t);
        if (geom::deleteVertex(f, under.v)) m_model->modify(t, f, tr("Delete vertex"));
        m_hover = pick(m_hoverWin);
        return true;

    }
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down: {
        if (m_drag != Drag::None || (e->modifiers() & Qt::ControlModifier)) return false;
        if (!m_xform && !m_vsel.empty()) {
            const double step = ((e->modifiers() & Qt::ShiftModifier) ? 10 : 1) / scale();
            const int k = e->key();
            nudgeSelectedVertices(QPointF(k == Qt::Key_Left ? -step : k == Qt::Key_Right ? step : 0,
                                          k == Qt::Key_Up ? -step : k == Qt::Key_Down ? step : 0));
            return true;
        }
        const std::vector<FeatureId> ids = m_xform ? [this] {
            std::vector<FeatureId> v;
            for (const auto& x : m_xformStart) v.push_back(x.first);
            return v;
        }()
                                                   : m_model->editableSelection();
        if (ids.empty()) return false;
        const double step = ((e->modifiers() & Qt::ShiftModifier) ? 10 : 1) / scale();
        QPointF d;
        if (e->key() == Qt::Key_Left) d.setX(-step);
        else if (e->key() == Qt::Key_Right) d.setX(step);
        else if (e->key() == Qt::Key_Up) d.setY(-step);
        else d.setY(step);
        auto edits = snapshot(ids);
        const QTransform t = QTransform::fromTranslate(d.x(), d.y());
        for (auto& x : edits) geom::transform(x.second, t);
        m_model->modify(std::move(edits), tr("Nudge"), m_xform ? m_xformKey : kNudgeKey);
        if (m_xform) m_box.translate(d);
        return true;
    }
    default:
        return false;
    }
}

// ---- vertex selection -----------------------------------------------------

const SelectEditor::VertexSel* SelectEditor::vselOf(FeatureId id) const {
    for (const VertexSel& s : m_vsel)
        if (s.id == id) return &s;
    return nullptr;
}

bool SelectEditor::isVertexSelected(FeatureId id, geom::VertexRef v) const {
    const VertexSel* s = vselOf(id);
    return s && std::find(s->v.begin(), s->v.end(), v) != s->v.end();
}

int SelectEditor::selectedVertexCount() const {
    int n = 0;
    for (const VertexSel& s : m_vsel) n += int(s.v.size());
    return n;
}

void SelectEditor::clearVertexSelection() {
    if (m_vsel.empty()) return;
    m_vsel.clear();
    m_view->invalidateOverlay();
}

void SelectEditor::toggleVertex(FeatureId id, geom::VertexRef v) {
    if (!id || !v.valid()) return;
    auto it = std::find_if(m_vsel.begin(), m_vsel.end(), [id](const VertexSel& s) { return s.id == id; });
    if (it == m_vsel.end()) {
        m_vsel.push_back({id, {v}});
    } else {
        auto j = std::find(it->v.begin(), it->v.end(), v);
        if (j == it->v.end()) it->v.push_back(v);
        else it->v.erase(j);
        if (it->v.empty()) m_vsel.erase(it);
    }
    m_view->invalidateOverlay();
}

std::pair<FeatureId, geom::VertexRef> SelectEditor::pickSelectedVertex(QPointF win) const {
    std::pair<FeatureId, geom::VertexRef> best{0, {}};
    double bd = kHandleHit;
    for (const VertexSel& s : m_vsel) {
        const Feature* f = m_model->feature(s.id);
        if (!f) continue;
        for (const geom::VertexRef& v : s.v) {
            if (!validRef(*f, v)) continue;
            const double d = QLineF(toWin(vertexAt(*f, v)), win).length();
            if (d <= bd) {
                bd = d;
                best = {s.id, v};
            }
        }
    }
    return best;
}

void SelectEditor::selectVertices(const QPolygonF& area, Combine how) {
    if (!m_view->slide()) return;
    const QRectF b = area.boundingRect();
    std::vector<VertexSel> found;
    for (FeatureId id : m_model->visibleIn(b)) {
        const Feature& f = *m_model->feature(id);
        if (f.kind() == Feature::Kind::Point || m_model->isLocked(id)) continue;
        VertexSel s{id, {}};
        for (int pi = 0; pi < int(f.parts.size()); ++pi)
            for (int ri = 0; ri < int(f.parts[size_t(pi)].size()); ++ri) {
                const QPolygonF& ring = f.parts[size_t(pi)][size_t(ri)];
                for (int k = 0; k < geom::distinctCount(ring); ++k)
                    if (b.contains(ring[k]) && area.containsPoint(ring[k], Qt::OddEvenFill)) s.v.push_back({pi, ri, k});
            }
        if (!s.v.empty()) found.push_back(std::move(s));
    }

    std::vector<VertexSel> out = how == Combine::Replace ? std::vector<VertexSel>{} : m_vsel;
    for (VertexSel& s : found) {
        auto it = std::find_if(out.begin(), out.end(), [&](const VertexSel& o) { return o.id == s.id; });
        std::sort(s.v.begin(), s.v.end(), refLess);
        if (how == Combine::Remove) {
            if (it == out.end()) continue;
            std::vector<geom::VertexRef> a = it->v, keep;
            std::sort(a.begin(), a.end(), refLess);
            std::set_difference(a.begin(), a.end(), s.v.begin(), s.v.end(), std::back_inserter(keep), refLess);
            it->v = std::move(keep);
        } else if (it == out.end()) {
            out.push_back(std::move(s));
        } else {
            std::vector<geom::VertexRef> a = it->v, both;
            std::sort(a.begin(), a.end(), refLess);
            std::set_union(a.begin(), a.end(), s.v.begin(), s.v.end(), std::back_inserter(both), refLess);
            it->v = std::move(both);
        }
    }
    out.erase(std::remove_if(out.begin(), out.end(), [](const VertexSel& s) { return s.v.empty(); }), out.end());
    m_vsel = std::move(out);

    // Their shapes are the selection (so the rest of their handles show).
    if (how != Combine::Remove) {
        std::vector<FeatureId> sel = how == Combine::Add ? m_model->selection() : std::vector<FeatureId>{};
        for (const VertexSel& s : m_vsel)
            if (how == Combine::Replace || !m_model->isSelected(s.id)) sel.push_back(s.id);
        m_model->setSelection(std::move(sel));
    }
    m_view->invalidateOverlay();
}

bool SelectEditor::pressSelectedVertex(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || m_vsel.empty() || m_xform || e->modifiers() != Qt::NoModifier) return false;
    m_hoverWin = e->position();
    const Pick p = pick(e->position());
    if (p.type != Hit::SelectedVertex) return false;
    m_pick = p;
    beginVertices(e->position());
    return true;
}

void SelectEditor::beginVertices(QPointF win) {
    std::vector<FeatureId> ids;
    for (const VertexSel& s : m_vsel) ids.push_back(s.id);
    begin(Drag::Vertices, ids, win);
    const int n = selectedVertexCount();
    m_text = n == 1 ? tr("Move vertex") : tr("Move %1 vertices").arg(n);
    // A circle whose vertices don't all move together isn't a circle any more.
    for (auto& o : m_orig) {
        const VertexSel* s = vselOf(o.first);
        if (s && int(s->v.size()) < totalVertices(o.second)) geom::dropShapeHints(o.second.properties);
    }
    m_work = m_orig;
}

void SelectEditor::nudgeSelectedVertices(QPointF d) {
    std::vector<std::pair<FeatureId, Feature>> edits;
    for (const VertexSel& s : m_vsel) {
        const Feature* f0 = m_model->feature(s.id);
        if (!f0) continue;
        Feature f = *f0;
        if (int(s.v.size()) < totalVertices(f)) geom::dropShapeHints(f.properties);
        for (const geom::VertexRef& v : s.v)
            if (validRef(*f0, v)) geom::moveVertex(f, v, vertexAt(*f0, v) + d);
        edits.emplace_back(s.id, std::move(f));
    }
    if (edits.empty()) return;
    m_keepVsel = true;
    m_model->modify(std::move(edits), tr("Nudge vertices"), kVertexNudgeKey);
    m_keepVsel = false;
}

void SelectEditor::deleteSelectedVertices() {
    std::vector<std::pair<FeatureId, Feature>> edits;
    std::vector<FeatureId> gone;  // every vertex selected: the whole shape
    int n = 0;
    for (const VertexSel& s : m_vsel) {
        const Feature* f0 = m_model->feature(s.id);
        if (!f0) continue;
        if (int(s.v.size()) >= totalVertices(*f0)) {
            gone.push_back(s.id);
            n += int(s.v.size());
            continue;
        }
        Feature f = *f0;
        geom::dropShapeHints(f.properties);
        std::vector<geom::VertexRef> v = s.v;
        std::sort(v.begin(), v.end(), [](const geom::VertexRef& a, const geom::VertexRef& b) { return refLess(b, a); });
        // From the back, so the indices still to come stay put; a hole that
        // goes takes its remaining vertices with it.
        geom::VertexRef goneRing{-1, -1, -1};
        bool changed = false;
        for (const geom::VertexRef& r : v) {
            if (r.part == goneRing.part && r.ring == goneRing.ring) continue;
            if (!validRef(f, r)) continue;
            const size_t rings = f.parts[size_t(r.part)].size();
            if (!geom::deleteVertex(f, r)) continue;
            changed = true;
            ++n;
            if (f.parts[size_t(r.part)].size() != rings) goneRing = r;
        }
        if (changed) edits.emplace_back(s.id, std::move(f));
    }
    m_vsel.clear();
    m_view->invalidateOverlay();
    if (edits.empty() && gone.empty()) return;
    const QString text = n == 1 ? tr("Delete vertex") : tr("Delete %1 vertices").arg(n);
    QUndoStack* undo = m_model->undoStack();
    undo->beginMacro(text);
    if (!edits.empty()) m_model->modify(std::move(edits), text);
    if (!gone.empty()) m_model->remove(gone, text);
    undo->endMacro();
}

// ---- clipboard ------------------------------------------------------------

void SelectEditor::copy() {
    if (m_model->selection().empty()) return;
    QJsonArray feats;
    for (FeatureId id : m_model->selection()) feats.append(featureToJson(*m_model->feature(id)));
    QJsonObject doc{{QStringLiteral("type"), QStringLiteral("FeatureCollection")}, {QStringLiteral("features"), feats}};
    if (!slideKey.isEmpty()) doc[QStringLiteral("openscope")] = QJsonObject{{QStringLiteral("slide"), slideKey}};
    const QByteArray bytes = QJsonDocument(doc).toJson(QJsonDocument::Compact);
    auto* mime = new QMimeData;
    mime->setText(QString::fromUtf8(bytes));
    mime->setData(kMime, bytes);
    QGuiApplication::clipboard()->setMimeData(mime);
}

void SelectEditor::cut() {
    copy();
    const std::vector<FeatureId> ids = m_model->editableSelection();
    if (!ids.empty()) m_model->remove(ids, ids.size() == 1 ? tr("Cut annotation") : tr("Cut %1 annotations").arg(ids.size()));
}

void SelectEditor::addFeatures(std::vector<Feature> fs, const QString& text) {
    for (Feature& f : fs) {
        f.id = freshId(f.id);
        f.properties.remove(QStringLiteral("created"));
        f.layer = 0;  // the active layer
    }
    m_model->setSelection(m_model->addMany(std::move(fs), text));
}

int SelectEditor::paste() {
    if (!m_view->slide()) return 0;
    const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
    if (!mime) return 0;
    const QByteArray bytes = mime->hasFormat(kMime) ? mime->data(kMime) : mime->text().toUtf8();
    const QJsonDocument doc = QJsonDocument::fromJson(bytes);
    QJsonArray arr;
    QString fromSlide;
    if (doc.isArray()) {
        arr = doc.array();
    } else if (doc.isObject()) {
        const QJsonObject o = doc.object();
        if (o.value(QLatin1String("type")).toString() == QLatin1String("Feature")) arr.append(o);
        else arr = o.value(QLatin1String("features")).toArray();
        fromSlide = o.value(QLatin1String("openscope")).toObject().value(QLatin1String("slide")).toString();
    }
    std::vector<Feature> fs;
    QRectF bounds;
    for (const QJsonValue& v : arr) {
        Feature f;
        if (!featureFromJson(v.toObject(), &f, nullptr)) continue;
        const QRectF b = boundsOf(f);
        bounds = fs.empty() ? b : bounds.united(b);
        fs.push_back(std::move(f));
    }
    if (fs.empty()) return 0;
    // Copied from this slide: under the cursor (or the view center). From
    // another slide, or from elsewhere: where they were.
    if (!slideKey.isEmpty() && fromSlide == slideKey) {
        const bool inView = QRectF(0, 0, m_view->width(), m_view->height()).contains(m_hoverWin);
        const QPointF to = m_view->toSlide(inView ? m_hoverWin : QPointF(m_view->width() / 2.0, m_view->height() / 2.0));
        const QPointF d = to - bounds.center();
        const QTransform t = QTransform::fromTranslate(d.x(), d.y());
        for (Feature& f : fs) geom::transform(f, t);
    }
    const int n = int(fs.size());
    addFeatures(std::move(fs), n == 1 ? tr("Paste annotation") : tr("Paste %1 annotations").arg(n));
    return n;
}

void SelectEditor::duplicate() {
    if (m_model->selection().empty()) return;
    // A little down and to the right, so the copy shows.
    const double d = 16 / scale();
    const QTransform t = QTransform::fromTranslate(d, d);
    std::vector<Feature> fs;
    for (FeatureId id : m_model->selection()) {
        Feature f = *m_model->feature(id);
        geom::transform(f, t);
        fs.push_back(std::move(f));
    }
    const int n = int(fs.size());
    addFeatures(std::move(fs), n == 1 ? tr("Duplicate annotation") : tr("Duplicate %1 annotations").arg(n));
}

// ---- painting -------------------------------------------------------------

QRect SelectEditor::previewRect() const {
    if (!m_view->slide()) return {};
    QRectF r;
    auto add = [&](const QRectF& b) { r = r.isNull() ? b : r.united(b); };
    auto winRect = [&](const QRectF& b) { return QRectF(toWin(b.topLeft()), toWin(b.bottomRight())).normalized(); };
    if (m_drag != Drag::None && m_drag != Drag::Pending)
        for (const auto& w : m_work) add(winRect(boundsOf(w.second)));
    for (const VertexSel& v : m_vsel)
        if (const Feature* f = m_model->feature(v.id)) add(winRect(f->bounds));
    if (m_xform) {
        QPolygonF h;
        for (const QPointF& q : transformHandles()) h << q;
        add(h.boundingRect());
    } else if (const FeatureId t = target()) {
        const Feature& f = *m_model->feature(t);
        if (f.kind() != Feature::Kind::Point) {
            const QRectF b = winRect(f.bounds);
            add(b);
            add(QRectF(b.topLeft() - QPointF(0, 28), QSizeF(220, 26)));  // the zoom-in hint
        }
    }
    return r.isNull() ? QRect() : r.toAlignedRect().adjusted(-12, -12, 12, 12);
}

void SelectEditor::paint(QPainter& p) {
    if (!m_view->slide()) return;
    paintHandles(p);
    paintVertexSelection(p);
}

void SelectEditor::paintVertexSelection(QPainter& p) {
    if (m_vsel.empty()) return;
    const QRectF window(-10, -10, m_view->width() + 20, m_view->height() + 20);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(0, 0, 0, 220), 1));
    p.setBrush(kVertexSelected);
    for (const VertexSel& s : m_vsel) {
        const Feature* f = m_model->feature(s.id);
        if (m_drag == Drag::Vertices)  // where they're going
            for (const auto& w : m_work)
                if (w.first == s.id) f = &w.second;
        if (!f) continue;
        for (const geom::VertexRef& v : s.v) {
            if (!validRef(*f, v)) continue;
            const QPointF w = toWin(vertexAt(*f, v));
            if (window.contains(w)) p.drawRect(QRectF(w - QPointF(4, 4), QSizeF(8, 8)));
        }
    }
}

void SelectEditor::paintHandles(QPainter& p) {
    if (!m_view->slide()) return;
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF window(-10, -10, m_view->width() + 20, m_view->height() + 20);

    // The shapes being dragged (the tiles catch up behind).
    if (m_drag != Drag::None && m_drag != Drag::Pending) {
        QPen pen(kOutline, 1.5);
        pen.setCosmetic(true);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        if (m_work.size() > 200) {
            QRectF b;
            for (const auto& w : m_work) b = b.isNull() ? boundsOf(w.second) : b.united(boundsOf(w.second));
            p.drawRect(QRectF(toWin(b.topLeft()), toWin(b.bottomRight())));
        } else {
            for (const auto& w : m_work)
                for (const auto& part : w.second.parts)
                    for (const QPolygonF& ring : part) {
                        QPolygonF wr;
                        wr.reserve(ring.size());
                        for (const QPointF& q : ring) wr.append(toWin(q));
                        if (w.second.kind() == Feature::Kind::Point) p.drawEllipse(wr[0], 5, 5);
                        else p.drawPolyline(wr);
                    }
        }
    }

    if (m_xform) {
        const std::vector<QPointF> h = transformHandles();
        QPen dash(Qt::white, 1, Qt::DashLine);
        dash.setCosmetic(true);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 0, 0, 160), 3));
        p.drawPolygon(QPolygonF({h[0], h[1], h[2], h[3]}));
        p.setPen(dash);
        p.drawPolygon(QPolygonF({h[0], h[1], h[2], h[3]}));
        p.drawLine(h[4], h[8]);
        for (int i = 0; i < 8; ++i)
            drawHandle(p, h[size_t(i)], (m_drag == Drag::Transform && m_pick.handle == i && m_pick.type == Hit::XScale) ||
                                            (m_drag == Drag::None && m_hover.type == Hit::XScale && m_hover.handle == i));
        drawHandle(p, h[8], m_hover.type == Hit::XRotate || (m_drag == Drag::Transform && m_pick.type == Hit::XRotate), true);
        return;
    }

    const FeatureId t = target();
    if (!t) return;
    const bool editing = m_drag == Drag::Vertex || m_drag == Drag::Rect || m_drag == Drag::Circle;
    const Feature* live = m_model->feature(t);
    if (m_drag == Drag::Vertices)
        for (const auto& w : m_work)
            if (w.first == t) live = &w.second;
    const Feature& f = editing && !m_work.empty() ? m_work[0].second : *live;
    const Shape shape = shapeOf(f);
    if (shape == Shape::Point) return;
    if (!showsHandles(f)) {
        if (shape != Shape::Polygon && shape != Shape::Line) return;
        const QRectF b(toWin(f.bounds.topLeft()), toWin(f.bounds.bottomRight()));
        QPointF at = b.topLeft() - QPointF(0, 26);
        at.setX(std::clamp(at.x(), 4.0, std::max(4.0, m_view->width() - 200.0)));
        at.setY(std::clamp(at.y(), 4.0, std::max(4.0, m_view->height() - 26.0)));
        const QRectF box(at, QSizeF(186, 20));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 150));
        p.drawRoundedRect(box, 4, 4);
        p.setPen(Qt::white);
        p.drawText(box, Qt::AlignCenter, tr("Zoom in to edit vertices"));
        return;
    }
    const Pick& hot = editing ? m_pick : m_hover;
    if (shape == Shape::Rect || shape == Shape::Square || shape == Shape::Ellipse) {
        const QRectF b = shape == Shape::Ellipse ? geom::ellipseBox(f.parts[0][0]) : boundsOf(f);
        for (int i = 0; i < (shape == Shape::Square ? 4 : 8); ++i)
            drawHandle(p, toWin(rectHandle(b, i)), (hot.type == Hit::RectCorner || hot.type == Hit::RectEdge) && hot.handle == i);
        return;
    }
    if (shape == Shape::Circle) {
        const int q = circleQuarter(f.parts[0][0]);
        for (int i = 0; i < 4; ++i) drawHandle(p, toWin(f.parts[0][0][i * q]), hot.type == Hit::CircleRadius && hot.handle == i, true);
        return;
    }
    for (int pi = 0; pi < int(f.parts.size()); ++pi)
        for (int ri = 0; ri < int(f.parts[size_t(pi)].size()); ++ri) {
            const QPolygonF& ring = f.parts[size_t(pi)][size_t(ri)];
            for (int k = 0; k < geom::distinctCount(ring); ++k) {
                const QPointF w = toWin(ring[k]);
                if (!window.contains(w)) continue;
                drawHandle(p, w, hot.type == Hit::Vertex && hot.v == geom::VertexRef{pi, ri, k});
            }
        }
    // Where a Shift+drag would insert a vertex.
    if (m_drag == Drag::None && m_hover.type == Hit::Edge) {
        p.setPen(QPen(QColor(0, 0, 0, 200), 1));
        p.setBrush(QColor(255, 255, 255, 160));
        p.drawEllipse(toWin(m_hover.at), 3, 3);
    }
}
