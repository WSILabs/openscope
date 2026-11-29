#include "Annotations.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QUndoCommand>

#include <algorithm>
#include <cmath>
#include <random>

// ---- Feature --------------------------------------------------------------

Feature::Kind Feature::kind() const {
    if (geomType.endsWith(QLatin1String("Point"))) return Kind::Point;
    if (geomType.endsWith(QLatin1String("LineString"))) return Kind::Line;
    return Kind::Area;
}

bool Feature::isArrow() const { return properties.value(QLatin1String("type")).toString() == QLatin1String("arrow"); }

bool Feature::isMeasure() const { return properties.value(QLatin1String("type")).toString() == QLatin1String("measure"); }

QString Feature::markerName(Marker m) {
    switch (m) {
    case Marker::Square: return QStringLiteral("square");
    case Marker::Diamond: return QStringLiteral("diamond");
    case Marker::Cross: return QStringLiteral("cross");
    case Marker::Circle: break;
    }
    return QStringLiteral("circle");
}

Feature::Marker Feature::markerFromName(const QString& s) {
    for (Marker m : {Marker::Square, Marker::Diamond, Marker::Cross})
        if (s == markerName(m)) return m;
    return Marker::Circle;
}

Feature::Marker Feature::markerShape() const { return markerFromName(properties.value(QLatin1String("markerShape")).toString()); }

double Feature::markerSize() const {
    return std::clamp(properties.value(QLatin1String("markerSize")).toDouble(kDefaultMarkerSize), kMinMarkerSize, kMaxMarkerSize);
}

double Feature::arrowSize() const {
    return std::clamp(properties.value(QLatin1String("arrowSize")).toDouble(kDefaultArrowSize), kMinArrowSize, kMaxArrowSize);
}

QString Feature::name() const { return properties.value(QLatin1String("name")).toString(); }

QString Feature::className() const {
    return properties.value(QLatin1String("classification")).toObject().value(QLatin1String("name")).toString();
}

static QColor colorFromJson(const QJsonValue& v) {
    if (v.isArray()) {
        const QJsonArray a = v.toArray();
        if (a.size() >= 3) return QColor(a[0].toInt(), a[1].toInt(), a[2].toInt());
    } else if (v.isString()) {
        return QColor(v.toString());
    } else if (v.isDouble()) {
        // QuPath (older) packed ARGB integer.
        return QColor::fromRgba(QRgb(qint64(v.toDouble())));
    }
    return {};
}

QColor Feature::ownColor() const {
    QColor c = colorFromJson(properties.value(QLatin1String("color")));
    if (!c.isValid()) c = colorFromJson(properties.value(QLatin1String("classification")).toObject().value(QLatin1String("color")));
    return c;
}

bool Feature::locked() const { return properties.value(QLatin1String("isLocked")).toBool(); }

QString newFeatureId(const QString& tool) {
    // wsi-viewer style; bump on collision within the same millisecond.
    static qint64 last = 0;
    qint64 ms = QDateTime::currentMSecsSinceEpoch();
    if (ms <= last) ms = last + 1;
    last = ms;
    return QStringLiteral("%1_%2").arg(tool).arg(ms);
}

// ---- GeoJSON --------------------------------------------------------------

static bool readRing(const QJsonValue& v, QPolygonF* ring) {
    if (!v.isArray()) return false;
    for (const QJsonValue& p : v.toArray()) {
        const QJsonArray a = p.toArray();
        if (a.size() < 2) return false;
        ring->append(QPointF(a[0].toDouble(), a[1].toDouble()));
    }
    return true;
}

static bool readPart(const QString& type, const QJsonValue& c, std::vector<QPolygonF>* part) {
    QPolygonF ring;
    if (type == QLatin1String("Point")) {
        const QJsonArray a = c.toArray();
        if (a.size() < 2) return false;
        ring.append(QPointF(a[0].toDouble(), a[1].toDouble()));
        part->push_back(ring);
        return true;
    }
    if (type == QLatin1String("LineString")) {
        if (!readRing(c, &ring) || ring.size() < 2) return false;
        part->push_back(ring);
        return true;
    }
    if (type == QLatin1String("Polygon")) {
        for (const QJsonValue& r : c.toArray()) {
            QPolygonF rr;
            if (!readRing(r, &rr) || rr.size() < 3) return false;
            part->push_back(rr);
        }
        return !part->empty();
    }
    return false;
}

bool featureFromJson(const QJsonObject& o, Feature* f, QString* error) {
    const QJsonObject g = o.value(QLatin1String("geometry")).toObject();
    const QString type = g.value(QLatin1String("type")).toString();
    const QJsonValue coords = g.value(QLatin1String("coordinates"));
    f->geomType = type;
    f->parts.clear();
    if (type.startsWith(QLatin1String("Multi"))) {
        const QString single = type.mid(5);
        for (const QJsonValue& c : coords.toArray()) {
            std::vector<QPolygonF> part;
            if (!readPart(single, c, &part)) {
                if (error) *error = QStringLiteral("bad %1 coordinates").arg(type);
                return false;
            }
            f->parts.push_back(std::move(part));
        }
        if (f->parts.empty()) {
            if (error) *error = QStringLiteral("empty %1").arg(type);
            return false;
        }
    } else {
        std::vector<QPolygonF> part;
        if (!readPart(type, coords, &part)) {
            if (error) *error = type.isEmpty() ? QStringLiteral("feature without geometry") : QStringLiteral("unsupported or bad geometry: %1").arg(type);
            return false;
        }
        f->parts.push_back(std::move(part));
    }
    const QJsonValue id = o.value(QLatin1String("id"));
    f->id = id.isDouble() ? QString::number(id.toDouble(), 'g', 17) : id.toString();
    f->properties = o.value(QLatin1String("properties")).toObject();
    return true;
}

static QJsonArray ringToJson(const QPolygonF& r) {
    QJsonArray a;
    for (const QPointF& p : r) a.append(QJsonArray{p.x(), p.y()});
    return a;
}

static QJsonValue partToJson(const QString& single, const std::vector<QPolygonF>& part) {
    if (single == QLatin1String("Point")) return QJsonArray{part[0][0].x(), part[0][0].y()};
    if (single == QLatin1String("LineString")) return ringToJson(part[0]);
    QJsonArray rings;
    for (const QPolygonF& r : part) rings.append(ringToJson(r));
    return rings;
}

