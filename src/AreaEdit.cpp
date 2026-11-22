#include "AreaEdit.h"

#include <QCoreApplication>
#include <QLineF>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

constexpr double kPi = 3.14159265358979323846;
// Less than this many level-0 px² of change: the shape is left alone.
constexpr double kNoChange = 1e-3;

QString tr(const char* s) { return QCoreApplication::translate("BrushStroke", s); }

QRectF boundsOf(const geom::MultiPolygon& mp) {
    QRectF r;
    for (const geom::Polygon& poly : mp)
        if (!poly.empty()) r = r.isNull() ? poly[0].boundingRect() : r.united(poly[0].boundingRect());
    return r;
}

std::vector<FeatureId> editableAreas(const AnnotationModel& m) {
    std::vector<FeatureId> out;
    for (FeatureId id : m.editableSelection())
        if (const Feature* f = m.feature(id); f && geom::isArea(*f)) out.push_back(id);
    return out;
}

double segDist(QPointF p, QPointF a, QPointF b, double* t, QPointF* at) {
    const QPointF d = b - a;
    const double len2 = d.x() * d.x() + d.y() * d.y();
    *t = len2 > 0 ? std::clamp(((p.x() - a.x()) * d.x() + (p.y() - a.y()) * d.y()) / len2, 0.0, 1.0) : 0;
    *at = a + *t * d;
    return QLineF(p, *at).length();
}

int nextStrokeKey() {
    static int key = 50000;
    return ++key;
}

}  // namespace

