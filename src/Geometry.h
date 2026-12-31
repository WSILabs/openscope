// Polygon geometry: boolean operations (with holes), offsetting,
// simplification and measurements, in level-0 px. The operations are
// wsiannotations' (wsiannotations/geometry.hpp, on Clipper2), the ones its
// spec's geometry fixtures test; this keeps openscope's Qt types and adds
// what's ours (shapes, vertex edits).
//
// Results are valid (OGC): a ring that would touch itself at a vertex is
// split there into simple rings, so a figure eight is two polygons and an
// inward loop is a hole. The area is the same.
//
// A MultiPolygon is the same shape as Feature::parts for an area feature: a
// list of polygons, each an exterior ring followed by its holes. Rings are
// closed (first point repeated last), as in GeoJSON. Input ring orientation
// doesn't matter; each polygon is read even-odd (as it's painted), and
// overlapping polygons of one MultiPolygon are unioned.
//
// Clipper works on integers: coordinates are scaled by kScale (1/256 px
// resolution), so results are exact to well below a screen pixel at any
// zoom we allow (kMaxScale 2). The library uses the same grid.
#pragma once

#include <QJsonObject>
#include <QPolygonF>
#include <QRectF>
#include <QTransform>

#include <vector>

struct Feature;

namespace geom {

using Polygon = std::vector<QPolygonF>;       // exterior, then holes
using MultiPolygon = std::vector<Polygon>;

constexpr double kScale = 256;

enum class Join { Round, Square, Miter };

MultiPolygon unite(const MultiPolygon& a, const MultiPolygon& b);
MultiPolygon unite(const std::vector<MultiPolygon>& all);
MultiPolygon subtract(const MultiPolygon& a, const MultiPolygon& b);
MultiPolygon intersect(const MultiPolygon& a, const MultiPolygon& b);
MultiPolygon xorOf(const MultiPolygon& a, const MultiPolygon& b);
// The input cleaned up: overlaps merged, self-intersections resolved,
// degenerate rings dropped.
MultiPolygon normalized(const MultiPolygon& a);

// Grows (delta > 0) or shrinks (delta < 0) by delta level-0 px.
MultiPolygon offset(const MultiPolygon& a, double delta, Join join = Join::Round);
// An open polyline widened to a band of the given total width.
MultiPolygon buffer(const QPolygonF& line, double width, Join join = Join::Round);
// Drops vertices within tol level-0 px of the simplified outline.
MultiPolygon simplify(const MultiPolygon& a, double tol);
// The same for an open polyline; its ends stay.
QPolygonF simplifyLine(const QPolygonF& line, double tol);
// One closed ring by Douglas-Peucker, without Clipper: fast, but the result
// may touch or cross itself or other rings (fine for drawing; normalize
// before using it as a shape). The ring may or may not repeat its first
// point; the result doesn't. Unchanged if it would drop below 3 points.
QPolygonF simplifyRing(const QPolygonF& ring, double tol);
// The convex hull of the points, as a closed ring (empty for fewer than
// three points not all on a line).
QPolygonF convexHull(std::vector<QPointF> pts);

// Holes subtracted. Absolute values: orientation doesn't matter.
double area(const MultiPolygon& a);
double ringArea(const QPolygonF& ring);
// Sum of all ring lengths (exteriors and holes).
double perimeter(const MultiPolygon& a);
// Length of an open polyline.
double length(const QPolygonF& line);
int vertexCount(const MultiPolygon& a);  // closing points not counted
int holeCount(const MultiPolygon& a);

// Feature <-> MultiPolygon, for area features (Polygon / MultiPolygon).
bool isArea(const Feature& f);
MultiPolygon fromFeature(const Feature& f);
// Sets the geometry; geomType becomes Polygon for one polygon, else
// MultiPolygon. Returns false (and leaves f alone) if `mp` is empty.
bool setGeometry(Feature& f, MultiPolygon mp);

// ---- vertex edits, any geometry type ----
// A vertex (or, for insertVertex, the segment starting at `index`) of
// f.parts[part][ring]. Closed rings (first point repeated last) keep their
// closing point in step.
struct VertexRef {
    int part = -1, ring = -1, index = -1;
    bool valid() const { return part >= 0; }
    bool operator==(const VertexRef& o) const { return part == o.part && ring == o.ring && index == o.index; }
};
bool isClosed(const QPolygonF& ring);
int distinctCount(const QPolygonF& ring);  // vertices, not counting the closing point
void moveVertex(Feature& f, VertexRef v, QPointF p);
// Inserts p after vertex v.index; returns the new vertex.
VertexRef insertVertex(Feature& f, VertexRef v, QPointF p);
// Removes a vertex. A hole down to two vertices goes entirely; an exterior
// ring keeps at least 3, a line at least 2. Returns false if nothing changed.
bool deleteVertex(Feature& f, VertexRef v);
void transform(Feature& f, const QTransform& t);

// ---- shapes ----
// Circles and ellipses are axis-aligned rings of kEllipseSegments points,
// from angle 0 (east, then south), closed. They're scaled out a little so
// the polygon's area is exactly pi * rx * ry: an inscribed polygon falls
// short (0.6% for the 32 points circles used to have).
constexpr int kEllipseSegments = 128;
QPolygonF ellipseRing(QPointF c, double rx, double ry);
// The box of the ellipse an ellipseRing stands for (center +- rx, ry).
QRectF ellipseBox(const QPolygonF& ring);
QPolygonF rectRing(const QRectF& r);
// Shape hints: "radius" marks a circle; "shape" is "square" or "ellipse";
// "angle" (spec 1.1) says how far an ellipse, rectangle or square is turned.
// They're checked against the geometry when read, and dropped when an edit
// makes the shape a plain polygon.
void dropShapeHints(QJsonObject& props);


}  // namespace geom