QJsonObject featureToJson(const Feature& f) {
    QJsonObject g;
    g[QLatin1String("type")] = f.geomType;
    if (f.geomType.startsWith(QLatin1String("Multi"))) {
        QJsonArray parts;
        for (const auto& p : f.parts) parts.append(partToJson(f.geomType.mid(5), p));
        g[QLatin1String("coordinates")] = parts;
    } else {
        g[QLatin1String("coordinates")] = partToJson(f.geomType, f.parts[0]);
    }
    QJsonObject o;
    o[QLatin1String("type")] = QStringLiteral("Feature");
    if (!f.id.isEmpty()) o[QLatin1String("id")] = f.id;
    o[QLatin1String("geometry")] = g;
    o[QLatin1String("properties")] = f.properties;
    return o;
}

static QRectF boundsOf(const Feature& f) {
    QRectF r;
    bool first = true;
    for (const auto& part : f.parts)
        for (const QPolygonF& ring : part) {
            const QRectF b = ring.boundingRect();
            r = first ? b : r.united(b);
            first = false;
        }
    return r;
}

// ---- spatial grid ---------------------------------------------------------

template <typename F>
void SpatialGrid::forCells(const QRectF& r, F f) const {
    const qint64 x0 = qint64(std::floor(r.left() / m_cell)), x1 = qint64(std::floor(r.right() / m_cell));
    const qint64 y0 = qint64(std::floor(r.top() / m_cell)), y1 = qint64(std::floor(r.bottom() / m_cell));
    for (qint64 y = y0; y <= y1; ++y)
        for (qint64 x = x0; x <= x1; ++x) f((y << 32) ^ (x & 0xffffffff));
}

void SpatialGrid::insert(FeatureId id, const QRectF& r) {
    forCells(r, [&](qint64 k) { m_cells[k].push_back(id); });
}

void SpatialGrid::remove(FeatureId id, const QRectF& r) {
    forCells(r, [&](qint64 k) {
        auto it = m_cells.find(k);
        if (it == m_cells.end()) return;
        auto& v = it->second;
        v.erase(std::remove(v.begin(), v.end(), id), v.end());
        if (v.empty()) m_cells.erase(it);
    });
}