namespace areaedit {

FeatureId unionTarget(const AnnotationModel& m) {
    const std::vector<FeatureId> ids = editableAreas(m);
    return ids.empty() ? 0 : ids.back();
}

std::vector<FeatureId> subtractTargets(AnnotationModel& m, const QRectF& bounds) {
    std::vector<FeatureId> out = editableAreas(m);
    if (!out.empty()) return out;
    const LayerId layer = m.activeLayer();
    for (FeatureId id : m.visibleIn(bounds)) {
        const Feature& f = *m.feature(id);
        if (f.layer == layer && !m.isLocked(id) && geom::isArea(f)) out.push_back(id);
    }
    return out;
}

geom::MultiPolygon disc(QPointF c, double r) {
    // Clipper's round joins: within 0.2% of the radius, about 50 segments.
    const int n = std::max(8, int(std::ceil(kPi / std::acos(1 - 0.002))));
    QPolygonF ring;
    ring.reserve(n + 1);
    for (int i = 0; i < n; ++i) ring.append(c + r * QPointF(std::cos(2 * kPi * i / n), std::sin(2 * kPi * i / n)));
    ring.append(ring.first());
    return {{ring}};
}

bool apply(AnnotationModel& m, Op op, const geom::MultiPolygon& drawn, Feature proto, const QString& text) {
    const geom::MultiPolygon shape = geom::normalized(drawn);
    if (shape.empty() || geom::area(shape) < kNoChange) return false;
    switch (op) {
    case Op::New:
        if (!geom::setGeometry(proto, shape)) return false;
        m.setSelected(m.add(std::move(proto), text));
        return true;
    case Op::Union: {
        const FeatureId t = unionTarget(m);
        if (!t) return apply(m, Op::New, shape, std::move(proto), text);
        Feature f = *m.feature(t);
        geom::setGeometry(f, geom::unite(geom::fromFeature(f), shape));
        f.properties.remove(QStringLiteral("radius"));
        m.modify(t, std::move(f), text);
        return true;
    }
    case Op::Clip: {
        std::vector<geom::MultiPolygon> masks;
        for (FeatureId id : m.selection())
            if (const Feature* f = m.feature(id); f && geom::isArea(*f)) masks.push_back(geom::fromFeature(*f));
        if (masks.empty()) return apply(m, Op::New, shape, std::move(proto), text);
        return apply(m, Op::New, geom::intersect(shape, geom::unite(masks)), std::move(proto), text);
    }
    case Op::Subtract: {
        const QRectF b = boundsOf(shape);
        std::vector<std::pair<FeatureId, Feature>> edits;
        std::vector<FeatureId> gone;
        for (FeatureId id : subtractTargets(m, b)) {
            Feature f = *m.feature(id);
            if (!f.bounds.intersects(b)) continue;
            const geom::MultiPolygon mp = geom::fromFeature(f);
            if (geom::area(geom::intersect(mp, shape)) < kNoChange) continue;
            geom::MultiPolygon res = geom::subtract(mp, shape);
            if (res.empty() || geom::area(res) < kNoChange) {
                gone.push_back(id);
                continue;
            }
            geom::setGeometry(f, std::move(res));
            f.properties.remove(QStringLiteral("radius"));
            edits.emplace_back(id, std::move(f));
        }
        if (edits.empty() && gone.empty()) return false;
        QUndoStack* undo = m.undoStack();
        undo->beginMacro(text);
        if (!edits.empty()) m.modify(std::move(edits), text);
        if (!gone.empty()) m.remove(gone, text);
        undo->endMacro();
        return true;
    }
    }
    return false;
}

bool redrawBorder(Feature& f, const QPolygonF& stroke, double tol) {
    if (!geom::isArea(f) || stroke.size() < 2) return false;
    struct Near {
        int seg = -1;
        double t = 0, d = std::numeric_limits<double>::infinity();
        QPointF at;
    };
    auto nearest = [](const QPolygonF& ring, int n, QPointF p) {
        Near best;
        for (int k = 0; k < n; ++k) {
            double t;
            QPointF at;
            const double d = segDist(p, ring[k], ring[(k + 1) % n], &t, &at);
            if (d < best.d) best = {k, t, d, at};
        }
        return best;
    };
    int bp = -1, br = -1;
    Near s, e;
    double bestSum = std::numeric_limits<double>::infinity();
    for (int pi = 0; pi < int(f.parts.size()); ++pi)
        for (int ri = 0; ri < int(f.parts[size_t(pi)].size()); ++ri) {
            const QPolygonF& ring = f.parts[size_t(pi)][size_t(ri)];
            const int n = geom::distinctCount(ring);
            if (n < 3) continue;
            const Near a = nearest(ring, n, stroke.first()), b = nearest(ring, n, stroke.last());
            if (a.d <= tol && b.d <= tol && a.d + b.d < bestSum) {
                bestSum = a.d + b.d;
                bp = pi;
                br = ri;
                s = a;
                e = b;
            }
        }
    if (bp < 0) return false;

    const QPolygonF& ring = f.parts[size_t(bp)][size_t(br)];
    const int n = geom::distinctCount(ring);
    auto mod = [n](int x) { return ((x % n) + n) % n; };
    // The stroke runs S -> E; the outline closes along the ring from E back
    // to S, one way round or the other.
    auto candidate = [&](bool forward) {
        QPolygonF out;
        out.append(s.at);
        for (const QPointF& q : stroke) out.append(q);
        out.append(e.at);
        if (forward) {
            int count = mod(s.seg - e.seg);
            if (count == 0 && e.t > s.t) count = n;
            for (int i = 1; i <= count; ++i) out.append(ring[mod(e.seg + i)]);
        } else {
            int count = mod(e.seg - s.seg);
            if (count == 0 && s.t > e.t) count = n;
            for (int i = 0; i < count; ++i) out.append(ring[mod(e.seg - i)]);
        }
        out.append(out.first());
        return out;
    };
    const QPolygonF a = candidate(true), b = candidate(false);
    Feature g = f;
    g.parts[size_t(bp)][size_t(br)] = geom::ringArea(a) >= geom::ringArea(b) ? a : b;
    if (!geom::setGeometry(g, geom::normalized(geom::fromFeature(g)))) return false;
    g.properties.remove(QStringLiteral("radius"));
    f = std::move(g);
    return true;
}

}  // namespace areaedit

// ---- BrushStroke ------------------------------------------------------------

void BrushStroke::addTarget(FeatureId id) {
    for (const Target& t : m_targets)
        if (t.id == id) return;
    if (const Feature* f = m_model->feature(id)) m_targets.push_back({id, *f, *f});
}

