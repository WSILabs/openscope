#include "LayerClassPanels.h"

#include <QColorDialog>
#include <QComboBox>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "Geometry.h"
#include "VisibilityEye.h"
#include "PropertiesPanel.h"

namespace {

QIcon swatch(const QColor& c) {
    QPixmap px(12, 12);
    px.fill(c.isValid() ? c : Qt::transparent);
    return QIcon(px);
}

struct Stat {
    int count = 0;
    double area = 0;  // level-0 px²
};

double featureArea(const Feature& f) { return geom::isArea(f) ? geom::area(geom::fromFeature(f)) : 0; }

QString areaText(const Stat& s, const std::function<QPointF()>& mpp) {
    if (s.area <= 0) return QString();
    const QPointF r = mpp ? mpp() : QPointF();
    return PropertiesPanel::formatArea(s.area, r.x() > 0 && r.y() > 0 ? r.x() * r.y() : 0);
}

void setBold(QTreeWidgetItem* it, bool on) {
    QFont f = it->font(0);
    f.setBold(on);
    it->setFont(0, f);
}

QToolButton* button(const QString& text, const QString& tip) {
    auto* b = new QToolButton;
    b->setText(text);
    b->setToolTip(tip);
    b->setAutoRaise(true);
    return b;
}

constexpr int kStatsDelayMs = 300;  // counts and areas follow edits this much later

}  // namespace

// ---- OrderTree --------------------------------------------------------------

OrderTree::OrderTree(QWidget* parent) : QTreeWidget(parent) {
    setRootIsDecorated(false);
    setDragDropMode(QAbstractItemView::InternalMove);
    setDefaultDropAction(Qt::MoveAction);
    setUniformRowHeights(true);
    setAllColumnsShowFocus(true);
}

void OrderTree::dropEvent(QDropEvent* e) {
    QTreeWidget::dropEvent(e);
    // Items aren't drop targets, so they stay top level.
    emit reordered();
}

// ---- LayersPanel ------------------------------------------------------------