std::vector<FeatureId> SpatialGrid::query(const QRectF& r) const {
    std::vector<FeatureId> out;
    forCells(r, [&](qint64 k) {
        auto it = m_cells.find(k);
        if (it != m_cells.end()) out.insert(out.end(), it->second.begin(), it->second.end());
    });
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool SpatialGrid::anyIn(const QRectF& r) const {
    bool any = false;
    forCells(r, [&](qint64 k) { any = any || m_cells.count(k); });
    return any;
}

// ---- undo commands --------------------------------------------------------

class AddFeaturesCmd : public QUndoCommand {
public:
    AddFeaturesCmd(AnnotationModel* m, std::vector<Feature> fs, const QString& text) : QUndoCommand(text), m(m), fs(std::move(fs)) {}
    void redo() override {
        m->beginEdit();
        ids.resize(fs.size());
        for (size_t i = 0; i < fs.size(); ++i) ids[i] = m->insertFeature(fs[i], ids[i]);
        m->endEdit();
    }
    void undo() override {
        m->beginEdit();
        for (size_t i = ids.size(); i-- > 0;) m->takeFeature(ids[i]);
        m->endEdit();
    }
    AnnotationModel* m;
    std::vector<Feature> fs;
    std::vector<FeatureId> ids;
};

class RemoveFeaturesCmd : public QUndoCommand {
public:
    RemoveFeaturesCmd(AnnotationModel* m, std::vector<FeatureId> ids, const QString& text) : QUndoCommand(text), m(m), ids(std::move(ids)) {}
    void redo() override {
        m->beginEdit();
        fs.clear();
        orders.clear();
        for (FeatureId id : ids) {
            size_t order = 0;
            fs.push_back(m->takeFeature(id, &order));
            orders.push_back(order);
        }
        m->endEdit();
    }
    void undo() override {
        // Reinsert in reverse so recorded positions are valid again.
        m->beginEdit();
        for (size_t i = ids.size(); i-- > 0;) m->insertFeature(fs[i], ids[i], orders[i]);
        m->endEdit();
    }
    AnnotationModel* m;
    std::vector<FeatureId> ids;
    std::vector<Feature> fs;
    std::vector<size_t> orders;
};

class ModifyFeaturesCmd : public QUndoCommand {
public:
    ModifyFeaturesCmd(AnnotationModel* m, std::vector<std::pair<FeatureId, Feature>> edits, const QString& text, int key)
        : QUndoCommand(text), m(m), key(key) {
        for (auto& e : edits) {
            ids.push_back(e.first);
            after.push_back(std::move(e.second));
        }
    }
    void redo() override {
        m->beginEdit();
        before.clear();
        for (size_t i = 0; i < ids.size(); ++i) before.push_back(m->replaceFeature(ids[i], after[i]));
        m->endEdit();
    }
    void undo() override {
        m->beginEdit();
        for (size_t i = ids.size(); i-- > 0;) m->replaceFeature(ids[i], before[i]);
        m->endEdit();
    }
    int id() const override { return key ? 1 : -1; }
    bool mergeWith(const QUndoCommand* other) override {
        const auto* o = static_cast<const ModifyFeaturesCmd*>(other);
        if (o->key != key || o->ids != ids) return false;
        after = o->after;  // keep our `before`
        // Back where it started (e.g. a canceled drag): drop the step.
        bool same = true;
        for (size_t i = 0; i < ids.size() && same; ++i) same = sameFeature(after[i], before[i]);
        setObsolete(same);
        return true;
    }
    static bool sameFeature(const Feature& a, const Feature& b) {
        return a.geomType == b.geomType && a.parts == b.parts && a.properties == b.properties && a.layer == b.layer && a.id == b.id;
    }
    AnnotationModel* m;
    int key;
    std::vector<FeatureId> ids;
    std::vector<Feature> after, before;
};

class RemoveLayerCmd : public QUndoCommand {
public:
    RemoveLayerCmd(AnnotationModel* m, LayerId uid, const QString& text) : QUndoCommand(text), m(m), uid(uid) {}
    void redo() override {
        m->beginEdit();
        const auto& layers = m->m_layers;
        index = size_t(std::find_if(layers.begin(), layers.end(), [this](const Layer& l) { return l.uid == uid; }) - layers.begin());
        saved = layers[index];
        fs.clear();
        for (FeatureId id : saved.features) fs.push_back(m->takeFeature(id));
        {
            QWriteLocker lock(&m->m_lock);
            m->m_layers.erase(m->m_layers.begin() + qsizetype(index));
            if (m->m_active == uid) m->m_active = 0;
        }
        m->notify({}, true, false);
        m->endEdit();
    }
    void undo() override {
        m->beginEdit();
        {
            QWriteLocker lock(&m->m_lock);
            Layer l = saved;
            l.features.clear();
            m->m_layers.insert(m->m_layers.begin() + qsizetype(index), std::move(l));
        }
        for (size_t i = 0; i < fs.size(); ++i) m->insertFeature(fs[i], saved.features[i]);
        m->notify({}, true, false);
        m->endEdit();
    }
    AnnotationModel* m;
    LayerId uid;
    size_t index = 0;
    Layer saved;
    std::vector<Feature> fs;
};

// ---- model ----------------------------------------------------------------

// The area to repaint for a feature. A point's bounds have no size, and
// QRectF calls such a rect null: united() skips it and a null area means
// "repaint everything" (or, in setSelection, nothing). A little padding
// keeps it a real area.
static QRectF dirtyArea(const QRectF& bounds) { return bounds.adjusted(-0.5, -0.5, 0.5, 0.5); }

AnnotationModel::AnnotationModel() = default;

void AnnotationModel::beginEdit() { ++m_editDepth; }

void AnnotationModel::endEdit() {
    if (--m_editDepth > 0) return;
    if (m_classesGrew) {
        m_classesGrew = false;
        emit classesChanged();
    }
    const QRectF dirty = m_editDirty;
    const bool layers = m_editLayers, sel = m_editSel, any = m_editAny;
    m_editDirty = {};
    m_editLayers = m_editSel = m_editAny = false;
    if (!any) return;
    emit changed(dirty);
    if (layers) emit layersChanged();
    emit modified();
    if (sel) emit selectionChanged();
}

void AnnotationModel::notify(const QRectF& dirty, bool layers, bool selection) {
    if (m_editDepth) {
        m_editDirty = m_editAny ? m_editDirty.united(dirty) : dirty;
        m_editLayers = m_editLayers || layers;
        m_editSel = m_editSel || selection;
        m_editAny = true;
        return;
    }
    emit changed(dirty);
    if (layers) emit layersChanged();
    emit modified();
    if (selection) emit selectionChanged();
}

const Layer* AnnotationModel::layer(LayerId uid) const {
    for (const Layer& l : m_layers)
        if (l.uid == uid) return &l;
    return nullptr;
}

Layer* AnnotationModel::layerMut(LayerId uid) {
    for (Layer& l : m_layers)
        if (l.uid == uid) return &l;
    return nullptr;
}

LayerId AnnotationModel::addLayer(Layer l) {
    QWriteLocker lock(&m_lock);
    l.uid = m_nextLayer++;
    if (l.id.isEmpty()) l.id = QStringLiteral("layer_%1").arg(QDateTime::currentMSecsSinceEpoch() + qint64(l.uid));
    l.features.clear();
    m_layers.push_back(std::move(l));
    if (!m_active) m_active = m_layers.back().uid;
    if (!m_batch) {
        emit layersChanged();
        emit modified();
    }
    return m_layers.back().uid;
}

void AnnotationModel::setLayerVisible(LayerId uid, bool on) {
    {
        QWriteLocker lock(&m_lock);
        Layer* l = layerMut(uid);
        if (!l || l->visible == on) return;
        l->visible = on;
    }
    emit changed({});
    emit layersChanged();
    emit modified();
}

void AnnotationModel::setLayerLocked(LayerId uid, bool on) {
    {
        QWriteLocker lock(&m_lock);
        Layer* l = layerMut(uid);
        if (!l || l->locked == on) return;
        l->locked = on;
    }
    emit layersChanged();
    emit modified();
    emit selectionChanged();  // what can be edited changed
}

void AnnotationModel::layerPropertyChanged(bool repaint) {
    if (repaint) emit changed({});
    emit layersChanged();
    emit modified();
}

void AnnotationModel::setLayerName(LayerId uid, const QString& name) {
    {
        QWriteLocker lock(&m_lock);
        Layer* l = layerMut(uid);
        if (!l || l->name == name) return;
        l->name = name;
    }
    layerPropertyChanged(false);
}

void AnnotationModel::setLayerColor(LayerId uid, const QColor& c) {
    {
        QWriteLocker lock(&m_lock);
        Layer* l = layerMut(uid);
        if (!l || !c.isValid() || l->color == c) return;
        l->color = c;
    }
    layerPropertyChanged(true);
}

void AnnotationModel::setLayerOpacity(LayerId uid, double opacity) {
    opacity = std::clamp(opacity, 0.0, 1.0);
    {
        QWriteLocker lock(&m_lock);
        Layer* l = layerMut(uid);
        if (!l || l->opacity == opacity) return;
        l->opacity = opacity;
    }
    layerPropertyChanged(true);
}

void AnnotationModel::setLayerOrder(const std::vector<LayerId>& bottomToTop) {
    {
        QWriteLocker lock(&m_lock);
        std::vector<Layer> out;
        for (LayerId uid : bottomToTop)
            if (Layer* l = layerMut(uid)) out.push_back(std::move(*l)), l->uid = 0;
        for (Layer& l : m_layers)
            if (l.uid) out.push_back(std::move(l));
        if (out.size() != m_layers.size()) return;
        m_layers = std::move(out);
    }
    layerPropertyChanged(true);
}

void AnnotationModel::removeLayer(LayerId uid, const QString& text) {
    if (!layer(uid)) return;
    m_undo.push(new RemoveLayerCmd(this, uid, text));
}

void AnnotationModel::moveToLayer(const std::vector<FeatureId>& ids, LayerId uid, const QString& text) {
    if (!layer(uid)) return;
    std::vector<std::pair<FeatureId, Feature>> edits;
    for (FeatureId id : ids) {
        const Feature* f = feature(id);
        if (!f || f->layer == uid) continue;
        Feature g = *f;
        g.layer = uid;
        edits.emplace_back(id, std::move(g));
    }
    modify(std::move(edits), text);
}

// ---- classes --------------------------------------------------------------

static QJsonArray rgbJson(const QColor& c) { return QJsonArray{c.red(), c.green(), c.blue()}; }

void AnnotationModel::reindexClasses() {
    m_classIndex.clear();
    for (size_t i = 0; i < m_classes.size(); ++i) m_classIndex.insert(m_classes[i].name, int(i));
}

const PathClass* AnnotationModel::pathClass(const QString& name) const {
    auto it = m_classIndex.constFind(name);
    return it == m_classIndex.cend() ? nullptr : &m_classes[size_t(*it)];
}

void AnnotationModel::setClasses(std::vector<PathClass> list) {
    {
        QWriteLocker lock(&m_lock);
        std::vector<PathClass> out;
        QSet<QString> seen;
        for (PathClass& c : list)
            if (!c.name.isEmpty() && !seen.contains(c.name)) {
                seen.insert(c.name);
                out.push_back(std::move(c));
            }
        // Classes the shapes use stay listed.
        for (const PathClass& c : m_classes)
            if (!seen.contains(c.name)) {
                bool used = false;
                for (const auto& [id, f] : m_features)
                    if (f.className() == c.name) {
                        used = true;
                        break;
                    }
                if (used) out.push_back(c);
            }
        m_classes = std::move(out);
        reindexClasses();
    }
    emit changed({});
    emit classesChanged();
}

void AnnotationModel::noteClass(const Feature& f) {
    const QString name = f.className();
    if (name.isEmpty() || m_classIndex.contains(name)) return;
    QColor c = colorFromJson(f.properties.value(QLatin1String("classification")).toObject().value(QLatin1String("color")));
    if (!c.isValid()) c = m_remembered.value(name);
    if (!c.isValid()) {
        static const QColor palette[] = {QColor(200, 0, 0), QColor(150, 200, 150), QColor(160, 90, 160), QColor(0, 0, 180),
                                         QColor(255, 200, 0), QColor(0, 160, 160), QColor(200, 100, 0), QColor(120, 120, 120)};
        c = palette[m_classes.size() % std::size(palette)];
    }
    m_classes.push_back({name, c});
    m_classIndex.insert(name, int(m_classes.size()) - 1);
    m_classesGrew = true;
}

void AnnotationModel::ensureClass(const QString& name, QColor color) {
    if (name.isEmpty() || pathClass(name)) return;
    Feature probe;
    if (color.isValid())
        probe.properties[QStringLiteral("classification")] = QJsonObject{{QStringLiteral("name"), name}, {QStringLiteral("color"), rgbJson(color)}};
    else probe.properties[QStringLiteral("classification")] = QJsonObject{{QStringLiteral("name"), name}};
    {
        QWriteLocker lock(&m_lock);
        noteClass(probe);
    }
    m_classesGrew = false;
    emit classesChanged();
}

// Rewrites the stored classification of the shapes with class `name`
// (not undoable: it goes with an edit to the class list).
static void rewriteClass(std::unordered_map<FeatureId, Feature>& features, const QString& name, const QJsonValue& to) {
    for (auto& [id, f] : features)
        if (f.className() == name) {
            if (to.isNull()) f.properties.remove(QStringLiteral("classification"));
            else f.properties[QStringLiteral("classification")] = to;
        }
}

void AnnotationModel::setClassColor(const QString& name, const QColor& c) {
    {
        QWriteLocker lock(&m_lock);
        auto it = m_classIndex.constFind(name);
        if (it == m_classIndex.cend() || !c.isValid()) return;
        m_classes[size_t(*it)].color = c;
        rewriteClass(m_features, name, QJsonObject{{QStringLiteral("name"), name}, {QStringLiteral("color"), rgbJson(c)}});
    }
    emit changed({});
    emit classesChanged();
    emit modified();
}

void AnnotationModel::renameClass(const QString& from, const QString& to) {
    const PathClass* pc = pathClass(from);
    if (!pc || to.isEmpty() || from == to) return;
    std::vector<FeatureId> ids;
    for (const auto& [id, f] : m_features)
        if (f.className() == from) ids.push_back(id);
    {
        QWriteLocker lock(&m_lock);
        if (m_classIndex.contains(to)) {  // merging into an existing class
            m_classes.erase(m_classes.begin() + m_classIndex.value(from));
        } else {
            m_classes[size_t(m_classIndex.value(from))].name = to;
        }
        reindexClasses();
        if (m_hiddenClasses.remove(from)) m_hiddenClasses.insert(to);
        if (m_currentClass == from) m_currentClass = to;
    }
    if (!ids.empty()) setClassOf(ids, to, tr("Rename class"));
    else emit classesChanged();
}

void AnnotationModel::removeClass(const QString& name) {
    if (!pathClass(name)) return;
    std::vector<FeatureId> ids;
    for (const auto& [id, f] : m_features)
        if (f.className() == name) ids.push_back(id);
    {
        QWriteLocker lock(&m_lock);
        m_classes.erase(m_classes.begin() + m_classIndex.value(name));
        reindexClasses();
        m_hiddenClasses.remove(name);
        if (m_currentClass == name) m_currentClass.clear();
    }
    if (!ids.empty()) setClassOf(ids, QString(), tr("Remove class"));
    emit changed({});
    emit classesChanged();
}

void AnnotationModel::moveClass(int from, int to) {
    const int n = int(m_classes.size());
    if (from < 0 || from >= n || to < 0 || to >= n || from == to) return;
    {
        QWriteLocker lock(&m_lock);
        PathClass c = std::move(m_classes[size_t(from)]);
        m_classes.erase(m_classes.begin() + from);
        m_classes.insert(m_classes.begin() + to, std::move(c));
        reindexClasses();
    }
    emit classesChanged();
}

void AnnotationModel::setClassVisible(const QString& name, bool on) {
    {
        QWriteLocker lock(&m_lock);
        if (on == !m_hiddenClasses.contains(name)) return;
        if (on) m_hiddenClasses.remove(name);
        else m_hiddenClasses.insert(name);
    }
    emit changed({});
    emit classesChanged();
}

void AnnotationModel::setCurrentClass(const QString& name) {
    if (m_currentClass == name) return;
    m_currentClass = name;
    emit classesChanged();
}

void AnnotationModel::applyCurrentClass(Feature& f) const {
    const PathClass* pc = pathClass(m_currentClass);
    if (!pc) return;
    f.properties[QStringLiteral("classification")] = QJsonObject{{QStringLiteral("name"), pc->name}, {QStringLiteral("color"), rgbJson(pc->color)}};
}

void AnnotationModel::setClassOf(const std::vector<FeatureId>& ids, const QString& name, const QString& text) {
    if (!name.isEmpty()) ensureClass(name);
    const PathClass* pc = pathClass(name);
    std::vector<std::pair<FeatureId, Feature>> edits;
    for (FeatureId id : ids) {
        const Feature* f = feature(id);
        if (!f) continue;
        Feature g = *f;
        if (pc) g.properties[QStringLiteral("classification")] = QJsonObject{{QStringLiteral("name"), pc->name}, {QStringLiteral("color"), rgbJson(pc->color)}};
        else g.properties.remove(QStringLiteral("classification"));
        if (g.properties != f->properties) edits.emplace_back(id, std::move(g));
    }
    modify(std::move(edits), text);
}

QColor AnnotationModel::colorOf(const Feature& f) const {
    QColor c = colorFromJson(f.properties.value(QLatin1String("color")));
    if (c.isValid()) return c;
    const QString name = f.className();
    if (!name.isEmpty()) {
        if (const PathClass* pc = pathClass(name)) return pc->color;
        c = colorFromJson(f.properties.value(QLatin1String("classification")).toObject().value(QLatin1String("color")));
        if (c.isValid()) return c;
    }
    const Layer* l = layer(f.layer);
    return l ? l->color : QColor(Qt::red);
}

bool AnnotationModel::shown(const Feature& f) const {
    return m_hiddenClasses.isEmpty() || !m_hiddenClasses.contains(f.className());
}

bool AnnotationModel::isLocked(FeatureId id) const {
    const Feature* f = feature(id);
    if (!f) return false;
    const Layer* l = layer(f->layer);
    return f->locked() || (l && l->locked);
}

LayerId AnnotationModel::currentLayerId() const {
    if (layer(m_active)) return m_active;
    return m_layers.empty() ? 0 : m_layers.back().uid;
}

LayerId AnnotationModel::activeLayer() {
    if (!layer(m_active)) {
        m_active = m_layers.empty() ? 0 : m_layers.back().uid;
        if (!m_active) {
            Layer l;
            l.name = tr("Annotations");
            m_active = addLayer(l);
        }
    }
    return m_active;
}

const Feature* AnnotationModel::feature(FeatureId id) const {
    auto it = m_features.find(id);
    return it == m_features.end() ? nullptr : &it->second;
}

FeatureId AnnotationModel::insertFeature(Feature f, FeatureId id, size_t order) {
    QWriteLocker lock(&m_lock);
    Layer* l = layerMut(f.layer);
    if (!l) l = layerMut(f.layer = activeLayer());
    if (!id) id = m_nextFeature++;
    f.bounds = boundsOf(f);
    noteClass(f);
    const QRectF b = f.bounds;
    m_grid.insert(id, b);
    m_features.emplace(id, std::move(f));
    if (order >= l->features.size()) l->features.push_back(id);
    else l->features.insert(l->features.begin() + qsizetype(order), id);
    if (!m_batch) notify(dirtyArea(b), true, false);  // layers: counts
    return id;
}

Feature AnnotationModel::takeFeature(FeatureId id, size_t* order) {
    QWriteLocker lock(&m_lock);
    auto it = m_features.find(id);
    Q_ASSERT(it != m_features.end());
    Feature f = std::move(it->second);
    m_features.erase(it);
    m_grid.remove(id, f.bounds);
    if (Layer* l = layerMut(f.layer)) {
        auto pos = std::find(l->features.begin(), l->features.end(), id);
        if (order) *order = size_t(pos - l->features.begin());
        if (pos != l->features.end()) l->features.erase(pos);
    }
    const bool wasSelected = m_selSet.erase(id) != 0;
    if (wasSelected) m_selection.erase(std::find(m_selection.begin(), m_selection.end(), id));
    notify(dirtyArea(f.bounds), true, wasSelected);
    return f;
}

Feature AnnotationModel::replaceFeature(FeatureId id, Feature f) {
    QWriteLocker lock(&m_lock);
    auto it = m_features.find(id);
    Q_ASSERT(it != m_features.end());
    Feature old = std::move(it->second);
    if (!layer(f.layer)) f.layer = old.layer;
    f.bounds = boundsOf(f);
    noteClass(f);
    m_grid.remove(id, old.bounds);
    m_grid.insert(id, f.bounds);
    const bool moved = f.layer != old.layer;
    if (moved) {
        if (Layer* l = layerMut(old.layer)) l->features.erase(std::find(l->features.begin(), l->features.end(), id));
        layerMut(f.layer)->features.push_back(id);
    }
    const QRectF dirty = dirtyArea(old.bounds).united(dirtyArea(f.bounds));
    it->second = std::move(f);
    notify(dirty, moved, m_selSet.count(id) != 0);  // selection: e.g. the properties panel's measurements
    return old;

}

FeatureId AnnotationModel::add(Feature f, const QString& text) {
    if (!layer(f.layer)) f.layer = activeLayer();
    if (!f.properties.contains(QLatin1String("created")))
        f.properties[QLatin1String("created")] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    auto* cmd = new AddFeaturesCmd(this, {std::move(f)}, text);
    m_undo.push(cmd);  // runs redo(), which assigns the id
    return cmd->ids[0];
}

std::vector<FeatureId> AnnotationModel::addMany(std::vector<Feature> fs, const QString& text) {
    if (fs.empty()) return {};
    const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    for (Feature& f : fs) {
        if (!layer(f.layer)) f.layer = activeLayer();
        if (!f.properties.contains(QLatin1String("created"))) f.properties[QLatin1String("created")] = now;
    }
    auto* cmd = new AddFeaturesCmd(this, std::move(fs), text);
    m_undo.push(cmd);
    return cmd->ids;
}


void AnnotationModel::remove(const std::vector<FeatureId>& ids, const QString& text) {
    std::vector<FeatureId> live;
    for (FeatureId id : ids)
        if (m_features.count(id)) live.push_back(id);
    if (!live.empty()) m_undo.push(new RemoveFeaturesCmd(this, live, text));
}

void AnnotationModel::modify(std::vector<std::pair<FeatureId, Feature>> edits, const QString& text, int mergeKey) {
    edits.erase(std::remove_if(edits.begin(), edits.end(), [this](const auto& e) { return !m_features.count(e.first); }), edits.end());
    if (!edits.empty()) m_undo.push(new ModifyFeaturesCmd(this, std::move(edits), text, mergeKey));
}

void AnnotationModel::modify(FeatureId id, Feature f, const QString& text, int mergeKey) {
    std::vector<std::pair<FeatureId, Feature>> edits;
    edits.emplace_back(id, std::move(f));
    modify(std::move(edits), text, mergeKey);
}

void AnnotationModel::clear() {
    m_undo.clear();
    {
        QWriteLocker lock(&m_lock);
        m_layers.clear();
        m_features.clear();
        m_grid.clear();
        m_active = 0;
        m_selection.clear();
        m_selSet.clear();
        m_classes.clear();
        m_classIndex.clear();
        m_hiddenClasses.clear();
        m_currentClass.clear();
    }
    emit changed({});
    emit layersChanged();
    emit selectionChanged();
    emit classesChanged();
}

void AnnotationModel::setSelection(std::vector<FeatureId> ids) {
    std::unordered_set<FeatureId> set;
    std::vector<FeatureId> order;
    for (FeatureId id : ids)
        if (m_features.count(id) && set.insert(id).second) order.push_back(id);
    if (order == m_selection) return;
    // Repaint what changed state; with very many (select all), everything.
    constexpr size_t kMaxDirty = 1000;
    QRectF dirty;
    size_t n = 0;
    auto touch = [&](FeatureId id) {
        if (++n > kMaxDirty) return;
        if (const Feature* f = feature(id)) dirty = dirty.united(dirtyArea(f->bounds));
    };
    for (FeatureId id : m_selection)
        if (!set.count(id)) touch(id);
    for (FeatureId id : order)
        if (!m_selSet.count(id)) touch(id);
    {
        QWriteLocker lock(&m_lock);
        m_selection = std::move(order);
        m_selSet = std::move(set);
    }
    if (n > kMaxDirty) emit changed({});
    else if (!dirty.isNull()) emit changed(dirty);
    emit selectionChanged();
}

void AnnotationModel::setSelected(FeatureId id) { setSelection(id ? std::vector<FeatureId>{id} : std::vector<FeatureId>{}); }

void AnnotationModel::toggleSelected(FeatureId id) {
    if (!id) return;
    std::vector<FeatureId> s = m_selection;
    auto it = std::find(s.begin(), s.end(), id);
    if (it != s.end()) s.erase(it);
    else s.push_back(id);
    setSelection(std::move(s));
}

void AnnotationModel::selectAll() {
    std::vector<FeatureId> all;
    for (const Layer& l : m_layers)
        if (l.visible)
            for (FeatureId id : l.features)
                if (shown(m_features.at(id))) all.push_back(id);
    setSelection(std::move(all));
}

void AnnotationModel::invertSelection() {
    std::vector<FeatureId> rest;
    for (const Layer& l : m_layers)
        if (l.visible)
            for (FeatureId id : l.features)
                if (!m_selSet.count(id) && shown(m_features.at(id))) rest.push_back(id);
    setSelection(std::move(rest));
}

std::vector<FeatureId> AnnotationModel::editableSelection() const {
    std::vector<FeatureId> out;
    for (FeatureId id : m_selection)
        if (!isLocked(id)) out.push_back(id);
    return out;
}

std::vector<FeatureId> AnnotationModel::visibleIn(const QRectF& r) const {
    // Drawing order: layers bottom to top, then feature id (ids increase with
    // creation; undo restores a feature under its original id).
    std::unordered_map<LayerId, int> layerRank;
    for (size_t i = 0; i < m_layers.size(); ++i)
        if (m_layers[i].visible) layerRank[m_layers[i].uid] = int(i);
    // Areas, then lines, then points: markers and lines stay on top.
    auto kindRank = [](const Feature& f) { return f.kind() == Feature::Kind::Area ? 0 : f.kind() == Feature::Kind::Line ? 1 : 2; };
    std::vector<std::pair<int, FeatureId>> hits;
    const int layers = int(m_layers.size());
    for (FeatureId id : m_grid.query(r)) {
        const Feature& f = m_features.at(id);
        auto rank = layerRank.find(f.layer);
        if (rank == layerRank.end() || !shown(f)) continue;
        // Points and axis-aligned lines have zero-area bounds: compare edges.
        if (f.bounds.left() <= r.right() && f.bounds.right() >= r.left() && f.bounds.top() <= r.bottom() && f.bounds.bottom() >= r.top())
            hits.push_back({kindRank(f) * layers + rank->second, id});
    }
    std::sort(hits.begin(), hits.end());
    std::vector<FeatureId> out;
    out.reserve(hits.size());
    for (const auto& h : hits) out.push_back(h.second);
    return out;
}

bool AnnotationModel::anyVisibleIn(const QRectF& r) const {
    QReadLocker lock(&m_lock);
    if (!m_grid.anyIn(r)) return false;
    for (FeatureId id : m_grid.query(r)) {
        const Feature& f = m_features.at(id);
        const Layer* l = layer(f.layer);
        if (l && l->visible && shown(f) && f.bounds.left() <= r.right() && f.bounds.right() >= r.left() && f.bounds.top() <= r.bottom() &&
            f.bounds.bottom() >= r.top())
            return true;
    }
    return false;
}

static double segDist2(QPointF p, QPointF a, QPointF b) {
    const QPointF d = b - a;
    const double len2 = d.x() * d.x() + d.y() * d.y();
    double t = len2 > 0 ? ((p.x() - a.x()) * d.x() + (p.y() - a.y()) * d.y()) / len2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    const QPointF q = a + t * d - p;
    return q.x() * q.x() + q.y() * q.y();
}

HitKind hitKind(const Feature& f, QPointF p, double tol, double screenPx) {
    const double tol2 = tol * tol;
    bool inside = false;
    for (const auto& part : f.parts) {
        switch (f.kind()) {
        case Feature::Kind::Point: {
            const QPointF d = part[0][0] - p;
            const double r = std::max(tol, screenPx * f.markerSize() / 2);
            if (d.x() * d.x() + d.y() * d.y() <= r * r) return HitKind::On;
            break;
        }
        case Feature::Kind::Line:
            for (int k = 1; k < part[0].size(); ++k)
                if (segDist2(p, part[0][k - 1], part[0][k]) <= tol2) return HitKind::On;
            break;
        case Feature::Kind::Area: {
            for (const QPolygonF& ring : part)
                for (int k = 0; k < ring.size(); ++k)
                    if (segDist2(p, ring[k], ring[(k + 1) % ring.size()]) <= tol2) return HitKind::On;
            bool in = part[0].containsPoint(p, Qt::OddEvenFill);
            for (size_t h = 1; h < part.size() && in; ++h)
                if (part[h].containsPoint(p, Qt::OddEvenFill)) in = false;
            inside = inside || in;
            break;
        }
        }
    }
    return inside ? HitKind::Inside : HitKind::None;
}

bool hitsFeature(const Feature& f, QPointF p, double tol, double screenPx) { return hitKind(f, p, tol, screenPx) != HitKind::None; }

namespace {
// An area's size, for picking the smallest of those a click is inside.
double areaOf(const Feature& f) {
    double a = 0;
    for (const auto& part : f.parts)
        for (size_t r = 0; r < part.size(); ++r) {
            const QPolygonF& ring = part[r];
            double s = 0;
            for (int k = 0; k < ring.size(); ++k) {
                const QPointF& u = ring[k];
                const QPointF& v = ring[(k + 1) % ring.size()];
                s += u.x() * v.y() - v.x() * u.y();
            }
            a += (r == 0 ? 1 : -1) * std::abs(s) / 2;
        }
    return a;
}
}  // namespace

std::vector<FeatureId> AnnotationModel::hitStack(QPointF p, double tol, double screenPx) const {
    const double reach = std::max(tol, screenPx * Feature::kMaxMarkerSize / 2);
    const std::vector<FeatureId> cand = visibleIn(QRectF(p.x() - reach, p.y() - reach, 2 * reach, 2 * reach));
    struct Hit {
        int group;    // points, lines, area borders, area insides
        double size;  // insides: smallest first
        size_t depth;  // topmost first
        FeatureId id;
    };
    std::vector<Hit> hits;
    for (size_t i = cand.size(); i-- > 0;) {
        const Feature& f = m_features.at(cand[i]);
        const HitKind k = hitKind(f, p, tol, screenPx);
        if (k == HitKind::None) continue;
        const int group = f.kind() == Feature::Kind::Point ? 0 : f.kind() == Feature::Kind::Line ? 1 : k == HitKind::On ? 2 : 3;
        hits.push_back({group, group == 3 ? areaOf(f) : 0, cand.size() - i, cand[i]});
    }
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
        return a.group != b.group ? a.group < b.group : a.size != b.size ? a.size < b.size : a.depth < b.depth;
    });
    std::vector<FeatureId> out;
    out.reserve(hits.size());
    for (const Hit& h : hits) out.push_back(h.id);
    return out;
}