bool BrushStroke::begin(Kind kind, QPointF at, double radius, const Feature& proto) {
    if (m_active) cancel();
    m_kind = kind;
    m_radius = radius;
    m_last = at;
    m_targets.clear();
    m_hasNew = false;
    m_newId = 0;
    m_under = false;
    m_out = kind != Kind::Erase;
    m_macro = false;
    m_key = nextStrokeKey();
    m_clock.invalidate();
    m_swept = areaedit::disc(at, radius);
    switch (kind) {
    case Kind::Paint:
        m_text = tr("Brush");
        if (const FeatureId t = areaedit::unionTarget(*m_model)) {
            addTarget(t);
        } else {
            m_new = proto;
            m_hasNew = true;
        }
        break;
    case Kind::Erase:
        m_text = tr("Erase");
        for (FeatureId id : editableAreas(*m_model)) addTarget(id);
        if (m_targets.empty()) {
            m_under = true;
            for (FeatureId id : areaedit::subtractTargets(*m_model, boundsOf(m_swept))) addTarget(id);
        }
        break;
    case Kind::Nudge: {
        m_text = tr("Nudge border");
        const std::vector<FeatureId> ids = editableAreas(*m_model);
        if (ids.empty()) return false;
        // Starting inside a selected shape pushes its border out; otherwise
        // the nearest one's is pushed in.
        FeatureId pick = 0;
        for (auto it = ids.rbegin(); it != ids.rend() && !pick; ++it)
            if (hitsFeature(*m_model->feature(*it), at, 0)) pick = *it;
        m_out = pick != 0;
        if (!pick) {
            double best = std::numeric_limits<double>::infinity();
            for (FeatureId id : ids) {
                const QRectF& b = m_model->feature(id)->bounds;
                const double dx = std::max({b.left() - at.x(), 0.0, at.x() - b.right()});
                const double dy = std::max({b.top() - at.y(), 0.0, at.y() - b.bottom()});
                if (std::hypot(dx, dy) < best) {
                    best = std::hypot(dx, dy);
                    pick = id;
                }
            }
        }
        addTarget(pick);
        break;
    }
    }
    m_active = true;
    update(0, false);
    return true;
}

void BrushStroke::extend(QPointF at) {
    if (!m_active || QLineF(m_last, at).length() < m_radius * 0.05) return;
    const geom::MultiPolygon seg = geom::buffer(QPolygonF{m_last, at}, 2 * m_radius);
    m_swept = geom::unite(m_swept, seg);
    m_last = at;
    if (m_under)
        for (FeatureId id : areaedit::subtractTargets(*m_model, boundsOf(seg))) addTarget(id);
    update(0, false);
}

void BrushStroke::update(double tol, bool final) {
    const geom::MultiPolygon sw = tol > 0 ? geom::simplify(m_swept, tol) : m_swept;
    const QRectF sb = boundsOf(sw);
    const bool adds = m_kind == Kind::Paint || (m_kind == Kind::Nudge && m_out);
    for (Target& t : m_targets) {
        if (!adds && !t.orig.bounds.intersects(sb)) continue;
        const geom::MultiPolygon orig = geom::fromFeature(t.orig);
        // The sweep doesn't get past the border: leave the shape alone.
        const double reach = adds ? geom::area(geom::subtract(sw, orig)) : geom::area(geom::intersect(sw, orig));
        if (reach < kNoChange) {
            t.work = t.orig;
            continue;
        }
        geom::MultiPolygon res = adds ? geom::unite(orig, sw) : geom::subtract(orig, sw);
        t.changed = true;
        t.empty = res.empty() || geom::area(res) < kNoChange;
        if (t.empty) continue;
        t.work = t.orig;
        geom::setGeometry(t.work, std::move(res));
        t.work.properties.remove(QStringLiteral("radius"));
    }
    if (m_hasNew) geom::setGeometry(m_new, sw);
    commit(final);
}

void BrushStroke::commit(bool final) {
    if (!final && m_clock.isValid() && m_clock.elapsed() < 30) return;
    std::vector<std::pair<FeatureId, Feature>> edits;
    std::vector<FeatureId> gone;
    for (const Target& t : m_targets) {
        if (!t.changed) continue;
        if (!t.empty) edits.emplace_back(t.id, t.work);
        else if (final) gone.push_back(t.id);
    }
    if (edits.empty() && gone.empty() && !m_hasNew) return;
    if (!m_macro) {
        m_model->undoStack()->beginMacro(m_text);
        m_macro = true;
    }
    if (m_hasNew) {
        if (!m_newId) {
            m_newId = m_model->add(m_new, m_text);
            m_model->setSelected(m_newId);
        } else {
            m_model->modify(m_newId, m_new, m_text, m_key);
        }
    }
    if (!edits.empty()) m_model->modify(std::move(edits), m_text, m_key);
    if (!gone.empty()) m_model->remove(gone, m_text);
    m_clock.restart();
}

void BrushStroke::finish(double tol) {
    if (!m_active) return;
    update(tol, true);
    if (m_macro) m_model->undoStack()->endMacro();
    m_active = false;
    m_targets.clear();
    m_swept.clear();
}

void BrushStroke::cancel() {
    if (!m_active) return;
    if (m_macro) {
        m_model->undoStack()->endMacro();
        m_model->undoStack()->undo();
    }
    m_active = false;
    m_targets.clear();
    m_swept.clear();
}
