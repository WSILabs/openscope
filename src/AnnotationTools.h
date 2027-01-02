// Annotation rendering (QPainter) and the interactive tools, which follow
// wsi-viewer's: point, line, arrow, polygon, rectangle, circle, freehand
// (and square and ellipse),
// plus select (click a feature, Ctrl+click to add or remove one, Shift+drag
// for a rubber band; Delete removes the selection) and box and lasso select
// (whole shapes, or vertices in vertex mode; Shift adds, Alt takes away).
// The area tools (polygon, rectangle, square, ellipse, circle, freehand) each have a
// subtract version; Shift adds to the selected shape, Alt subtracts (the
// subtract version's default and Alt swap), Ctrl+Shift clips to the
// selection. The brush, eraser and nudge tools paint with a circle sized in
// screen px, or fixed in µm (Alt+wheel). Settings live in ToolOptions,
// which the tool options bar edits.
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointF>
#include <QPolygonF>

#include <vector>

#include "AreaEdit.h"
#include "Annotations.h"
#include "Sam.h"
#include "SelectEdit.h"
#include "SlideView.h"

class QPainter;
class QTimer;

// Paints the visible features intersecting `slideRect` (level-0 px) into a
// painter whose logical origin is slideRect's top-left at `scale` logical px
// per level-0 px. Stroke widths and markers are in logical px.
// `rotation`: the view's, degrees clockwise (text is drawn to read upright on
// screen).
void paintAnnotations(QPainter& p, const AnnotationModel& m, const QRectF& slideRect, double scale, int rotation = 0,
                      bool showSelection = true);  // false: selected shapes drawn as the others (snapshots)
// A point marker of `size` (diameter, logical px) centered on c, with the
// painter's pen and brush.
void drawMarker(QPainter& p, QPointF c, Feature::Marker m, double size);
// A measurement's end ticks, perpendicular to its first and last segments,
// and its label on the longest segment (when it fits), in logical px; the
// line itself is the caller's. Everything stays within 8 px of the line,
// inside SlideView::slideLayerMargin.
void drawMeasure(QPainter& p, const QPolygonF& line, const QString& label, int rotation = 0);

// The tools' settings (issue #10). Screen px unless the name says µm.
struct ToolOptions {
    // Brush, eraser and nudge: diameter in screen px, or fixed in µm so it
    // keeps its physical size as the zoom changes.
    double brushPx = 40;
    bool brushFixedUm = false;
    double brushUm = 100;
    // New points and arrows (stored per shape; see Feature).
    Feature::Marker marker = Feature::Marker::Circle;
    double markerSize = Feature::kDefaultMarkerSize;
    double arrowSize = Feature::kDefaultArrowSize;
    // Freehand: Douglas-Peucker tolerance; the pen (a stroke from the
    // selected shape's border back to it redraws that stretch); how close to
    // the border the pen stroke must start and end.
    double freehandTolerance = 2;
    bool penRedraw = true;
    double penSnap = 10;
    // Rectangle, square, ellipse and circle: a click places a shape of this
    // size, centered on the click, instead of dragging one out. Sizes are in
    // shapeUnit: µm (needs the slide's resolution) or level-0 slide px.
    enum class Unit { Um, Px };
    struct FixedSize {
        bool on = false;
        double w = 1000, h = 1000;  // rectangle, ellipse: width x height; square: side; circle: diameter
        bool byArea = false;        // square, circle: entered as an area
    };
    Unit shapeUnit = Unit::Um;
    FixedSize rect, square, ellipse, circle;
    // Magic wand (see Wand.h): ΔE tolerance, the sample square's side in
    // pixels, and whether only connected pixels are picked.
    double wandTolerance = 15;
    int wandSample = 3;
    bool wandContiguous = true;
    // Smart outline: what SAM is asked about. Point: the object under the
    // pointer. Circle: the object containing points spread over a circle of
    // samSizePx around it (the center and six on the edge), steadier than
    // one point.
    enum class SamPrompt { Point, Circle };
    SamPrompt samPrompt = SamPrompt::Point;
    double samSizePx = 64;  // screen px, one of kSamSizes
    static constexpr int kSamSizes[] = {16, 24, 32, 48, 64, 96, 128, 192, 256, 384, 512};