void AnnotationModel::setUmPerPx(double v) {
    {
        QWriteLocker l(&m_lock);
        if (m_umPerPx == v) return;
        m_umPerPx = v;
    }
    emit changed(QRectF());  // measurements' labels
}

FeatureId AnnotationModel::hitTest(QPointF p, double tol, double screenPx) const {
    const std::vector<FeatureId> s = hitStack(p, tol, screenPx);
    return s.empty() ? 0 : s.front();
}


std::vector<FeatureId> AnnotationModel::visibleWithin(const QRectF& r) const {
    std::vector<FeatureId> out;
    for (FeatureId id : visibleIn(r)) {
        const QRectF& b = m_features.at(id).bounds;
        if (b.left() >= r.left() && b.right() <= r.right() && b.top() >= r.top() && b.bottom() <= r.bottom()) out.push_back(id);
    }
    return out;
}

// ---- files ----------------------------------------------------------------

LayerId AnnotationModel::importFeatures(const QJsonArray& feats, const QString& name) {
    Layer l;
    l.name = name;
    const LayerId uid = addLayer(l);
    for (const QJsonValue& v : feats) {
        Feature f;
        QString err;
        if (!featureFromJson(v.toObject(), &f, &err)) {
            qWarning("skipping feature: %s", qPrintable(err));
            continue;
        }
        f.layer = uid;
        insertFeature(std::move(f));
    }
    return uid;
}

