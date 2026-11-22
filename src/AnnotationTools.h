// Annotation rendering (QPainter) and the interactive tools, which follow
// wsi-viewer's: point, line, arrow, polygon, rectangle, circle, freehand,
// plus select (click a feature, Ctrl+click to add or remove one, Shift+drag
// for a rubber band; Delete removes the selection).
#pragma once

#include <QObject>
#include <QPointF>
#include <QPolygonF>

#include "Annotations.h"
#include "SlideView.h"

class QPainter;

// Paints the visible features intersecting `slideRect` (level-0 px) into a
// painter whose logical origin is slideRect's top-left at `scale` logical px
// per level-0 px. Stroke widths and markers are in logical px.
void paintAnnotations(QPainter& p, const AnnotationModel& m, const QRectF& slideRect, double scale);

class AnnotationTool : public QObject, public ViewTool {
    Q_OBJECT
public:
    enum Mode { Select, Point, Line, Arrow, Polygon, Rectangle, Circle, Freehand };
    AnnotationTool(SlideView* view, AnnotationModel* model);

    Mode mode() const { return m_mode; }
    void setMode(Mode m);

    bool mousePress(QMouseEvent* e) override;
    bool mouseMove(QMouseEvent* e) override;
    bool mouseRelease(QMouseEvent* e) override;
    bool mouseDoubleClick(QMouseEvent* e) override;
    bool keyPress(QKeyEvent* e) override;
    void paintPreview(QPainter& p) override;
    QRect previewRect() const override;

private:
    void cancel();
    void finishPolygon();
    void commit(const QString& tool, const QString& geomType, std::vector<QPolygonF> rings, const QString& name, QJsonObject extra = {});
    QPointF toWin(QPointF slide) const;
    double scale() const { return m_view->viewport().scale; }

    SlideView* m_view;
    AnnotationModel* m_model;
    Mode m_mode = Select;
    bool m_drawing = false;
    bool m_banding = false;  // select: Shift+drag rubber band from m_pressWin
    QPointF m_bandEnd;       // window px

    QPolygonF m_pts;       // level-0 px
    QPointF m_hover;       // level-0 px
    QPointF m_pressWin;    // window px (select: click vs drag)
    QRect m_lastPreview;
};