LayersPanel::LayersPanel(AnnotationModel* model, QWidget* parent) : QWidget(parent), m_model(model) {
    m_tree = new OrderTree;
    useEyeForChecks(m_tree, 0);  // visibility: an eye, not a checkbox
    m_tree->setColumnCount(4);
    m_tree->setHeaderLabels({tr("Layer"), tr("Lock"), tr("Shapes"), tr("Area")});
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 4; ++c) m_tree->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->setToolTip(tr("The current layer (bold) gets new shapes; the selected layers are what Operations act on "
                          "when no shapes are selected. Double-click to rename, drag to reorder."));

    QToolButton* add = button(tr("New"), tr("Add a layer"));
    QToolButton* del = button(tr("Delete"), tr("Delete the selected layers and their shapes (undoable)"));
    QToolButton* up = button(QStringLiteral("▲"), tr("Move the current layer up"));
    QToolButton* down = button(QStringLiteral("▼"), tr("Move the current layer down"));
    QToolButton* here = button(tr("Move Here"), tr("Move the selected shapes to the current layer"));
    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(0, 0, 0, 0);
    for (QToolButton* b : {add, del, up, down, here}) buttons->addWidget(b);
    buttons->addStretch(1);

    m_opacity = new QSlider(Qt::Horizontal);
    m_opacity->setRange(0, 100);
    m_opacity->setToolTip(tr("The current layer's opacity"));
    m_opacityLabel = new QLabel;
    m_opacityLabel->setMinimumWidth(QFontMetrics(m_opacityLabel->font()).horizontalAdvance(QStringLiteral("100%")) + 4);
    auto* opacityRow = new QHBoxLayout;
    opacityRow->setContentsMargins(0, 0, 0, 0);
    opacityRow->addWidget(new QLabel(tr("Opacity:")));
    opacityRow->addWidget(m_opacity, 1);
    opacityRow->addWidget(m_opacityLabel);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->addWidget(m_tree, 1);
    layout->addLayout(opacityRow);
    layout->addLayout(buttons);

    m_statsTimer = new QTimer(this);
    m_statsTimer->setSingleShot(true);
    m_statsTimer->setInterval(kStatsDelayMs);
    connect(m_statsTimer, &QTimer::timeout, this, &LayersPanel::updateStats);

    connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it, int col) {
        if (m_refreshing) return;
        const LayerId uid = uidOf(it);
        const Layer* l = m_model->layer(uid);
        if (!l) return;
        if (col == 0) {
            const bool vis = it->checkState(0) == Qt::Checked;
            const QString name = it->text(0).trimmed();
            if (vis != l->visible) m_model->setLayerVisible(uid, vis);
            else if (name.isEmpty()) QTimer::singleShot(0, this, &LayersPanel::refresh);  // put the name back
            else if (name != l->name) m_model->setLayerName(uid, name);
        } else if (col == 1) {
            m_model->setLayerLocked(uid, it->checkState(1) == Qt::Checked);
        }
    });
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* cur) {
        if (m_refreshing || !cur) return;
        m_model->setActiveLayer(uidOf(cur));
        for (int i = 0; i < m_tree->topLevelItemCount(); ++i) setBold(m_tree->topLevelItem(i), m_tree->topLevelItem(i) == cur);
        if (const Layer* l = m_model->layer(uidOf(cur))) {
            m_refreshing = true;
            m_opacity->setValue(int(std::lround(l->opacity * 100)));
            m_opacityLabel->setText(QStringLiteral("%1%").arg(m_opacity->value()));
            m_refreshing = false;
        }
    });
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, [this] {
        if (!m_refreshing) emit selectedLayersChanged();
    });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int col) {
        if (col == 0 && !eyeJustClicked(m_tree)) m_tree->editItem(it, 0);
    });
    connect(m_tree, &OrderTree::reordered, this, [this] {
        std::vector<LayerId> order;  // the tree shows the top layer first
        for (int i = m_tree->topLevelItemCount(); i-- > 0;) order.push_back(uidOf(m_tree->topLevelItem(i)));
        m_model->setLayerOrder(order);
    });
    connect(m_tree, &QWidget::customContextMenuRequested, this, &LayersPanel::contextMenu);
    connect(m_opacity, &QSlider::valueChanged, this, [this](int v) {
        m_opacityLabel->setText(QStringLiteral("%1%").arg(v));
        if (!m_refreshing) m_model->setLayerOpacity(uidOf(m_tree->currentItem()), v / 100.0);
    });
    connect(add, &QToolButton::clicked, this, &LayersPanel::newLayer);
    connect(del, &QToolButton::clicked, this, [this] {
        std::vector<LayerId> ids = selectedLayers();
        if (ids.empty() && m_tree->currentItem()) ids.push_back(uidOf(m_tree->currentItem()));
        if (ids.empty()) return;
        QUndoStack* undo = m_model->undoStack();
        const QString text = ids.size() == 1 ? tr("Delete layer") : tr("Delete %1 layers").arg(ids.size());
        undo->beginMacro(text);
        for (LayerId uid : ids) m_model->removeLayer(uid, text);
        undo->endMacro();
    });
    connect(up, &QToolButton::clicked, this, [this] { moveCurrent(+1); });
    connect(down, &QToolButton::clicked, this, [this] { moveCurrent(-1); });
    connect(here, &QToolButton::clicked, this, [this] {
        if (QTreeWidgetItem* cur = m_tree->currentItem()) m_model->moveToLayer(m_model->editableSelection(), uidOf(cur), tr("Move to layer"));
    });

    // Queued: an edit made from the tree mustn't rebuild it under its own signal.
    connect(m_model, &AnnotationModel::layersChanged, this, &LayersPanel::refresh, Qt::QueuedConnection);
    connect(m_model, &AnnotationModel::modified, m_statsTimer, qOverload<>(&QTimer::start));
    refresh();
}

LayerId LayersPanel::uidOf(QTreeWidgetItem* it) const { return it ? it->data(0, Qt::UserRole).toULongLong() : 0; }

std::vector<LayerId> LayersPanel::selectedLayers() const {
    std::vector<LayerId> out;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
        if (m_tree->topLevelItem(i)->isSelected()) out.push_back(uidOf(m_tree->topLevelItem(i)));
    return out;
}

