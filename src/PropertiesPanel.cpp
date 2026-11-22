#include "PropertiesPanel.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSet>
#include <QVBoxLayout>

#include <cmath>
#include <optional>

#include "Annotations.h"
#include "Geometry.h"

namespace {

// For classes that don't have a colour yet (QuPath's defaults, roughly).
const QColor kClassPalette[] = {QColor(200, 0, 0), QColor(150, 200, 150), QColor(160, 90, 160), QColor(0, 0, 180),
                                QColor(255, 200, 0), QColor(0, 160, 160), QColor(200, 100, 0), QColor(120, 120, 120)};

QJsonArray rgb(const QColor& c) { return QJsonArray{c.red(), c.green(), c.blue()}; }

QIcon swatch(const QColor& c) {
    QPixmap px(14, 14);
    px.fill(c.isValid() ? c : Qt::transparent);
    return QIcon(px);
}

// The value shared by all of `items`, or nothing.
template <typename T, typename F>
std::optional<T> common(const std::vector<const Feature*>& items, F get) {
    std::optional<T> v;
    for (const Feature* f : items) {
        T x = get(*f);
        if (!v) v = x;
        else if (!(*v == x)) return std::nullopt;
    }
    return v;
}

}  // namespace

QString PropertiesPanel::formatLength(double px, double umPerPx) {
    if (umPerPx <= 0) return tr("%1 px").arg(px, 0, 'f', 1);
    const double um = px * umPerPx;
    return um >= 1000 ? tr("%1 mm").arg(um / 1000, 0, 'f', 3) : tr("%1 µm").arg(um, 0, 'f', 1);
}

QString PropertiesPanel::formatArea(double px2, double um2PerPx2) {
    if (um2PerPx2 <= 0) return tr("%1 px²").arg(px2, 0, 'f', 0);
    const double um2 = px2 * um2PerPx2;
    return um2 >= 1e5 ? tr("%1 mm²").arg(um2 / 1e6, 0, 'f', 4) : tr("%1 µm²").arg(um2, 0, 'f', 1);
}

PropertiesPanel::PropertiesPanel(AnnotationModel* model, QWidget* parent) : QWidget(parent), m_model(model) {
    m_title = new QLabel;
    QFont bold = m_title->font();
    bold.setBold(true);
    m_title->setFont(bold);

    m_name = new QLineEdit;
    m_class = new QComboBox;
    m_class->setEditable(true);
    m_class->setInsertPolicy(QComboBox::NoInsert);
    m_class->setToolTip(tr("Classification (as in QuPath). Type a new name to create a class."));
    m_layer = new QComboBox;
    m_color = new QPushButton;
    m_color->setToolTip(tr("This annotation's own colour (otherwise its class's, else its layer's)"));
    m_colorReset = new QPushButton(tr("Default"));
    m_colorReset->setToolTip(tr("Use the class or layer colour"));
    auto* colorRow = new QHBoxLayout;
    colorRow->setContentsMargins(0, 0, 0, 0);
    colorRow->addWidget(m_color, 1);
    colorRow->addWidget(m_colorReset);
    m_locked = new QCheckBox(tr("Locked"));
    m_locked->setToolTip(tr("Locked annotations can be selected and measured, but not edited or deleted"));

    auto* form = new QFormLayout;
    form->addRow(tr("Name:"), m_name);
    form->addRow(tr("Class:"), m_class);
    form->addRow(tr("Layer:"), m_layer);
    form->addRow(tr("Colour:"), colorRow);
    form->addRow(QString(), m_locked);

    m_measure = new QFormLayout;
    for (QLabel** l : {&m_area, &m_perimeter, &m_length, &m_points, &m_vertices, &m_holes, &m_parts}) {
        *l = new QLabel;
        (*l)->setTextInteractionFlags(Qt::TextSelectableByMouse);
    }
    m_measure->addRow(tr("Area:"), m_area);
    m_measure->addRow(tr("Perimeter:"), m_perimeter);
    m_measure->addRow(tr("Length:"), m_length);
    m_measure->addRow(tr("Points:"), m_points);
    m_measure->addRow(tr("Vertices:"), m_vertices);
    m_measure->addRow(tr("Holes:"), m_holes);
    m_measure->addRow(tr("Polygons:"), m_parts);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_title);
    layout->addLayout(form);
    auto* sep = new QFrame;
    sep->setFrameShape(QFrame::HLine);
    sep->setFrameShadow(QFrame::Sunken);
    layout->addWidget(sep);
    layout->addLayout(m_measure);
    layout->addStretch(1);

    connect(m_name, &QLineEdit::editingFinished, this, [this] {
        if (m_refreshing || !m_name->isModified()) return;
        m_name->setModified(false);
        const QString name = m_name->text();
        editSelected(tr("Rename annotation"), [&](Feature& f) {
            if (name.isEmpty()) f.properties.remove(QStringLiteral("name"));
            else f.properties[QStringLiteral("name")] = name;
        });
    });
    connect(m_class, &QComboBox::activated, this, [this] {
        if (!m_refreshing) setClass(m_class->currentText().trimmed());
    });
    connect(m_class->lineEdit(), &QLineEdit::editingFinished, this, [this] {
        if (!m_refreshing && m_class->lineEdit()->isModified()) {
            m_class->lineEdit()->setModified(false);
            setClass(m_class->currentText().trimmed());
        }
    });
    connect(m_layer, &QComboBox::activated, this, [this] {
        if (m_refreshing) return;
        const LayerId uid = m_layer->currentData().toULongLong();
        editSelected(tr("Move to layer"), [&](Feature& f) { f.layer = uid; });
    });
    connect(m_color, &QPushButton::clicked, this, [this] {
        const Feature* f = m_model->feature(m_model->selected());
        QColor init = f ? f->ownColor() : QColor();
        if (!init.isValid() && f)
            if (const Layer* l = m_model->layer(f->layer)) init = l->color;
        const QColor c = QColorDialog::getColor(init, this, tr("Annotation Colour"));
        if (!c.isValid()) return;
        editSelected(tr("Set colour"), [&](Feature& g) { g.properties[QStringLiteral("color")] = rgb(c); });
    });
    connect(m_colorReset, &QPushButton::clicked, this, [this] {
        editSelected(tr("Reset colour"), [](Feature& f) { f.properties.remove(QStringLiteral("color")); });
    });
    connect(m_locked, &QCheckBox::clicked, this, [this](bool on) {
        // Applies to locked features too (that's how they get unlocked).
        std::vector<std::pair<FeatureId, Feature>> edits;
        for (FeatureId id : m_model->selection()) {
            Feature f = *m_model->feature(id);
            if (on) f.properties[QStringLiteral("isLocked")] = true;
            else f.properties.remove(QStringLiteral("isLocked"));
            edits.emplace_back(id, std::move(f));
        }
        m_model->modify(std::move(edits), on ? tr("Lock") : tr("Unlock"));
    });

    connect(m_model, &AnnotationModel::selectionChanged, this, &PropertiesPanel::refresh);
    connect(m_model, &AnnotationModel::layersChanged, this, &PropertiesPanel::refresh);
    refresh();
}

