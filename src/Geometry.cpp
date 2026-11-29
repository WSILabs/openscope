#include "Geometry.h"

#include <algorithm>
#include <cmath>

#include "Annotations.h"
#include "clipper2/clipper.h"

namespace geom {

namespace C = Clipper2Lib;

namespace {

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

// Each polygon read even-odd on its own (so ring orientation doesn't
// matter), giving consistently oriented paths: exteriors positive, holes
// negative. The result is meant for NonZero, which then unions overlapping
// polygons and keeps holes open.
C::Paths64 toPaths(const MultiPolygon& mp) {
    C::Paths64 all;
    for (const Polygon& poly : mp) {
        C::Paths64 rings;
        for (const QPolygonF& ring : poly)
            if (ring.size() >= 3) rings.push_back(toPath(ring, true));
        if (rings.empty()) continue;
        C::Paths64 norm = C::Union(rings, C::FillRule::EvenOdd);
        all.insert(all.end(), std::make_move_iterator(norm.begin()), std::make_move_iterator(norm.end()));
    }
    return all;
}

// Outer paths at this node's children; their children are holes, whose
// children are islands inside the holes (outers again).
void collect(const C::PolyPath64& node, MultiPolygon* out) {
    for (const auto& outer : node) {
        Polygon poly{toRing(outer->Polygon())};
        for (const auto& hole : *outer) {
            poly.push_back(toRing(hole->Polygon()));
            collect(*hole, out);
        }
        out->push_back(std::move(poly));
    }
}

MultiPolygon fromTree(const C::PolyTree64& tree) {
    MultiPolygon out;
    collect(tree, &out);
    return out;
}

MultiPolygon boolean(C::ClipType ct, const MultiPolygon& a, const MultiPolygon& b) {
    C::Clipper64 c;
    c.AddSubject(toPaths(a));
    c.AddClip(toPaths(b));
    C::PolyTree64 tree;
    c.Execute(ct, C::FillRule::NonZero, tree);
    return fromTree(tree);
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


}  // namespace

MultiPolygon unite(const MultiPolygon& a, const MultiPolygon& b) { return boolean(C::ClipType::Union, a, b); }

MultiPolygon unite(const std::vector<MultiPolygon>& all) {
    C::Paths64 paths;
    for (const MultiPolygon& mp : all) {
        C::Paths64 p = toPaths(mp);
        paths.insert(paths.end(), std::make_move_iterator(p.begin()), std::make_move_iterator(p.end()));
    }
    C::Clipper64 c;
    c.AddSubject(paths);
    C::PolyTree64 tree;
    c.Execute(C::ClipType::Union, C::FillRule::NonZero, tree);
    return fromTree(tree);
}

MultiPolygon subtract(const MultiPolygon& a, const MultiPolygon& b) { return boolean(C::ClipType::Difference, a, b); }
MultiPolygon intersect(const MultiPolygon& a, const MultiPolygon& b) { return boolean(C::ClipType::Intersection, a, b); }
MultiPolygon xorOf(const MultiPolygon& a, const MultiPolygon& b) { return boolean(C::ClipType::Xor, a, b); }
MultiPolygon normalized(const MultiPolygon& a) { return unite(std::vector<MultiPolygon>{a}); }

MultiPolygon offset(const MultiPolygon& a, double delta, Join join) {
    // Union first, so overlapping polygons grow as one shape.
    C::Paths64 paths = C::Union(toPaths(a), C::FillRule::NonZero);
    if (delta == 0) return normalized(a);
    C::ClipperOffset co(2.0, kArcTolerance);
    co.AddPaths(paths, joinType(join), C::EndType::Polygon);
    C::PolyTree64 tree;
    co.Execute(delta * kScale, tree);
    return fromTree(tree);
}

MultiPolygon buffer(const QPolygonF& line, double width, Join join) {
    if (line.size() < 2 || width <= 0) return {};
    C::ClipperOffset co(2.0, kArcTolerance);
    co.AddPath(toPath(line, false), joinType(join), join == Join::Round ? C::EndType::Round : C::EndType::Butt);
    C::PolyTree64 tree;
    co.Execute(width / 2 * kScale, tree);
    return fromTree(tree);
}

MultiPolygon simplify(const MultiPolygon& a, double tol) {
    C::Paths64 paths = C::Union(toPaths(a), C::FillRule::NonZero);
    paths = C::SimplifyPaths(paths, tol * kScale, true);
    // Simplifying rings independently can make them cross; tidy up.
    C::Clipper64 c;
    c.AddSubject(paths);
    C::PolyTree64 tree;
    c.Execute(C::ClipType::Union, C::FillRule::NonZero, tree);
    return fromTree(tree);
}

QPolygonF simplifyLine(const QPolygonF& line, double tol) {
    if (line.size() < 3) return line;
    const C::Path64 path = C::SimplifyPath(toPath(line, false), tol * kScale, false);
    QPolygonF out;
    out.reserve(qsizetype(path.size()));
    for (const C::Point64& q : path) out.append(QPointF(double(q.x) / kScale, double(q.y) / kScale));
    return out.size() >= 2 ? out : line;
}

QPolygonF convexHull(std::vector<QPointF> pts) {
    // Andrew's monotone chain.
    std::sort(pts.begin(), pts.end(), [](QPointF a, QPointF b) { return a.x() < b.x() || (a.x() == b.x() && a.y() < b.y()); });
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
    if (pts.size() < 3) return {};
    auto cross = [](QPointF o, QPointF a, QPointF b) { return (a.x() - o.x()) * (b.y() - o.y()) - (a.y() - o.y()) * (b.x() - o.x()); };
    std::vector<QPointF> h(2 * pts.size());
    size_t k = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
        h[k++] = pts[i];
    }
    for (size_t i = pts.size() - 1, t = k + 1; i-- > 0;) {
        while (k >= t && cross(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
        h[k++] = pts[i];
    }
    h.resize(k);  // the last point repeats the first: a closed ring
    if (h.size() < 4) return {};
    return QPolygonF(h.begin(), h.end());
}

double ringArea(const QPolygonF& ring) {
    double s = 0;
    const qsizetype n = ring.size();
    for (qsizetype i = 0; i < n; ++i) {
        const QPointF& p = ring[i];
        const QPointF& q = ring[(i + 1) % n];
        s += p.x() * q.y() - q.x() * p.y();
    }
    return std::abs(s) / 2;
}

double area(const MultiPolygon& a) {
    double s = 0;
    for (const Polygon& poly : a)
        for (size_t i = 0; i < poly.size(); ++i) s += i == 0 ? ringArea(poly[i]) : -ringArea(poly[i]);
    return std::max(s, 0.0);
}

double length(const QPolygonF& line) {
    double s = 0;
    for (qsizetype i = 1; i < line.size(); ++i) s += std::hypot(line[i].x() - line[i - 1].x(), line[i].y() - line[i - 1].y());
    return s;
}

double perimeter(const MultiPolygon& a) {
    double s = 0;
    for (const Polygon& poly : a)
        for (const QPolygonF& ring : poly) {
            s += length(ring);
            if (ring.size() > 1 && ring.first() != ring.last()) s += std::hypot(ring.first().x() - ring.last().x(), ring.first().y() - ring.last().y());
        }
    return s;
}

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
