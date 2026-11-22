// Annotation rendering (QPainter) and the interactive tools, which follow
// wsi-viewer's: point, line, arrow, polygon, rectangle, circle, freehand,
// plus select (click a feature, Ctrl+click to add or remove one, Shift+drag
// for a rubber band; Delete removes the selection) and box and lasso select
// (whole shapes, or vertices in vertex mode; Shift adds, Alt takes away).
// The area tools (polygon, rectangle, circle, freehand) each have a
// subtract version; Shift adds to the selected shape, Alt subtracts (the
// subtract version's default and Alt swap), Ctrl+Shift clips to the
// selection. The brush, eraser and nudge tools paint with a circle sized in
// screen px (Alt+wheel).
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointF>
#include <QPolygonF>

#include "AreaEdit.h"
#include "Annotations.h"
#include "SelectEdit.h"
#include "SlideView.h"

class QPainter;

// Paints the visible features intersecting `slideRect` (level-0 px) into a
// painter whose logical origin is slideRect's top-left at `scale` logical px
// per level-0 px. Stroke widths and markers are in logical px.
void paintAnnotations(QPainter& p, const AnnotationModel& m, const QRectF& slideRect, double scale);

class AnnotationTool : public QObject, public ViewTool {
    Q_OBJECT
public:
    enum Mode { Select, BoxSelect, LassoSelect, Point, Line, Arrow, Polygon, Rectangle, Circle, Freehand, Brush, Eraser, Nudge };
    AnnotationTool(SlideView* view, AnnotationModel* model);

    Mode mode() const { return m_mode; }
    void setMode(Mode m);
    // Select-mode editing: handles, move, transform, clipboard.
    SelectEditor* editor() { return &m_edit; }
    // Box and lasso select pick vertices instead of whole shapes.
    bool vertexMode() const { return m_vertexMode; }
    void setVertexMode(bool on) { m_vertexMode = on; }
    // The area tools' subtract versions.
    bool subtract() const { return m_subtract; }
    void setSubtract(bool on) { m_subtract = on; }
    // Brush diameter, screen px.
    double brushSize() const { return m_brushPx; }
    void setBrushSize(double px);

    bool mousePress(QMouseEvent* e) override;
    bool mouseMove(QMouseEvent* e) override;
    bool mouseRelease(QMouseEvent* e) override;
    bool mouseDoubleClick(QMouseEvent* e) override;
    bool keyPress(QKeyEvent* e) override;
    void paintPreview(QPainter& p) override;
    QRect previewRect() const override;
    bool wheel(QWheelEvent* e) override;
    void leave() override;

signals:
    void brushSizeChanged(double px);

private:
    void cancel();
    void finishPolygon();
    bool isAreaSelect() const { return m_mode == BoxSelect || m_mode == LassoSelect; }
    void finishAreaSelect(QMouseEvent* e);
    void commit(const QString& tool, const QString& geomType, std::vector<QPolygonF> rings, const QString& name, QJsonObject extra = {});
    // A finished area shape, with the operation its modifiers ask for.
    areaedit::Op areaOp(Qt::KeyboardModifiers mods) const;
    bool isAreaTool() const { return m_mode == Polygon || m_mode == Rectangle || m_mode == Circle || m_mode == Freehand; }
    void finishArea(const QString& tool, QPolygonF ring, const QString& name, QJsonObject extra, Qt::KeyboardModifiers mods);
    bool isBrush() const { return m_mode == Brush || m_mode == Eraser || m_mode == Nudge; }
    bool erasing(Qt::KeyboardModifiers mods) const { return (m_mode == Eraser) != bool(mods & Qt::AltModifier); }
    void flash(const QString& text);  // a short note by the cursor
    QPointF toWin(QPointF slide) const;
    double scale() const { return m_view->viewport().scale; }

    SlideView* m_view;
    AnnotationModel* m_model;
    Mode m_mode = Select;
    bool m_drawing = false;
    bool m_banding = false;  // select: Shift+drag rubber band from m_pressWin
    QPointF m_bandEnd;       // window px
    bool m_lassoing = false;
    QPolygonF m_lasso;       // window px
    bool m_vertexMode = false;
    bool m_subtract = false;
    Qt::KeyboardModifiers m_startMods;  // when the shape was started

    double m_brushPx = 40;
    BrushStroke m_stroke;
    QPointF m_cursorWin{-1, -1};  // brush outline; outside = hidden
    QString m_note;
    QElapsedTimer m_noteClock;

    QPolygonF m_pts;       // level-0 px
    QPointF m_hover;       // level-0 px
    QPointF m_pressWin;    // window px (select: click vs drag)
    QRect m_lastPreview;
    SelectEditor m_edit;

};