void PropertiesPanel::editSelected(const QString& text, const std::function<void(Feature&)>& edit) {
    std::vector<std::pair<FeatureId, Feature>> edits;
    for (FeatureId id : m_model->editableSelection()) {
        Feature f = *m_model->feature(id);
        edit(f);
        edits.emplace_back(id, std::move(f));
    }
    m_model->modify(std::move(edits), text);
}

void PropertiesPanel::setClass(const QString& name) {
    // Reuse the class's colour if any annotation already has it.
    QColor color;
    QSet<QString> used;
    if (!name.isEmpty()) {
        for (const Layer& l : m_model->layers())
            for (FeatureId id : l.features) {
                const Feature* f = m_model->feature(id);
                const QString cn = f->className();
                if (cn.isEmpty()) continue;
                used.insert(cn);
                if (cn == name && !color.isValid()) {
                    const QJsonArray a = f->properties.value(QStringLiteral("classification")).toObject().value(QStringLiteral("color")).toArray();
                    if (a.size() >= 3) color = QColor(a[0].toInt(), a[1].toInt(), a[2].toInt());
                }
            }
        if (!color.isValid()) color = kClassPalette[used.size() % std::size(kClassPalette)];
    }
    editSelected(name.isEmpty() ? tr("Clear class") : tr("Set class"), [&](Feature& f) {
        if (name.isEmpty()) f.properties.remove(QStringLiteral("classification"));
        else f.properties[QStringLiteral("classification")] = QJsonObject{{QStringLiteral("name"), name}, {QStringLiteral("color"), rgb(color)}};
    });
}

