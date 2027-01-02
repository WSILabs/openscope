// The tool options bar (issue #10): a thin toolbar under the main one with
// the settings of the active annotation tool, Photoshop-style. Tools without
// settings get none: hasOptions() is false and MainWindow hides the bar.
// Settings are kept in QSettings (toolOptions/...) and apply immediately;
// changes made with the mouse or keyboard (Alt+wheel brush size) show here.
#pragma once

#include <QToolBar>

#include <functional>

#include "AnnotationTools.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSpinBox;

class ToolOptionsBar : public QToolBar {
    Q_OBJECT
public:
    // Loads the saved settings into `tool`.
    ToolOptionsBar(AnnotationTool* tool, SlideView* view, QWidget* parent = nullptr);

    static bool hasOptions(AnnotationTool::Mode m);
    bool hasOptions() const { return hasOptions(m_tool->mode()); }

    // Writes the tool's settings to QSettings, and reads them back.
    static void save(const ToolOptions& o);
    static ToolOptions load();

private:
    enum Page { BrushPage, PointPage, ArrowPage, FreehandPage, RectPage, SquarePage, EllipsePage, CirclePage, WandPage, SamPage, PageCount };
    static int pageFor(AnnotationTool::Mode m);
    void showPage();
    void refresh();  // widgets from the tool's settings, the zoom and the slide
    void apply(const std::function<void(ToolOptions&)>& edit);  // a widget changed
    void refreshShape(int i);

    AnnotationTool* m_tool;
    SlideView* m_view;
    bool m_refreshing = false;
    QLabel* m_title;
    QAction* m_pages[PageCount] = {};

    QDoubleSpinBox* m_brushSize;
    QLabel* m_brushEquiv;
    QCheckBox* m_brushFixed;
    QComboBox* m_marker;
    QSpinBox* m_markerSize;
    QSpinBox* m_arrowSize;
    QDoubleSpinBox* m_tolerance;
    QCheckBox* m_penRedraw;
    QLabel* m_penWithin = nullptr;  // "within", before m_penSnap
    QSpinBox* m_penSnap;
    QDoubleSpinBox* m_wandTolerance;
    QComboBox* m_wandSample;
    QCheckBox* m_wandContiguous;
    QComboBox* m_samPrompt;
    QComboBox* m_samSize;
    // Rectangle, square, ellipse, circle (kShapes' order).
    struct ShapeWidgets {
        QCheckBox* fixed = nullptr;
        QComboBox* by = nullptr;      // square, circle: side or diameter, or area
        QDoubleSpinBox* a = nullptr;  // width, side or diameter, or the area
        QDoubleSpinBox* b = nullptr;  // rectangle, ellipse: height
        QComboBox* unit = nullptr;    // µm or px, shared by the four
        QLabel* info = nullptr;       // the area, or the side or diameter
    };
    ShapeWidgets m_shapes[4];
};
