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
    QColor c = colorFromJson(properties.value(QLatin1String("classification")).toObject().value(QLatin1String("color")));
    if (!c.isValid()) c = colorFromJson(properties.value(QLatin1String("color")));
    return c;
}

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
        ids.resize(fs.size());
        for (size_t i = 0; i < fs.size(); ++i) ids[i] = m->insertFeature(fs[i], ids[i]);
    }
    void undo() override {
        for (size_t i = ids.size(); i-- > 0;) m->takeFeature(ids[i]);
    }
    AnnotationModel* m;
    std::vector<Feature> fs;
    std::vector<FeatureId> ids;
};

class RemoveFeaturesCmd : public QUndoCommand {
public:
    RemoveFeaturesCmd(AnnotationModel* m, std::vector<FeatureId> ids, const QString& text) : QUndoCommand(text), m(m), ids(std::move(ids)) {}
    void redo() override {
        fs.clear();
        orders.clear();
        for (FeatureId id : ids) {
            size_t order = 0;
            fs.push_back(m->takeFeature(id, &order));
            orders.push_back(order);
        }
    }
    void undo() override {
        // Reinsert in reverse so recorded positions are valid again.
        for (size_t i = ids.size(); i-- > 0;) m->insertFeature(fs[i], ids[i], orders[i]);
    }
    AnnotationModel* m;
    std::vector<FeatureId> ids;
    std::vector<Feature> fs;
    std::vector<size_t> orders;
};

// ---- model ----------------------------------------------------------------

AnnotationModel::AnnotationModel() = default;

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
    emit layersChanged();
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
    const QRectF b = f.bounds;
    m_grid.insert(id, b);
    m_features.emplace(id, std::move(f));
    if (order >= l->features.size()) l->features.push_back(id);
    else l->features.insert(l->features.begin() + qsizetype(order), id);
    if (!m_batch) {
        emit changed(b);
        emit layersChanged();  // counts
    }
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
    if (m_selected == id) m_selected = 0;
    emit changed(f.bounds);
    emit layersChanged();
    return f;
}

void AnnotationModel::add(Feature f, const QString& text) {
    if (!layer(f.layer)) f.layer = activeLayer();
    if (!f.properties.contains(QLatin1String("created")))
        f.properties[QLatin1String("created")] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    m_undo.push(new AddFeaturesCmd(this, {std::move(f)}, text));
}

void AnnotationModel::remove(const std::vector<FeatureId>& ids, const QString& text) {
    std::vector<FeatureId> live;
    for (FeatureId id : ids)
        if (m_features.count(id)) live.push_back(id);
    if (!live.empty()) m_undo.push(new RemoveFeaturesCmd(this, live, text));
}

void AnnotationModel::clear() {
    m_undo.clear();
    {
        QWriteLocker lock(&m_lock);
        m_layers.clear();
        m_features.clear();
        m_grid.clear();
        m_active = 0;
        m_selected = 0;
    }
    emit changed({});
    emit layersChanged();
}

void AnnotationModel::setSelected(FeatureId id) {
    if (id == m_selected) return;
    QRectF dirty;
    if (const Feature* f = feature(m_selected)) dirty = f->bounds;
    {
        QWriteLocker lock(&m_lock);
        m_selected = id;
    }
    if (const Feature* f = feature(id)) dirty = dirty.isNull() ? f->bounds : dirty.united(f->bounds);
    if (!dirty.isNull()) emit changed(dirty);
}

std::vector<FeatureId> AnnotationModel::visibleIn(const QRectF& r) const {
    // Drawing order: layers bottom to top, then feature id (ids increase with
    // creation; undo restores a feature under its original id).
    std::unordered_map<LayerId, int> layerRank;
    for (size_t i = 0; i < m_layers.size(); ++i)
        if (m_layers[i].visible) layerRank[m_layers[i].uid] = int(i);
    std::vector<std::pair<int, FeatureId>> hits;
    for (FeatureId id : m_grid.query(r)) {
        const Feature& f = m_features.at(id);
        auto rank = layerRank.find(f.layer);
        if (rank == layerRank.end()) continue;
        // Points and axis-aligned lines have zero-area bounds: compare edges.
        if (f.bounds.left() <= r.right() && f.bounds.right() >= r.left() && f.bounds.top() <= r.bottom() && f.bounds.bottom() >= r.top())
            hits.push_back({rank->second, id});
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
        if (l && l->visible && f.bounds.left() <= r.right() && f.bounds.right() >= r.left() && f.bounds.top() <= r.bottom() &&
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

FeatureId AnnotationModel::hitTest(QPointF p, double tol) const {
    const std::vector<FeatureId> cand = visibleIn(QRectF(p.x() - tol, p.y() - tol, 2 * tol, 2 * tol));
    const double tol2 = tol * tol;
    for (size_t i = cand.size(); i-- > 0;) {  // topmost first
        const Feature& f = m_features.at(cand[i]);
        for (const auto& part : f.parts) {
            switch (f.kind()) {
            case Feature::Kind::Point: {
                const QPointF d = part[0][0] - p;
                if (d.x() * d.x() + d.y() * d.y() <= tol2) return cand[i];
                break;
            }
            case Feature::Kind::Line:
                for (int k = 1; k < part[0].size(); ++k)
                    if (segDist2(p, part[0][k - 1], part[0][k]) <= tol2) return cand[i];
                break;
            case Feature::Kind::Area: {
                bool inside = part[0].containsPoint(p, Qt::OddEvenFill);
                for (size_t h = 1; h < part.size() && inside; ++h)
                    if (part[h].containsPoint(p, Qt::OddEvenFill)) inside = false;
                if (inside) return cand[i];
                for (const QPolygonF& ring : part)
                    for (int k = 0; k < ring.size(); ++k)
                        if (segDist2(p, ring[k], ring[(k + 1) % ring.size()]) <= tol2) return cand[i];
                break;
            }
            }
        }
    }
    return 0;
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
    const size_t before = m_features.size();
    m_batch = true;
    struct Unbatch { bool& b; ~Unbatch() { b = false; } } unbatch{m_batch};
    if (doc.isArray()) {
        importFeatures(doc.array(), base);  // QuPath "export as array"
    } else {
        const QJsonObject o = doc.object();
        const QString type = o.value(QLatin1String("type")).toString();
        if (o.value(QLatin1String("layers")).isArray()) {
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
    if (m_features.size() == before && error) *error = tr("No usable features in the file.");
    return m_features.size() > before;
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
            // QuPath reads objectType; give our own features a layer colour.
            if (!p.contains(QLatin1String("objectType"))) p[QLatin1String("objectType")] = QStringLiteral("annotation");
            if (!p.contains(QLatin1String("classification")) && !p.contains(QLatin1String("color")))
                p[QLatin1String("color")] = QJsonArray{l.color.red(), l.color.green(), l.color.blue()};
            o[QLatin1String("properties")] = p;
            feats.append(o);
        }
    return writeJson(path, QJsonDocument(QJsonObject{{QStringLiteral("type"), QStringLiteral("FeatureCollection")}, {QStringLiteral("features"), feats}}), error);
}

bool AnnotationModel::exportWsiViewer(const QString& path, QString* error) const {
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
    }
    return writeJson(path, QJsonDocument(QJsonObject{{QStringLiteral("layers"), layers}}), error);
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
}