void PropertiesPanel::refresh() {
    m_refreshing = true;
    const std::vector<FeatureId>& sel = m_model->selection();
    std::vector<const Feature*> items;
    bool anyEditable = false;
    for (FeatureId id : sel) {
        items.push_back(m_model->feature(id));
        anyEditable = anyEditable || !m_model->isLocked(id);
    }

    if (items.empty()) m_title->setText(tr("No annotation selected"));
    else if (items.size() == 1) {
        const Feature& f = *items[0];
        QString kind = f.isArrow() ? tr("Arrow") : f.geomType;
        if (m_model->isLocked(sel[0])) kind += tr(" (locked)");
        m_title->setText(kind);
    } else {
        m_title->setText(tr("%1 annotations selected").arg(items.size()));
    }

    for (QWidget* w : std::initializer_list<QWidget*>{m_name, m_class, m_layer, m_color, m_colorReset}) w->setEnabled(anyEditable);
    m_locked->setEnabled(!items.empty());

    const auto name = common<QString>(items, [](const Feature& f) { return f.name(); });
    m_name->setText(name.value_or(QString()));
    m_name->setPlaceholderText(items.size() > 1 && !name ? tr("(several)") : QString());
    m_name->setModified(false);

    // Classes in use anywhere, for the drop-down.
    QSet<QString> classes;
    for (const Layer& l : m_model->layers())
        for (FeatureId id : l.features) {
            const QString cn = m_model->feature(id)->className();
            if (!cn.isEmpty()) classes.insert(cn);
        }
    QStringList sorted = classes.values();
    sorted.sort(Qt::CaseInsensitive);
    m_class->clear();
    m_class->addItem(QString());  // none
    m_class->addItems(sorted);
    const auto cls = common<QString>(items, [](const Feature& f) { return f.className(); });
    m_class->setCurrentIndex(-1);
    m_class->setEditText(cls.value_or(QString()));
    m_class->lineEdit()->setPlaceholderText(items.size() > 1 && !cls ? tr("(several)") : tr("(none)"));
    m_class->lineEdit()->setModified(false);

    m_layer->clear();
    for (const Layer& l : m_model->layers()) m_layer->addItem(swatch(l.color), l.name, QVariant::fromValue<qulonglong>(l.uid));
    const auto layer = common<LayerId>(items, [](const Feature& f) { return f.layer; });
    m_layer->setCurrentIndex(layer ? m_layer->findData(QVariant::fromValue<qulonglong>(*layer)) : -1);

    auto effective = [this](const Feature& f) {
        QColor c = f.ownColor();
        if (!c.isValid())
            if (const Layer* l = m_model->layer(f.layer)) c = l->color;
        return c.rgb();
    };
    const auto color = common<QRgb>(items, effective);
    m_color->setIcon(swatch(color ? QColor(*color) : QColor()));
    m_color->setText(items.empty() ? QString() : color ? QColor(*color).name() : tr("(several)"));
    bool anyOwn = false;
    for (const Feature* f : items) anyOwn = anyOwn || f->properties.contains(QStringLiteral("color"));
    m_colorReset->setEnabled(anyEditable && anyOwn);

    const auto locked = common<bool>(items, [](const Feature& f) { return f.locked(); });
    m_locked->setTristate(!locked.has_value());
    m_locked->setCheckState(!locked ? Qt::PartiallyChecked : *locked ? Qt::Checked : Qt::Unchecked);
    if (locked) m_locked->setTristate(false);

    // Measurements.
    const QPointF res = mpp ? mpp() : QPointF();
    const double umPerPx = res.x() > 0 && res.y() > 0 ? std::sqrt(res.x() * res.y()) : 0;
    const double um2 = res.x() > 0 && res.y() > 0 ? res.x() * res.y() : 0;
    double area = 0, perim = 0, len = 0;
    int points = 0, vertices = 0, holes = 0, polys = 0, nArea = 0, nLine = 0;
    for (const Feature* f : items) {
        switch (f->kind()) {
        case Feature::Kind::Area: {
            const geom::MultiPolygon mp = geom::fromFeature(*f);
            area += geom::area(mp);
            perim += geom::perimeter(mp);
            vertices += geom::vertexCount(mp);
            holes += geom::holeCount(mp);
            polys += int(mp.size());
            ++nArea;
            break;
        }
        case Feature::Kind::Line:
            for (const auto& part : f->parts) {
                len += geom::length(part[0]);
                vertices += int(part[0].size());
            }
            ++nLine;
            break;
        case Feature::Kind::Point:
            points += int(f->parts.size());
            break;
        }
    }
    auto row = [this](QLabel* l, bool show, const QString& text) {
        m_measure->setRowVisible(l, show);
        l->setText(text);
    };
    row(m_area, nArea > 0, formatArea(area, um2));
    row(m_perimeter, nArea > 0, formatLength(perim, umPerPx));
    row(m_length, nLine > 0, formatLength(len, umPerPx));
    row(m_points, points > 0, QString::number(points));
    row(m_vertices, nArea + nLine > 0, QString::number(vertices));
    row(m_holes, nArea > 0, QString::number(holes));
    row(m_parts, nArea > 0, QString::number(polys));
    m_refreshing = false;
}
