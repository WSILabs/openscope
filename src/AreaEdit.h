// Editing area shapes with drawn shapes and brush strokes:
//  - the drawing tools' add / subtract / clip operations (Shift adds to the
//    selected shape, Alt subtracts, Ctrl+Shift clips the new shape to the
//    selection),
//  - the freehand pen's partial redraw of a selected shape's border,
//  - brush, eraser and nudge strokes, applied live and undone as one step.
#pragma once

#include <QElapsedTimer>
#include <QPolygonF>
#include <QString>

#include <vector>

#include "Annotations.h"
#include "Geometry.h"

namespace areaedit {

enum class Op { New, Union, Subtract, Clip };

// The selected shape that Union and the brush add to: the most recently
// selected editable area shape, or 0.
FeatureId unionTarget(const AnnotationModel& m);
// What a subtraction cuts: the editable selected area shapes or, with none,
// the unlocked area shapes of the active layer whose bounds meet `bounds`.
std::vector<FeatureId> subtractTargets(AnnotationModel& m, const QRectF& bounds);

// Applies a drawn area, as one undo step:
//   New       adds `proto` with the shape and selects it,
//   Union     adds the shape to unionTarget() (New if there's none),
//   Subtract  cuts it from subtractTargets(), removing shapes it empties,
//   Clip      adds the part of it inside the selected area shapes.
// Returns false if nothing changed.
bool apply(AnnotationModel& m, Op op, const geom::MultiPolygon& shape, Feature proto, const QString& text);

// The pen's partial redraw: replaces the stretch of f's border between the
// two ends of `stroke`, which must both lie within `tol` (level-0 px) of the
// same ring. Of the two outlines that could result it keeps the larger.
// Returns false (f untouched) if the ends aren't near one ring.
bool redrawBorder(Feature& f, const QPolygonF& stroke, double tol);

// A filled circle, as many segments as Clipper's round joins use.
geom::MultiPolygon disc(QPointF c, double r);

}  // namespace areaedit

// One brush, eraser or nudge stroke. The circle's sweep is applied to the
// shapes as the mouse moves; the edits are one undo step.
//   Paint  adds the sweep to unionTarget(), or makes a new shape of it.
//   Erase  cuts it from subtractTargets() (with no selection, those under
//          the stroke as it goes), removing shapes it empties.
//   Nudge  pushes the border of the selected shape: starting inside, the
//          sweep is added (the border moves out); starting outside, it's
//          cut away (the border moves in). Never makes a new shape.
class BrushStroke {
public:
    enum class Kind { Paint, Erase, Nudge };
    explicit BrushStroke(AnnotationModel* m) : m_model(m) {}

    // `radius`: level-0 px. Returns false if the stroke can't do anything
    // (a nudge with no selected area shape).
    bool begin(Kind kind, QPointF at, double radius, const Feature& proto);
    void extend(QPointF at);
    // The sweep is simplified by `tol` level-0 px first.
    void finish(double tol);
    void cancel();  // puts everything back
    bool active() const { return m_active; }
    Kind kind() const { return m_kind; }
    bool pushesOut() const { return m_out; }

private:
    struct Target {
        FeatureId id;
        Feature orig, work;
        bool changed = false, empty = false;
    };
    void addTarget(FeatureId id);
    void update(double tol, bool final);
    void commit(bool final);

    AnnotationModel* m_model;
    bool m_active = false;
    Kind m_kind = Kind::Paint;
    double m_radius = 0;
    QPointF m_last;
    bool m_under = false;  // erase: whatever's under the stroke
    bool m_out = true;     // nudge direction
    geom::MultiPolygon m_swept;
    std::vector<Target> m_targets;
    Feature m_new;           // paint with no target: the new shape
    FeatureId m_newId = 0;
    bool m_hasNew = false;
    bool m_macro = false;
    int m_key = 0;
    QString m_text;
    QElapsedTimer m_clock;
};
