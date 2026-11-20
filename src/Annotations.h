// Annotation model: GeoJSON features in level-0 pixel coordinates, grouped
// in layers, with a uniform-grid spatial index and undoable edits.
//
// Formats (no new format of our own):
//  - GeoJSON FeatureCollection, QuPath conventions (properties.objectType,
//    properties.classification {name, color:[r,g,b]}); this is what we export
//    for interchange.
//  - wsi-viewer's layer file: {"layers":[{id, name, color, fillOpacity,
//    strokeWidth, visible, opacity, type, features}]}, read and written as-is.
// Feature properties we don't interpret (measurements, etc.) round-trip
// unchanged. Features we create follow wsi-viewer: id "<tool>_<ms>",
// properties name/created, arrows are LineStrings with type "arrow", circles
// are 32-point polygons with a radius property.
#pragma once

#include <QColor>
#include <QJsonObject>
#include <QObject>
#include <QPolygonF>
#include <QReadWriteLock>
#include <QRectF>
#include <QString>
#include <QUndoStack>

#include <unordered_map>
#include <unordered_set>
#include <vector>

using FeatureId = quint64;  // internal handle, stable for the session
using LayerId = quint64;

struct Feature {
    // GeoJSON geometry type: Point, MultiPoint, LineString, MultiLineString,
    // Polygon or MultiPolygon. `parts` holds one entry per single geometry
    // (one for non-Multi types), each a list of rings: a Point is one ring of
    // one vertex, a LineString one ring, a Polygon its exterior then holes.
    QString geomType;
    std::vector<std::vector<QPolygonF>> parts;
    QString id;               // GeoJSON id (may be empty)
    QJsonObject properties;   // everything else, preserved
    LayerId layer = 0;
    QRectF bounds;            // of all vertices; computed by the model

    enum class Kind { Point, Line, Area };
    Kind kind() const;
    bool isArrow() const;
    QString name() const;
    QString className() const;
    // Classification colour (QuPath), else properties.color, else invalid.
    QColor ownColor() const;
};

struct Layer {
    LayerId uid = 0;
    QString id, name;
    QColor color = QColor(0xFF, 0x00, 0x00);
    double fillOpacity = 0.3;
    double strokeWidth = 2;
    double opacity = 1;
    bool visible = true;
    QString type = QStringLiteral("canvas");  // wsi-viewer renderer hint, preserved
    std::vector<FeatureId> features;          // drawing order
};

// Uniform grid over level-0 space; features are listed in every cell their
// bounds touch.
class SpatialGrid {
public:
    explicit SpatialGrid(double cell = 1024) : m_cell(cell) {}
    void insert(FeatureId id, const QRectF& r);
    void remove(FeatureId id, const QRectF& r);
    void clear() { m_cells.clear(); }
    // Ids whose cells intersect r (a superset; check bounds), unordered, unique.
    std::vector<FeatureId> query(const QRectF& r) const;
    bool anyIn(const QRectF& r) const;

private:
    template <typename F> void forCells(const QRectF& r, F f) const;
    double m_cell;
    std::unordered_map<qint64, std::vector<FeatureId>> m_cells;
};

class AnnotationModel : public QObject {
    Q_OBJECT
public:
    AnnotationModel();

    QUndoStack* undoStack() { return &m_undo; }

    // Edits happen on the GUI thread under the write lock. Other threads
    // (annotation tile painters) must hold the read lock while reading;
    // the GUI thread can read without it.
    QReadWriteLock& lock() const { return m_lock; }

    // Layers (bottom to top).
    const std::vector<Layer>& layers() const { return m_layers; }
    const Layer* layer(LayerId uid) const;
    LayerId addLayer(Layer l);          // not undoable
    void setLayerVisible(LayerId uid, bool on);
    LayerId activeLayer();              // creates "Annotations" if there are none
    void setActiveLayer(LayerId uid) { m_active = uid; }

    const Feature* feature(FeatureId id) const;
    size_t featureCount() const { return m_features.size(); }

    // Undoable edits.
    void add(Feature f, const QString& text);
    void remove(const std::vector<FeatureId>& ids, const QString& text);
    void clear();  // everything; not undoable (clears the stack)

    // Visible features whose bounds intersect r, in drawing order.
    std::vector<FeatureId> visibleIn(const QRectF& r) const;
    bool anyVisibleIn(const QRectF& r) const;
    // Topmost visible feature at p within tol (level-0 px), or 0.
    FeatureId hitTest(QPointF p, double tol) const;

    // Files. Import adds layers (undo stack cleared); returns false + error.
    bool importFile(const QString& path, QString* error);
    bool exportGeoJSON(const QString& path, QString* error) const;    // QuPath-compatible
    bool exportWsiViewer(const QString& path, QString* error) const;  // wsi-viewer layers

    // Synthetic polygons for benchmarks, scattered over `area`.
    void addSynthetic(int n, const QRectF& area, quint32 seed = 1);

    // Selection (not part of the document).
    FeatureId selected() const { return m_selected; }
    void setSelected(FeatureId id);

signals:
    // Something in `area` (level-0 px; null = everywhere) needs repainting.
    void changed(QRectF area);
    void layersChanged();

private:
    friend class AddFeaturesCmd;
    friend class RemoveFeaturesCmd;
    FeatureId insertFeature(Feature f, FeatureId id = 0, size_t order = size_t(-1));
    Feature takeFeature(FeatureId id, size_t* order = nullptr);
    Layer* layerMut(LayerId uid);
    LayerId importLayerJson(const QJsonObject& o);
    LayerId importFeatures(const QJsonArray& feats, const QString& name);

    QUndoStack m_undo;
    mutable QReadWriteLock m_lock{QReadWriteLock::Recursive};
    std::vector<Layer> m_layers;
    std::unordered_map<FeatureId, Feature> m_features;
    SpatialGrid m_grid;
    FeatureId m_nextFeature = 1;
    LayerId m_nextLayer = 1;
    LayerId m_active = 0;
    FeatureId m_selected = 0;
    bool m_batch = false;  // bulk load: one changed() at the end
};

// GeoJSON <-> Feature.
bool featureFromJson(const QJsonObject& o, Feature* f, QString* error);
QJsonObject featureToJson(const Feature& f);
QString newFeatureId(const QString& tool);