void LayersPanel::refresh() {
    m_refreshing = true;
    std::vector<LayerId> selected = selectedLayers();
    const LayerId active = m_model->currentLayerId();
    m_tree->clear();
    QTreeWidgetItem* activeItem = nullptr;
    const auto& layers = m_model->layers();
    for (auto it = layers.rbegin(); it != layers.rend(); ++it) {
        auto* item = new QTreeWidgetItem;
        item->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled | Qt::ItemIsEditable);
        item->setData(0, Qt::UserRole, QVariant::fromValue<qulonglong>(it->uid));
        item->setText(0, it->name);
        item->setIcon(0, swatch(it->color));
        item->setCheckState(0, it->visible ? Qt::Checked : Qt::Unchecked);
        item->setToolTip(0, tr("Visible; double-click the name to rename"));
        item->setCheckState(1, it->locked ? Qt::Checked : Qt::Unchecked);
        item->setToolTip(1, tr("Locked: its shapes can't be edited or deleted"));
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        setBold(item, it->uid == active);
        m_tree->addTopLevelItem(item);
        if (it->uid == active) activeItem = item;
    }
    if (selected.empty() && active) selected.push_back(active);
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = m_tree->topLevelItem(i);
        item->setSelected(std::find(selected.begin(), selected.end(), uidOf(item)) != selected.end());
    }
    if (activeItem) m_tree->selectionModel()->setCurrentIndex(m_tree->indexFromItem(activeItem), QItemSelectionModel::NoUpdate);
    const Layer* l = m_model->layer(active);
    m_opacity->setEnabled(l != nullptr);
    m_opacity->setValue(l ? int(std::lround(l->opacity * 100)) : 100);
    m_opacityLabel->setText(QStringLiteral("%1%").arg(m_opacity->value()));
    m_refreshing = false;
    updateStats();
    emit selectedLayersChanged();
}

void LayersPanel::updateStats() {
    if (!isVisible()) return;  // done when shown
    std::unordered_map<LayerId, Stat> stats;
    for (const Layer& l : m_model->layers()) {
        Stat& s = stats[l.uid];
        for (FeatureId id : l.features) {
            ++s.count;
            s.area += featureArea(*m_model->feature(id));
        }
    }
    m_refreshing = true;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = m_tree->topLevelItem(i);
        const Stat s = stats[uidOf(item)];
        item->setText(2, QString::number(s.count));
        item->setText(3, areaText(s, mpp));
    }
    m_refreshing = false;
}

void LayersPanel::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    updateStats();
}

void LayersPanel::newLayer() {
    Layer l;
    l.name = tr("Layer %1").arg(m_model->layers().size() + 1);
    static const QColor palette[] = {QColor(0xFF, 0, 0), QColor(0, 0xA0, 0xFF), QColor(0xFF, 0x99, 0), QColor(0xCC, 0, 0xCC), QColor(0, 0xCC, 0x66)};
    l.color = palette[m_model->layers().size() % std::size(palette)];
    m_model->setActiveLayer(m_model->addLayer(l));
}

void LayersPanel::moveCurrent(int dir) {
    const LayerId uid = uidOf(m_tree->currentItem());
    std::vector<LayerId> order;
    for (const Layer& l : m_model->layers()) order.push_back(l.uid);
    auto it = std::find(order.begin(), order.end(), uid);
    if (it == order.end()) return;
    const qsizetype i = it - order.begin(), j = i + dir;
    if (j < 0 || j >= qsizetype(order.size())) return;
    std::swap(order[size_t(i)], order[size_t(j)]);
    m_model->setLayerOrder(order);
}

void LayersPanel::contextMenu(QPoint pos) {
    QTreeWidgetItem* it = m_tree->itemAt(pos);
    if (!it) return;
    const LayerId uid = uidOf(it);
    const Layer* l = m_model->layer(uid);
    if (!l) return;
    QMenu menu;
    menu.addAction(tr("&Rename"), this, [this, it] { m_tree->editItem(it, 0); });
    menu.addAction(tr("&Color…"), this, [this, uid] {
        const Layer* layer = m_model->layer(uid);
        if (!layer) return;
        const QColor c = QColorDialog::getColor(layer->color, this, tr("Layer Color"));
        if (c.isValid()) m_model->setLayerColor(uid, c);
    });
    QAction* lock = menu.addAction(tr("&Locked"));
    lock->setCheckable(true);
    lock->setChecked(l->locked);
    connect(lock, &QAction::toggled, this, [this, uid](bool on) { m_model->setLayerLocked(uid, on); });
    menu.addAction(tr("&Move Selected Shapes Here"), this, [this, uid] { m_model->moveToLayer(m_model->editableSelection(), uid, tr("Move to layer")); })
        ->setEnabled(!m_model->editableSelection().empty());
    menu.addSeparator();
    if (layerOperations) menu.addMenu(layerOperations(&menu, uid));
    menu.addSeparator();
    menu.addAction(tr("&Delete Layer"), this, [this, uid] { m_model->removeLayer(uid, tr("Delete layer")); });
    menu.exec(m_tree->viewport()->mapToGlobal(pos));
}

