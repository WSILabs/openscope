// Properties of the selected annotations (a dock): name, class, layer,
// color, lock, and a point's marker or an arrow's head, which can be edited
// (undoably), and measurements in µm
// when the slide's resolution is known. With several selected, edits apply
// to all of them and the measurements are totals.
#pragma once

#include <QWidget>

#include <functional>

class AnnotationModel;
class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
struct Feature;

class PropertiesPanel : public QWidget {
    Q_OBJECT
public:
    explicit PropertiesPanel(AnnotationModel* model, QWidget* parent = nullptr);

    // µm per level-0 px (x, y), or 0 when unknown.
    std::function<QPointF()> mpp;

    void refresh();

    // "12.3 µm", "1.25 mm", or px.
    static QString formatLength(double px, double umPerPx);
    static QString formatArea(double px2, double um2PerPx2);

private:
    // Applies `edit` to a copy of each editable selected feature; one undo step.
    void editSelected(const QString& text, const std::function<void(Feature&)>& edit);
    void setClass(const QString& name);

    AnnotationModel* m_model;
    QLabel* m_title;
    QLineEdit* m_name;
    QComboBox* m_class;
    QComboBox* m_layer;
    QPushButton* m_color;
    QPushButton* m_colorReset;
    QCheckBox* m_locked;
    QCheckBox* m_fill;  // areas: filled, or an outline only
    QFormLayout* m_form;
    QComboBox* m_marker;
    QSpinBox *m_markerSize, *m_arrowSize;
    QFormLayout* m_measure;
    QLabel *m_area, *m_perimeter, *m_length, *m_points, *m_vertices, *m_holes, *m_parts;
    bool m_refreshing = false;
};
