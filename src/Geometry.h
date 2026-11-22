// Polygon geometry on Clipper2: boolean operations (with holes), offsetting,
// simplification and measurements, in level-0 px.
//
// A MultiPolygon is the same shape as Feature::parts for an area feature: a
// list of polygons, each an exterior ring followed by its holes. Rings are
// closed (first point repeated last), as in GeoJSON. Input ring orientation
// doesn't matter; each polygon is read even-odd (as it's painted), and
// overlapping polygons of one MultiPolygon are unioned.
//
// Clipper works on integers: coordinates are scaled by kScale (1/256 px
// resolution), so results are exact to well below a screen pixel at any
// zoom we allow (kMaxScale 2).
#pragma once

#include <QPolygonF>
#include <QRectF>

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

}  // namespace geom