LayerId AnnotationModel::importLayerJson(const QJsonObject& o) {
    Layer l;
    l.id = o.value(QLatin1String("id")).toString();
    l.name = o.value(QLatin1String("name")).toString(l.id);
    const QColor c(o.value(QLatin1String("color")).toString());
    if (c.isValid()) l.color = c;
    l.fillOpacity = o.value(QLatin1String("fillOpacity")).toDouble(l.fillOpacity);
    l.strokeWidth = o.value(QLatin1String("strokeWidth")).toDouble(l.strokeWidth);
    l.opacity = o.value(QLatin1String("opacity")).toDouble(l.opacity);
    l.visible = o.value(QLatin1String("visible")).toBool(true);
    l.locked = o.value(QLatin1String("locked")).toBool(false);
    l.type = o.value(QLatin1String("type")).toString(l.type);
    const LayerId uid = addLayer(l);
    // wsi-viewer stores `features` as a FeatureCollection (or a bare array).
    const QJsonValue fv = o.value(QLatin1String("features"));
    const QJsonArray feats = fv.isArray() ? fv.toArray() : fv.toObject().value(QLatin1String("features")).toArray();
    for (const QJsonValue& v : feats) {
        Feature f;
        QString err;
        if (!featureFromJson(v.toObject(), &f, &err)) {
            qWarning("skipping feature: %s", qPrintable(err));
            continue;
        }
        f.layer = uid;
        insertFeature(std::move(f));
    }
    return uid;
}

