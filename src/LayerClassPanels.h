// The Layers and Classes docks.
//
// Layers: visibility (an eye), lock checkbox, color, name (double-click to
// rename), shape count and total area; drag to reorder; add, delete (undoable),
// opacity, "move selection here". The current row is where new shapes go;
// the selected rows are what Annotations -> Operations acts on when no
// shapes are selected.
//
// Classes: visibility (an eye), color, name, count and area per class, with
// an "Unclassified" row; drag to reorder (the first nine get Ctrl+1-9).
// "New shapes" picks the class new shapes get (none to start).
#pragma once

#include <QTreeWidget>
#include <QWidget>

#include <functional>
#include <vector>

#include "Annotations.h"

class QComboBox;
class QLabel;
class QMenu;
class QSlider;
class QTimer;

// A flat tree whose rows can be dragged into a new order.
class OrderTree : public QTreeWidget {
    Q_OBJECT
public:
    explicit OrderTree(QWidget* parent = nullptr);
signals:
    void reordered();

protected:
    void dropEvent(QDropEvent* e) override;
};

class LayersPanel : public QWidget {
    Q_OBJECT
public:
    explicit LayersPanel(AnnotationModel* model, QWidget* parent = nullptr);

    std::function<QPointF()> mpp;  // µm per level-0 px, or 0
    // The Operations submenu for a layer's shapes (MainWindow builds it).
    std::function<QMenu*(QWidget* parent, LayerId)> layerOperations;

    std::vector<LayerId> selectedLayers() const;
    void refresh();
    void newLayer();

signals:
    void selectedLayersChanged();

protected:
    void showEvent(QShowEvent* e) override;

private:
    LayerId uidOf(QTreeWidgetItem* it) const;
    void contextMenu(QPoint pos);
    void moveCurrent(int dir);  // +1 up (toward the top), -1 down
    void updateStats();

    AnnotationModel* m_model;
    OrderTree* m_tree;
    QSlider* m_opacity;
    QLabel* m_opacityLabel;
    QTimer* m_statsTimer;
    bool m_refreshing = false;
};

class ClassesPanel : public QWidget {
    Q_OBJECT
public:
    explicit ClassesPanel(AnnotationModel* model, QWidget* parent = nullptr);

    std::function<QPointF()> mpp;

    void refresh();

protected:
    void showEvent(QShowEvent* e) override;

private:
    QString nameOf(QTreeWidgetItem* it) const;
    bool isUnclassifiedRow(QTreeWidgetItem* it) const;
    void contextMenu(QPoint pos);
    void addClass();
    void updateStats();

    AnnotationModel* m_model;
    OrderTree* m_tree;
    QComboBox* m_current;
    QTimer* m_statsTimer;
    bool m_refreshing = false;
};