    static constexpr double kMinBrushPx = 4, kMaxBrushPx = 800, kMinBrushUm = 0.5, kMaxBrushUm = 50000;
};

class AnnotationTool : public QObject, public ViewTool {
    Q_OBJECT
public:
    enum Mode { Select, BoxSelect, LassoSelect, Point, Line, Arrow, Measure, Polygon, Rectangle, Square, Ellipse, Circle, Freehand, Brush, Eraser, Nudge, Wand, SmartOutline, Extract };
    AnnotationTool(SlideView* view, AnnotationModel* model);
    ~AnnotationTool() override;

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
    // Freehand's closed version: the stroke always closes back to its start,
    // wherever it ends (never a line, no border redraw).
    bool closedFreehand() const { return m_closed; }
    void setClosedFreehand(bool on) { m_closed = on; }
    const ToolOptions& options() const { return m_opt; }
    void setOptions(const ToolOptions& o);
    // The brush diameter now, in screen px (follows the zoom when fixed in µm).
    double brushPx() const;
    // µm per level-0 px, or 0 when the slide doesn't say.
    double umPerPx() const;
    // The fixed size settings of a shape tool, or null for other tools.
    static ToolOptions::FixedSize* fixedSizeOf(ToolOptions& o, Mode m);
    static const ToolOptions::FixedSize* fixedSizeOf(const ToolOptions& o, Mode m) { return fixedSizeOf(const_cast<ToolOptions&>(o), m); }

    bool mousePress(QMouseEvent* e) override;
    bool mouseMove(QMouseEvent* e) override;
    bool mouseRelease(QMouseEvent* e) override;
    bool mouseDoubleClick(QMouseEvent* e) override;
    bool keyPress(QKeyEvent* e) override;
    void paintPreview(QPainter& p) override;
    QRect previewRect() const override;
    // Extract Region's outline on the slide while its dialog is open: the
    // rectangle asked for (dashed) and, when it differs, what will be
    // written (solid). Level 0 px; empty rects hide it.
    void setExtractRegion(const QRectF& requested, const QRectF& written);
    QRectF extractOutline() const { return m_extractAsked; }  // empty: none shown
    bool wheel(QWheelEvent* e) override;
    void leave() override;

signals:
    // Also when Esc drops a drawing tool back to Select.
    void modeChanged(Mode m);
    // From the tool itself (Alt+wheel), not from setOptions.
    void optionsChanged();
    // The Extract Region tool: a rectangle dragged out (level 0 px).
    void extractRegionDrawn(const QRectF& r);

private:
    void cancel();
    void finishPolygon();
    void paintToolPreview(QPainter& p);
    QRect toolPreviewRect() const;
    QPolygonF extractOutline(const QRectF& r) const;  // window px
    bool isAreaSelect() const { return m_mode == BoxSelect || m_mode == LassoSelect; }
    void finishAreaSelect(QMouseEvent* e);
    // What a click at `win` selects: the best hit, or, clicking again in the
    // same spot, the next one under the selected shape (`cycle`).
    FeatureId clickPick(QPointF win, bool cycle);
    void commit(const QString& tool, const QString& geomType, std::vector<QPolygonF> rings, const QString& name, QJsonObject extra = {});
    // A finished area shape, with the operation its modifiers ask for.
    areaedit::Op areaOp(Qt::KeyboardModifiers mods) const;
    bool isShapeTool() const { return m_mode == Rectangle || m_mode == Square || m_mode == Ellipse || m_mode == Circle; }
    bool isAreaTool() const { return m_mode == Polygon || isShapeTool() || m_mode == Freehand; }
    // The ring a shape tool drags out from a to b (level-0 px): a square
    // toward b with the longer side, an ellipse in the box, a circle about a.
    QPolygonF dragShape(QPointF a, QPointF b) const;
    // Commits a shape tool's ring with its name and hints (circle: radius).
    void finishShape(QPolygonF ring, double radius, Qt::KeyboardModifiers mods);
    void finishArea(const QString& tool, QPolygonF ring, const QString& name, QJsonObject extra, Qt::KeyboardModifiers mods);
    // Magic wand: picks the pixels like the one at `p` (level-0 px) in the
    // region on screen, at the level shown, and applies them as an area.
    void runWand(QPointF p, Qt::KeyboardModifiers mods);
    // Smart outline (Sam.h): the view on screen is encoded once it settles;
    // the outline under the pointer is previewed, a click applies it as an
    // area, and clicking again on the same spot steps to the next outline.
    void samViewChanged();
    void samUpdateField();
    void samReset();  // drops the field (the slide is about to change)
    void samClick(QPointF win, Qt::KeyboardModifiers mods);
    QRectF samFieldRect() const;  // level-0 px
    std::vector<QPointF> samCirclePoints(QPointF win) const;  // the circle's points, window px
    // The prompt's points around a window point (level-0 px); empty when
    // it's off the field.
    std::vector<QPointF> samPromptAt(QPointF win) const;
    void samHover(QPointF win);              // asks for the preview there
    void samResult(const sam::Engine::Result& r);
    void samApply(int index);
    void samClearPreview();
    QString samStatus() const;  // shown by the pointer while it isn't ready
    QColor previewColor(Qt::KeyboardModifiers mods) const;  // what an area shape would do
    bool isBrush() const { return m_mode == Brush || m_mode == Eraser || m_mode == Nudge; }
    bool erasing(Qt::KeyboardModifiers mods) const { return (m_mode == Eraser) != bool(mods & Qt::AltModifier); }
    void flash(const QString& text);  // a short note by the cursor
    void drawNote(QPainter& p, QPointF at, const QString& text) const;
    QPointF toWin(QPointF slide) const;
    double scale() const { return m_view->viewport().scale; }
    // A shape tool with a fixed size: the shape a click at `center`
    // (level-0 px) places, or empty when not in that mode. `radius`: a
    // circle's.
    QPolygonF fixedShape(QPointF center, double* radius = nullptr) const;
    bool fixedSizeMode() const { return !fixedShape({}).isEmpty(); }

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
    bool m_closed = false;
    Qt::KeyboardModifiers m_startMods;  // when the shape was started