// ---- ClassesPanel -----------------------------------------------------------

ClassesPanel::ClassesPanel(AnnotationModel* model, QWidget* parent) : QWidget(parent), m_model(model) {
    m_tree = new OrderTree;
    useEyeForChecks(m_tree, 0);  // visibility: an eye, not a checkbox
    m_tree->setColumnCount(4);
    m_tree->setHeaderLabels({tr("Class"), tr("Key"), tr("Shapes"), tr("Area")});
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 4; ++c) m_tree->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->setToolTip(tr("Ctrl+key sets the selected shapes' class. Double-click to rename, drag to reorder."));

    m_current = new QComboBox;
    m_current->setToolTip(tr("The class new shapes get"));
    auto* currentRow = new QHBoxLayout;
    currentRow->setContentsMargins(0, 0, 0, 0);
    currentRow->addWidget(new QLabel(tr("New shapes:")));
    currentRow->addWidget(m_current, 1);
    QToolButton* add = button(tr("New…"), tr("Add a class"));
    QToolButton* del = button(tr("Remove"), tr("Remove the class (its shapes become unclassified)"));
    QToolButton* set = button(tr("Set Selected"), tr("Give the selected shapes the highlighted class"));
    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(0, 0, 0, 0);
    for (QToolButton* b : {add, del, set}) buttons->addWidget(b);
    buttons->addStretch(1);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->addLayout(currentRow);
    layout->addWidget(m_tree, 1);
    layout->addLayout(buttons);

    m_statsTimer = new QTimer(this);
    m_statsTimer->setSingleShot(true);
    m_statsTimer->setInterval(kStatsDelayMs);
    connect(m_statsTimer, &QTimer::timeout, this, &ClassesPanel::updateStats);

    connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it, int col) {
        if (m_refreshing || col != 0) return;
        const QString name = nameOf(it);
        const bool vis = it->checkState(0) == Qt::Checked;
        if (vis != m_model->classVisible(name)) {
            m_model->setClassVisible(name, vis);
            return;
        }
        if (isUnclassifiedRow(it)) return;
        const QString to = it->text(0).trimmed();
        if (to.isEmpty()) QTimer::singleShot(0, this, &ClassesPanel::refresh);
        else if (to != name) m_model->renameClass(name, to);
    });
    connect(m_current, &QComboBox::activated, this, [this] {
        if (!m_refreshing) m_model->setCurrentClass(m_current->currentData().toString());
    });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int col) {
        if (col == 0 && !isUnclassifiedRow(it) && !eyeJustClicked(m_tree)) m_tree->editItem(it, 0);
    });
    connect(m_tree, &OrderTree::reordered, this, [this] {
        std::vector<PathClass> order;
        for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
            if (const PathClass* pc = m_model->pathClass(nameOf(m_tree->topLevelItem(i)))) order.push_back(*pc);
        m_model->setClasses(order);
    });
    connect(m_tree, &QWidget::customContextMenuRequested, this, &ClassesPanel::contextMenu);
    connect(add, &QToolButton::clicked, this, &ClassesPanel::addClass);
    connect(del, &QToolButton::clicked, this, [this] {
        QTreeWidgetItem* cur = m_tree->currentItem();
        if (cur && !isUnclassifiedRow(cur)) m_model->removeClass(nameOf(cur));
    });
    connect(set, &QToolButton::clicked, this, [this] {
        if (QTreeWidgetItem* cur = m_tree->currentItem()) m_model->setClassOf(m_model->editableSelection(), nameOf(cur), tr("Set class"));
    });

    connect(m_model, &AnnotationModel::classesChanged, this, &ClassesPanel::refresh, Qt::QueuedConnection);
    connect(m_model, &AnnotationModel::modified, m_statsTimer, qOverload<>(&QTimer::start));
    refresh();
}

QString ClassesPanel::nameOf(QTreeWidgetItem* it) const { return it ? it->data(0, Qt::UserRole).toString() : QString(); }

