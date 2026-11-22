// The Operations menu: geometry operations on the selected shapes (or a
// layer's). Each is one undo step; the result keeps the first shape's id,
// class, layer and properties and replaces the shapes it was made from
// (except Subtract, which keeps the shapes it subtracts, and Make Inverse,
// which adds a new shape). Locked shapes are left out; area operations
// ignore lines and points.
#pragma once

#include <QRectF>
#include <QString>

#include <vector>

#include "Annotations.h"
#include "Geometry.h"

namespace ops {

enum class Op {
    Merge,        // 2+ areas: their union
    Subtract,     // 2+ areas: the first minus the others
    Intersect,    // 2+ areas: their overlap
    Xor,          // 2+ areas: covered by an odd number of them
    FillHoles,    // areas: inner rings removed
    RemoveSmall,  // areas: holes and pieces below a size removed
    Offset,       // areas: grown (or shrunk, negative) by a distance
    Ring,         // areas: a band from -d to +d around the border
    LineToArea,   // lines: a band of the given width
    Simplify,     // areas and lines: vertices within a tolerance dropped
    Split,        // multipolygons: one shape per polygon
    SplitByLine,  // areas + lines: the areas cut along the lines
    Inverse,      // areas: the slide minus them, as a new shape
    ConvexHull,   // areas: each one's convex hull
};
constexpr Op kAll[] = {Op::Merge,  Op::Subtract,   Op::Intersect, Op::Xor,   Op::FillHoles,   Op::RemoveSmall, Op::Offset,
                       Op::Ring,   Op::LineToArea, Op::Simplify,  Op::Split, Op::SplitByLine, Op::Inverse,     Op::ConvexHull};

// Values from the operation's dialog, in level-0 px.
struct Params {
    double distance = 0;  // Offset (negative shrinks), Ring (each side), LineToArea (total width)
    geom::Join join = geom::Join::Round;
    double minHole = 0, minPiece = 0;  // RemoveSmall: px²
    double tolerance = 0;              // Simplify
    QRectF slide;                      // Inverse: the slide's bounds
};

QString name(Op op);         // menu text
bool needsParams(Op op);     // has a dialog
// Empty if `op` can run on `ids`; otherwise why not, for the menu's tooltip.
QString unavailable(const AnnotationModel& m, const std::vector<FeatureId>& ids, Op op);
// Runs it as one undo step and selects the results. Returns false, with
// *message saying why, when it changes nothing (e.g. no overlap).
bool run(AnnotationModel& m, const std::vector<FeatureId>& ids, Op op, const Params& p, QString* message = nullptr);

}  // namespace ops
