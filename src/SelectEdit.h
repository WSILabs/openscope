// Editing the selection with the Select tool:
//  - vertex handles on a single selected shape (every ring, holes too),
//    shown once the zoom puts them far enough apart: drag a handle to move
//    the vertex, Alt+click (or hover + Delete) to remove it, double-click an
//    edge or Shift+drag from it to insert one. Rectangles, squares,
//    ellipses and circles keep their kind: their handles resize them,
//    Ctrl+drag edits a vertex freely (turning them into polygons).
//  - drag inside the selection to move it; arrow keys nudge it 1 screen px
//    (Shift: 10).
//  - Transform (Ctrl+T): a box with scale handles (Shift keeps proportions,
//    Alt scales about the center) and a rotate handle (Shift snaps to 15°).
//    Enter or clicking outside keeps the result, Esc puts it back.
//  - copy, cut, paste and duplicate as GeoJSON on the system clipboard.
//  - a vertex selection (the box and lasso tools in vertex mode, or
//    Shift+click a handle), across shapes: drag one of them to move them
//    all, arrow keys nudge them, Delete removes them.
// Every gesture is one undo step; locked shapes aren't touched.
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QTransform>

#include <utility>
#include <vector>

#include "Annotations.h"
#include "Geometry.h"

class QKeyEvent;
class QMouseEvent;
class QPainter;
class SlideView;

class SelectEditor : public QObject {
    Q_OBJECT
public:
    SelectEditor(SlideView* view, AnnotationModel* model, QObject* parent = nullptr);

    // Mouse and key events in Select mode; true = consumed.
    bool press(QMouseEvent* e);
    bool move(QMouseEvent* e);
    bool release(QMouseEvent* e);
    bool doubleClick(QMouseEvent* e);
    bool key(QKeyEvent* e);
    void paint(QPainter& p);
    QRect previewRect() const;
    // Ends any gesture (a drag in progress is put back) and the transform box.
    void cancel();
    // The cursor's last position in the view (window px), for Paste.
    void noteCursor(QPointF win) { m_hoverWin = win; }
    // Hover highlights (and the insert point) follow the cursor; off in the
    // box and lasso tools, which don't report hover moves.
    void setHoverFeedback(bool on);

    // Vertex selection. `area` is a closed outline in level-0 px; the shapes
    // the vertices belong to become (or join) the selection.
    enum class Combine { Replace, Add, Remove };
    void selectVertices(const QPolygonF& area, Combine how);
    void clearVertexSelection();
    int selectedVertexCount() const;
    // For the box and lasso tools: a press on a selected vertex drags them all.
    bool pressSelectedVertex(QMouseEvent* e);

    void startTransform();
    bool transforming() const { return m_xform; }
    bool dragging() const { return m_drag != Drag::None; }

    // Clipboard. The clipboard carries the slide's key, so a paste into the
    // same slide goes under the cursor and into another slide in the same place.
    QString slideKey;
    void copy();
    void cut();
    int paste();  // number pasted
    void duplicate();

    // What's under a window point, exposed for tests.
    enum class Hit { None, SelectedVertex, Vertex, RectCorner, RectEdge, CircleRadius, Edge, Inside, XScale, XRotate, XMove };
    Hit hitAt(QPointF win) const { return pick(win).type; }
    // Whether the single selected shape shows its vertex handles.
    bool handlesShown() const;

private:
    enum class Shape { Polygon, Rect, Square, Ellipse, Circle, Line, Point };
    static Shape shapeOf(const Feature& f);
    struct Pick {
        Hit type = Hit::None;
        geom::VertexRef v;   // Vertex / Edge (segment start) / Ctrl-drag target
        int handle = -1;     // rect, square, ellipse box: 0-3 corners (tl tr br bl), 4-7 edges (t r b l); circle 0-3 (e s w n); transform 0-7 as rect
        QPointF at;          // Edge: nearest point, level-0 px
        FeatureId id = 0;    // SelectedVertex: whose
    };
    // Pending: pressed inside the selection, not moved yet (a click selects).
    // Consumed: the press did its job (e.g. deleted a vertex); swallow the rest.
    enum class Drag { None, Pending, Consumed, Move, Vertex, Vertices, Rect, Circle, Transform };
    struct VertexSel {
        FeatureId id;
        std::vector<geom::VertexRef> v;
    };

    Pick pick(QPointF win) const;
    std::pair<FeatureId, geom::VertexRef> pickSelectedVertex(QPointF win) const;
    bool isVertexSelected(FeatureId id, geom::VertexRef v) const;
    void toggleVertex(FeatureId id, geom::VertexRef v);
    void beginVertices(QPointF win);
    void deleteSelectedVertices();
    void nudgeSelectedVertices(QPointF d);
    const VertexSel* vselOf(FeatureId id) const;
    void paintHandles(QPainter& p);
    void paintVertexSelection(QPainter& p);
    FeatureId target() const;  // the single selected, editable shape
    bool showsHandles(const Feature& f) const;
    QPointF toWin(QPointF s) const;
    double scale() const;
    std::vector<std::pair<FeatureId, Feature>> snapshot(const std::vector<FeatureId>& ids) const;
    void begin(Drag d, std::vector<FeatureId> ids, QPointF win);
    void update(QPointF win, Qt::KeyboardModifiers mods);
    void commit(bool final);
    void endDrag();
    void endTransform(bool revert);
    void setCursorFor(const Pick& p);
    std::vector<QPointF> transformHandles() const;  // window px: 8 scale handles, then rotate
    void addFeatures(std::vector<Feature> fs, const QString& text);

    SlideView* m_view;
    AnnotationModel* m_model;

    Drag m_drag = Drag::None;
    Pick m_pick;                 // what the drag started on
    QPointF m_pressWin, m_startSlide;
    int m_key = 0;               // undo merge key of the gesture
    QString m_text;              // its undo text
    std::vector<std::pair<FeatureId, Feature>> m_orig, m_work;
    QElapsedTimer m_commitClock;
    bool m_uncommitted = false;

    bool m_xform = false;
    int m_xformKey = 0;
    std::vector<std::pair<FeatureId, Feature>> m_xformStart;
    QRectF m_box;                // level-0 px
    QTransform m_boxT;           // during a transform drag, applied to m_box for display

    std::vector<VertexSel> m_vsel;  // by feature, in selection order
    bool m_keepVsel = false;        // our own vertex edits keep the indices valid

    Pick m_hover;
    QPointF m_hoverWin{-1, -1};
    int m_cursor = -1;
    bool m_hoverOn = true;
};
