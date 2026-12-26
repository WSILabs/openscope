#include "Geometry.h"

#include <algorithm>
#include <cmath>

#include "Annotations.h"
#include "clipper2/clipper.h"
#include "wsiannotations/geometry.hpp"

namespace geom {

namespace G = wsiannotations::geometry;
static_assert(G::kScale == kScale, "openscope and wsiannotations must use the same grid");

namespace {

// ---- to and from the library's types ----
// The same points either way: the library takes rings open or closed and
// returns them closed, as we do.

G::Ring toLib(const QPolygonF& ring) {
    G::Ring r;
    r.reserve(size_t(ring.size()));
    for (const QPointF& p : ring) r.push_back({p.x(), p.y()});
    return r;
}

G::MultiPolygon toLib(const MultiPolygon& mp) {
    G::MultiPolygon out;
    out.reserve(mp.size());
    for (const Polygon& poly : mp) {
        G::Polygon p;
        p.reserve(poly.size());
        for (const QPolygonF& ring : poly) p.push_back(toLib(ring));
        out.push_back(std::move(p));
    }
    return out;
}

QPolygonF fromLib(const G::Ring& ring) {
    QPolygonF r;
    r.reserve(qsizetype(ring.size()));
    for (const G::Point& p : ring) r.append(QPointF(p.x, p.y));
    return r;
}

MultiPolygon fromLib(const G::MultiPolygon& mp) {
    MultiPolygon out;
    out.reserve(mp.size());
    for (const G::Polygon& poly : mp) {
        Polygon p;
        p.reserve(poly.size());
        for (const G::Ring& ring : poly) p.push_back(fromLib(ring));
        out.push_back(std::move(p));
    }
    return out;
}

G::Join toLib(Join j) {
    switch (j) {
    case Join::Square: return G::Join::Square;
    case Join::Miter: return G::Join::Miter;
    default: return G::Join::Round;
    }
}

// ---- buffer, on Clipper2 directly ----
// The library's buffer reads Clipper2's PolyTree by level, and Clipper2
// sometimes puts grid-sized slivers it fills (wound as outers) at hole
// level, which then come back as holes: WSILabs/wsiannotations#78. Until
// that's fixed, buffer stays ours: Clipper2's flat output, each ring's role
// by its orientation.
namespace C = Clipper2Lib;

C::Path64 toPath(const QPolygonF& ring, bool closed) {
    C::Path64 p;
    qsizetype n = ring.size();
    if (closed && n > 1 && ring.first() == ring.last()) --n;  // Clipper rings are implicitly closed
    p.reserve(size_t(n));
    for (qsizetype i = 0; i < n; ++i)
        p.emplace_back(std::llround(ring[i].x() * kScale), std::llround(ring[i].y() * kScale));
    return p;
}

QPolygonF toRing(const C::Path64& p) {
    QPolygonF r;
    r.reserve(qsizetype(p.size()) + 1);
    for (const C::Point64& q : p) r.append(QPointF(double(q.x) / kScale, double(q.y) / kScale));
    if (!r.isEmpty()) r.append(r.first());
    return r;
}

bool contains(const C::Rect64& outer, const C::Rect64& inner) {
    return outer.left <= inner.left && outer.top <= inner.top && outer.right >= inner.right && outer.bottom >= inner.bottom;
}

// Clipper's flat output (exteriors positive, holes negative, no overlaps)
// as polygons: each hole goes to the smallest exterior around it. (Not
// Clipper's PolyTree: building it takes seconds once a shape has hundreds
// of holes, against milliseconds for the flat paths.) Bounding boxes pick
// the candidates; a point-in-polygon test is needed only when there's more
// than one.
MultiPolygon fromPaths(const C::Paths64& paths) {
    struct Outer {
        size_t path;
        double area;
        C::Rect64 box;
        size_t poly;  // index in the result
    };
    std::vector<Outer> outers;
    std::vector<size_t> holes;
    for (size_t i = 0; i < paths.size(); ++i) {
        if (paths[i].size() < 3) continue;
        const double a = C::Area(paths[i]);
        if (a > 0) outers.push_back({i, a, C::GetBounds(paths[i]), 0});
        else if (a < 0) holes.push_back(i);
    }
    MultiPolygon out;
    out.reserve(outers.size());
    for (Outer& o : outers) {  // in Clipper's order
        o.poly = out.size();
        out.push_back({toRing(paths[o.path])});
    }
    std::vector<const Outer*> bySize;
    for (const Outer& o : outers) bySize.push_back(&o);
    std::sort(bySize.begin(), bySize.end(), [](const Outer* x, const Outer* y) { return x->area < y->area; });
    std::vector<const Outer*> cands;
    for (size_t h : holes) {
        const C::Path64& hole = paths[h];
        const C::Rect64 hb = C::GetBounds(hole);
        cands.clear();
        for (const Outer* o : bySize)
            if (contains(o->box, hb)) cands.push_back(o);
        const Outer* owner = nullptr;
        for (size_t k = 0; k + 1 < cands.size() && !owner; ++k) {
            // A hole vertex not on the exterior's border decides it.
            for (size_t v = 0; v < hole.size() && v < 16; ++v) {
                const C::PointInPolygonResult r = C::PointInPolygon(hole[v], paths[cands[k]->path]);
                if (r == C::PointInPolygonResult::IsOn) continue;
                if (r == C::PointInPolygonResult::IsInside) owner = cands[k];
                break;
            }
        }
        if (!owner && !cands.empty()) owner = cands.back();
        if (owner) out[owner->poly].push_back(toRing(hole));
    }
    return out;
}

C::JoinType joinType(Join j) {
    switch (j) {
    case Join::Square: return C::JoinType::Square;
    case Join::Miter: return C::JoinType::Miter;
    default: return C::JoinType::Round;
    }
}

// Round joins: Clipper's default (0) keeps the arc within 0.2% of the offset
// distance, about 50 segments per full turn at any size.
constexpr double kArcTolerance = 0;

double segDist2(QPointF p, QPointF a, QPointF b) {
    const QPointF d = b - a;
    const double len2 = d.x() * d.x() + d.y() * d.y();
    double t = len2 > 0 ? ((p - a).x() * d.x() + (p - a).y() * d.y()) / len2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    const QPointF q = a + t * d - p;
    return q.x() * q.x() + q.y() * q.y();
}

// Douglas-Peucker on pts[i0..i1] (an open run), marking kept points.
void dpRun(const QPolygonF& pts, int i0, int i1, double tol2, std::vector<char>& keep) {
    std::vector<std::pair<int, int>> stack{{i0, i1}};
    while (!stack.empty()) {
        const auto [a, b] = stack.back();
        stack.pop_back();
        if (b - a < 2) continue;
        double best = -1;
        int at = -1;
        for (int i = a + 1; i < b; ++i) {
            const double d = segDist2(pts[i], pts[a], pts[b]);
            if (d > best) {
                best = d;
                at = i;
            }
        }
        if (best > tol2) {
            keep[at] = 1;
            stack.push_back({a, at});
            stack.push_back({at, b});
        }
    }
}

}  // namespace

MultiPolygon unite(const MultiPolygon& a, const MultiPolygon& b) { return fromLib(G::unite({toLib(a), toLib(b)})); }

MultiPolygon unite(const std::vector<MultiPolygon>& all) {
    std::vector<G::MultiPolygon> in;
    in.reserve(all.size());
    for (const MultiPolygon& mp : all) in.push_back(toLib(mp));
    return fromLib(G::unite(in));
}

MultiPolygon subtract(const MultiPolygon& a, const MultiPolygon& b) { return fromLib(G::difference(toLib(a), toLib(b))); }
MultiPolygon intersect(const MultiPolygon& a, const MultiPolygon& b) { return fromLib(G::intersection(toLib(a), toLib(b))); }
MultiPolygon xorOf(const MultiPolygon& a, const MultiPolygon& b) { return fromLib(G::symmetricDifference(toLib(a), toLib(b))); }
MultiPolygon normalized(const MultiPolygon& a) { return fromLib(G::unite({toLib(a)})); }

MultiPolygon offset(const MultiPolygon& a, double delta, Join join) {
    G::OffsetOptions o;
    o.join = toLib(join);
    return fromLib(G::offset(toLib(a), delta, o));
}

// Round joins get round caps, the others flat ones (ending at the line's
// ends). Ours, not the library's, for now (see above).
MultiPolygon buffer(const QPolygonF& line, double width, Join join) {
    if (line.size() < 2 || width <= 0) return {};
    C::ClipperOffset co(2.0, kArcTolerance);
    co.AddPath(toPath(line, false), joinType(join), join == Join::Round ? C::EndType::Round : C::EndType::Butt);
    C::Paths64 res;
    co.Execute(width / 2 * kScale, res);
    return fromPaths(res);
}

MultiPolygon simplify(const MultiPolygon& a, double tol) { return fromLib(G::simplify(toLib(a), tol)); }

QPolygonF simplifyLine(const QPolygonF& line, double tol) {
    if (line.size() < 3) return line;
    return fromLib(G::simplify(G::Line(toLib(line)), tol));
}

// Not the library's simplify: that one runs on Clipper's grid and tidies the
// result into valid rings, which costs too much for drawing every frame.
// Split at the first point and the point farthest from it, then
// Douglas-Peucker on each half.
QPolygonF simplifyRing(const QPolygonF& closedOrNot, double tol) {
    QPolygonF ring = closedOrNot;
    if (ring.size() > 1 && ring.first() == ring.last()) ring.removeLast();
    const int n = int(ring.size());
    if (tol <= 0 || n < 5) return ring;
    int far = 0;
    double best = -1;
    for (int i = 1; i < n; ++i) {
        const QPointF d = ring[i] - ring[0];
        const double d2 = d.x() * d.x() + d.y() * d.y();
        if (d2 > best) {
            best = d2;
            far = i;
        }
    }
    QPolygonF pts = ring;
    pts.append(ring[0]);  // index n is the start again
    std::vector<char> keep(size_t(n) + 1, 0);
    keep[0] = keep[size_t(far)] = keep[size_t(n)] = 1;
    dpRun(pts, 0, far, tol * tol, keep);
    dpRun(pts, far, n, tol * tol, keep);
    QPolygonF out;
    for (int i = 0; i < n; ++i)
        if (keep[size_t(i)]) out.append(pts[i]);
    return out.size() >= 3 ? out : ring;
}

QPolygonF convexHull(std::vector<QPointF> pts) {
    G::Shape s;
    s.points.reserve(pts.size());
    for (const QPointF& p : pts) s.points.push_back({p.x(), p.y()});
    const G::Ring h = G::convexHull(s);
    // The library gives 1 or 2 points (not closed) for collinear input.
    if (h.size() < 4) return {};
    return fromLib(h);
}

double ringArea(const QPolygonF& ring) { return std::abs(G::ringArea(toLib(ring))); }

double area(const MultiPolygon& a) { return std::max(G::area(toLib(a)), 0.0); }

double length(const QPolygonF& line) { return G::length(toLib(line)); }

double perimeter(const MultiPolygon& a) { return G::perimeter(toLib(a)); }

int vertexCount(const MultiPolygon& a) {
    int n = 0;
    for (const Polygon& poly : a)
        for (const QPolygonF& ring : poly) n += int(ring.size()) - (ring.size() > 1 && ring.first() == ring.last() ? 1 : 0);
    return n;
}

int holeCount(const MultiPolygon& a) {
    int n = 0;
    for (const Polygon& poly : a) n += int(poly.size()) - 1;
    return n;
}

bool isArea(const Feature& f) { return f.kind() == Feature::Kind::Area; }

MultiPolygon fromFeature(const Feature& f) {
    if (!isArea(f)) return {};
    return MultiPolygon(f.parts.begin(), f.parts.end());
}

bool setGeometry(Feature& f, MultiPolygon mp) {
    if (mp.empty()) return false;
    f.geomType = mp.size() == 1 ? QStringLiteral("Polygon") : QStringLiteral("MultiPolygon");
    f.parts.assign(std::make_move_iterator(mp.begin()), std::make_move_iterator(mp.end()));
    return true;
}

bool isClosed(const QPolygonF& ring) { return ring.size() > 1 && ring.first() == ring.last(); }

int distinctCount(const QPolygonF& ring) { return int(ring.size()) - (isClosed(ring) ? 1 : 0); }

static QPolygonF* ringOf(Feature& f, VertexRef v) {
    if (v.part < 0 || v.part >= int(f.parts.size())) return nullptr;
    auto& part = f.parts[size_t(v.part)];
    if (v.ring < 0 || v.ring >= int(part.size())) return nullptr;
    QPolygonF& r = part[size_t(v.ring)];
    return v.index >= 0 && v.index < distinctCount(r) ? &r : nullptr;
}

void moveVertex(Feature& f, VertexRef v, QPointF p) {
    QPolygonF* r = ringOf(f, v);
    if (!r) return;
    const bool closed = isClosed(*r);
    (*r)[v.index] = p;
    if (closed && v.index == 0) r->last() = p;
}

VertexRef insertVertex(Feature& f, VertexRef v, QPointF p) {
    QPolygonF* r = ringOf(f, v);
    if (!r) return {};
    r->insert(v.index + 1, p);
    return {v.part, v.ring, v.index + 1};
}

bool deleteVertex(Feature& f, VertexRef v) {
    QPolygonF* r = ringOf(f, v);
    if (!r) return false;
    const bool closed = isClosed(*r);
    const int n = distinctCount(*r);
    if (f.kind() == Feature::Kind::Area) {
        if (n <= 3) {
            if (v.ring == 0) return false;  // an exterior keeps its triangle
            auto& part = f.parts[size_t(v.part)];
            part.erase(part.begin() + v.ring);  // a hole that small goes
            return true;
        }
    } else if (n <= 2) {
        return false;
    }
    r->remove(v.index);
    if (closed && v.index == 0) r->last() = r->first();
    return true;
}

void transform(Feature& f, const QTransform& t) {
    for (auto& part : f.parts)
        for (QPolygonF& ring : part) ring = t.map(ring);
}


// ---- shapes ----

namespace {
// Circumradius / radius of a kEllipseSegments-gon with the circle's area.
double ellipseScale() {
    constexpr double pi = 3.14159265358979323846;
    const double n = kEllipseSegments;
    return std::sqrt(2 * pi / (n * std::sin(2 * pi / n)));
}
}  // namespace

QPolygonF ellipseRing(QPointF c, double rx, double ry) {
    constexpr double pi = 3.14159265358979323846;
    const double k = ellipseScale();
    QPolygonF ring;
    ring.reserve(kEllipseSegments + 1);
    for (int i = 0; i <= kEllipseSegments; ++i) {
        const double t = 2 * pi * (i % kEllipseSegments) / kEllipseSegments;
        ring.append(c + QPointF(std::cos(t) * rx * k, std::sin(t) * ry * k));
    }
    return ring;
}

QRectF ellipseBox(const QPolygonF& ring) {
    const QRectF b = ring.boundingRect();
    const double k = ellipseScale();
    const QSizeF sz(b.width() / k, b.height() / k);
    return QRectF(b.center() - QPointF(sz.width() / 2, sz.height() / 2), sz);
}

QPolygonF rectRing(const QRectF& r) { return {r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft(), r.topLeft()}; }

void dropShapeHints(QJsonObject& props) {
    props.remove(QStringLiteral("radius"));
    props.remove(QStringLiteral("shape"));
}

}  // namespace geom