bool AnnotationModel::importFile(const QString& path, QString* error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = file.errorString();
        return false;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &pe);
    if (doc.isNull()) {
        if (error) *error = pe.errorString();
        return false;
    }
    const QString base = QFileInfo(path).completeBaseName();
    const size_t before = m_features.size(), classesBefore = m_classes.size();
    m_batch = true;
    struct Unbatch { bool& b; ~Unbatch() { b = false; } } unbatch{m_batch};
    if (doc.isArray()) {
        importFeatures(doc.array(), base);  // QuPath "export as array"
    } else {
        const QJsonObject o = doc.object();
        const QString type = o.value(QLatin1String("type")).toString();
        if (o.value(QLatin1String("layers")).isArray()) {
            // Our class list first, so it keeps its order and colors.
            {
                QWriteLocker lock(&m_lock);
                for (const QJsonValue& v : o.value(QLatin1String("classes")).toArray()) {
                    const QJsonObject c = v.toObject();
                    const QString name = c.value(QLatin1String("name")).toString();
                    if (name.isEmpty() || m_classIndex.contains(name)) continue;
                    QColor color(c.value(QLatin1String("color")).toString());
                    if (!color.isValid()) color = m_remembered.value(name, QColor(Qt::gray));
                    m_classes.push_back({name, color});
                    m_classIndex.insert(name, int(m_classes.size()) - 1);
                    if (!c.value(QLatin1String("visible")).toBool(true)) m_hiddenClasses.insert(name);
                    m_classesGrew = true;
                }
            }
            for (const QJsonValue& l : o.value(QLatin1String("layers")).toArray()) importLayerJson(l.toObject());
        } else if (type == QLatin1String("FeatureCollection")) {
            importFeatures(o.value(QLatin1String("features")).toArray(), base);
        } else if (type == QLatin1String("Feature")) {
            importFeatures(QJsonArray{o}, base);
        } else {
            if (error) *error = tr("Not a GeoJSON FeatureCollection or wsi-viewer layer file.");
            return false;
        }
    }
    m_undo.clear();
    m_batch = false;
    emit changed({});
    emit layersChanged();
    emit modified();
    if (m_classesGrew) {
        m_classesGrew = false;
        emit classesChanged();
    }
    // A slide's file can hold just its class list.
    const bool any = m_features.size() > before || m_classes.size() > classesBefore;
    if (!any && error) *error = tr("No usable features in the file.");
    return any;
}