bool ClassesPanel::isUnclassifiedRow(QTreeWidgetItem* it) const { return it && it->data(0, Qt::UserRole + 1).toBool(); }

void ClassesPanel::refresh() {
    m_refreshing = true;
    m_tree->clear();
    auto row = [this](const QString& name, const QString& label, const QColor& color, const QString& key, bool unclassified) {
        auto* item = new QTreeWidgetItem;
        Qt::ItemFlags flags = Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsUserCheckable;
        if (!unclassified) flags |= Qt::ItemIsDragEnabled | Qt::ItemIsEditable;
        item->setFlags(flags);
        item->setData(0, Qt::UserRole, name);
        item->setData(0, Qt::UserRole + 1, unclassified);
        item->setText(0, label);
        item->setIcon(0, swatch(color));
        item->setCheckState(0, m_model->classVisible(name) ? Qt::Checked : Qt::Unchecked);
        item->setText(1, key);
        item->setTextAlignment(1, Qt::AlignCenter);
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        if (unclassified) {
            QFont f = item->font(0);
            f.setItalic(true);
            item->setFont(0, f);
        }
        m_tree->addTopLevelItem(item);
        return item;
    };
    row(QString(), tr("Unclassified"), QColor(), QStringLiteral("0"), true);
    const auto& classes = m_model->classes();
    for (size_t i = 0; i < classes.size(); ++i) row(classes[i].name, classes[i].name, classes[i].color, i < 9 ? QString::number(i + 1) : QString(), false);
    m_current->clear();
    m_current->addItem(tr("Unclassified"), QString());
    for (const PathClass& c : classes) m_current->addItem(swatch(c.color), c.name, c.name);
    m_current->setCurrentIndex(std::max(0, m_current->findData(m_model->currentClass())));
    m_refreshing = false;
    updateStats();
}

void ClassesPanel::updateStats() {
    if (!isVisible()) return;
    QHash<QString, Stat> stats;
    for (const Layer& l : m_model->layers())
        for (FeatureId id : l.features) {
            const Feature& f = *m_model->feature(id);
            Stat& s = stats[f.className()];
            ++s.count;
            s.area += featureArea(f);
        }
    m_refreshing = true;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = m_tree->topLevelItem(i);
        const Stat s = stats.value(nameOf(item));
        item->setText(2, QString::number(s.count));
        item->setText(3, areaText(s, mpp));
    }
    m_refreshing = false;
}

void ClassesPanel::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    updateStats();
}

void ClassesPanel::addClass() {
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("New Class"), tr("Name:"), QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    m_model->ensureClass(name);
}

void ClassesPanel::contextMenu(QPoint pos) {
    QTreeWidgetItem* it = m_tree->itemAt(pos);
    if (!it) return;
    const QString name = nameOf(it);
    const bool unclassified = isUnclassifiedRow(it);
    QMenu menu;
    menu.addAction(tr("&Set Selected Shapes to This"), this, [this, name] { m_model->setClassOf(m_model->editableSelection(), name, tr("Set class")); })
        ->setEnabled(!m_model->editableSelection().empty());
    menu.addAction(tr("Select &Shapes of This Class"), this, [this, name] {
        std::vector<FeatureId> ids;
        for (const Layer& l : m_model->layers())
            if (l.visible)
                for (FeatureId id : l.features)
                    if (m_model->feature(id)->className() == name) ids.push_back(id);
        m_model->setSelection(std::move(ids));
    });
    if (!unclassified) {
        menu.addSeparator();
        menu.addAction(tr("&Rename"), this, [this, it] { m_tree->editItem(it, 0); });
        menu.addAction(tr("&Color…"), this, [this, name] {
            const PathClass* pc = m_model->pathClass(name);
            if (!pc) return;
            const QColor c = QColorDialog::getColor(pc->color, this, tr("Class Color"));
            if (c.isValid()) m_model->setClassColor(name, c);
        });
        // A class without a color: its shapes take their layer's.
        menu.addAction(tr("&No Color"), this, [this, name] { m_model->setClassColor(name, QColor()); })
            ->setEnabled(m_model->pathClass(name) && m_model->pathClass(name)->color.isValid());
        menu.addSeparator();
        menu.addAction(tr("Re&move Class"), this, [this, name] { m_model->removeClass(name); });
    }
    menu.exec(m_tree->viewport()->mapToGlobal(pos));
}