    ToolOptions m_opt;
    BrushStroke m_stroke;
    QPointF m_cursorWin{-1, -1};  // brush outline or fixed-size shape; outside = hidden
    QString m_note;
    QElapsedTimer m_noteClock;

    QPolygonF m_pts;       // level-0 px
    QPointF m_hover;       // level-0 px
    QPointF m_pressWin;    // window px (select: click vs drag)
    QPointF m_lastClickWin{-100, -100};  // select: the last click, for stepping down
    bool m_doubleClicked = false;         // select: this press was a double-click the editor used
    QRect m_lastPreview;
    SelectEditor m_edit;

    // Smart outline.
    sam::Engine* m_sam = nullptr;  // created on first use
    QTimer* m_samSettle = nullptr;
    struct SamField {
        const Slide* slide = nullptr;
        int level = -1;
        QRect rect;  // level px
        bool operator==(const SamField& o) const { return slide == o.slide && level == o.level && rect == o.rect; }
    };
    QRectF m_extractAsked, m_extractWritten;  // Extract Region's outline
    SamField m_samDesc;
    quint64 m_samField = 0;  // the field asked for (0: none)
    quint64 m_samKeys = 0;
    bool m_samReady = false;
    QString m_samError;
    int m_samRequests = 0;
    int m_samClickId = 0;       // the click being decoded (0: none)
    int m_samHoverShown = 0;
    QPointF m_samHoverWin{-100, -100};
    QPointF m_samClickWin;
    Qt::KeyboardModifiers m_samClickMods;
    geom::MultiPolygon m_samPreview;  // level-0 px
    QRectF m_samPreviewBounds;
    struct SamCycle {
        quint64 field = 0;
        QPointF win;
        std::vector<geom::MultiPolygon> outlines;
        int index = 0;
        areaedit::Op op = areaedit::Op::New;
        int undoIndex = -1;  // the undo stack's index after applying; -1: nothing applied
    } m_samCycle;
};