static bool writeJson(const QString& path, const QJsonDocument& doc, QString* error) {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    f.write(doc.toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    return true;
}

bool AnnotationModel::exportGeoJSON(const QString& path, QString* error) const {
    QJsonArray feats;
    for (const Layer& l : m_layers)
        for (FeatureId id : l.features) {
            QJsonObject o = featureToJson(m_features.at(id));
            QJsonObject p = o.value(QLatin1String("properties")).toObject();
            // QuPath reads objectType; give our own features a layer color.
            if (!p.contains(QLatin1String("objectType"))) p[QLatin1String("objectType")] = QStringLiteral("annotation");
            if (!p.contains(QLatin1String("classification")) && !p.contains(QLatin1String("color")))
                p[QLatin1String("color")] = QJsonArray{l.color.red(), l.color.green(), l.color.blue()};
            o[QLatin1String("properties")] = p;
            feats.append(o);
        }
    return writeJson(path, QJsonDocument(QJsonObject{{QStringLiteral("type"), QStringLiteral("FeatureCollection")}, {QStringLiteral("features"), feats}}), error);
}

bool AnnotationModel::exportWsiViewer(const QString& path, QString* error) const {
    return writeJson(path, QJsonDocument(layersJson()), error);
}

QJsonObject AnnotationModel::layersJson() const {
    QJsonArray layers;
    for (const Layer& l : m_layers) {
        QJsonArray feats;
        for (FeatureId id : l.features) feats.append(featureToJson(m_features.at(id)));
        layers.append(QJsonObject{
            {QStringLiteral("id"), l.id},
            {QStringLiteral("name"), l.name},
            {QStringLiteral("color"), l.color.name()},
            {QStringLiteral("fillOpacity"), l.fillOpacity},
            {QStringLiteral("strokeWidth"), l.strokeWidth},
            {QStringLiteral("visible"), l.visible},
            {QStringLiteral("opacity"), l.opacity},
            {QStringLiteral("features"), QJsonObject{{QStringLiteral("type"), QStringLiteral("FeatureCollection")}, {QStringLiteral("features"), feats}}},
            {QStringLiteral("type"), l.type},
        });
        // Ours (wsi-viewer has no lock); only written when set.
        if (l.locked) {
            QJsonObject o = layers.last().toObject();
            o[QStringLiteral("locked")] = true;
            layers.replace(layers.size() - 1, o);
        }
    }

    QJsonObject doc{{QStringLiteral("layers"), layers}};
    // Ours: the slide's class list (order, colors, hidden ones), when it has one.
    if (!m_classes.empty()) {
        QJsonArray classes;
        for (const PathClass& c : m_classes) {
            QJsonObject o{{QStringLiteral("name"), c.name}, {QStringLiteral("color"), c.color.name()}};
            if (m_hiddenClasses.contains(c.name)) o[QStringLiteral("visible")] = false;
            classes.append(o);
        }
        doc[QStringLiteral("classes")] = classes;
    }
    return doc;
}

void AnnotationModel::addSynthetic(int n, const QRectF& area, quint32 seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> ux(area.left(), area.right()), uy(area.top(), area.bottom());
    std::uniform_real_distribution<double> ur(40, 400), jitter(0.7, 1.3);
    Layer l;
    l.name = tr("Synthetic (%1)").arg(n);
    l.color = QColor(0x00, 0xA0, 0xFF);
    const LayerId uid = addLayer(l);
    m_batch = true;
    const QStringList classes{QStringLiteral("Tumor"), QStringLiteral("Stroma"), QStringLiteral("Immune cells")};
    const QList<QColor> colors{QColor(200, 0, 0), QColor(150, 200, 150), QColor(160, 90, 160)};
    for (int i = 0; i < n; ++i) {
        const double cx = ux(rng), cy = uy(rng), r = ur(rng);
        QPolygonF ring;
        for (int k = 0; k < 24; ++k) {
            const double a = 2 * 3.14159265358979323846 * k / 24, rr = r * jitter(rng);
            ring.append(QPointF(cx + std::cos(a) * rr, cy + std::sin(a) * rr));
        }
        ring.append(ring.first());
        Feature f;
        f.geomType = QStringLiteral("Polygon");
        f.parts = {{ring}};
        f.id = QStringLiteral("synthetic_%1").arg(i);
        const int c = i % 3;
        f.properties = QJsonObject{{QStringLiteral("objectType"), QStringLiteral("annotation")},
                                   {QStringLiteral("classification"), QJsonObject{{QStringLiteral("name"), classes[c]},
                                                                                 {QStringLiteral("color"), QJsonArray{colors[c].red(), colors[c].green(), colors[c].blue()}}}}};
        f.layer = uid;
        insertFeature(std::move(f));
    }
    m_batch = false;
    m_undo.clear();
    emit changed({});
    emit layersChanged();
    emit modified();
}

