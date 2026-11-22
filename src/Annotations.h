// Annotation model: GeoJSON features in level-0 pixel coordinates, grouped
// in layers, with a uniform-grid spatial index and undoable edits.
//
// Formats (no new format of our own):
//  - GeoJSON FeatureCollection, QuPath conventions (properties.objectType,
//    properties.classification {name, color:[r,g,b]}); this is what we export
//    for interchange.
//  - wsi-viewer's layer file: {"layers":[{id, name, color, fillOpacity,
//    strokeWidth, visible, opacity, type, features}]}, read and written as-is.
// Locking follows QuPath (properties.isLocked); layers add a "locked" flag.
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
    // The feature's own colour (properties.color, as QuPath's object
    // colour), else its classification's colour, else invalid.
    QColor ownColor() const;
    // QuPath's properties.isLocked.
    bool locked() const;
};

struct Layer {
    LayerId uid = 0;
    QString id, name;
    QColor color = QColor(0xFF, 0x00, 0x00);
    double fillOpacity = 0.3;
    double strokeWidth = 2;
    double opacity = 1;
    bool visible = true;
    bool locked = false;  // its features can't be edited or deleted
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
    void setLayerLocked(LayerId uid, bool on);
    LayerId activeLayer();              // creates "Annotations" if there are none
    void setActiveLayer(LayerId uid) { m_active = uid; }

    const Feature* feature(FeatureId id) const;
    size_t featureCount() const { return m_features.size(); }

    // Locked itself or in a locked layer: can be selected and measured, but
    // not edited or deleted.
    bool isLocked(FeatureId id) const;

    // Undoable edits.
    FeatureId add(Feature f, const QString& text);  // returns the new id
    std::vector<FeatureId> addMany(std::vector<Feature> fs, const QString& text);  // one undo step

    void remove(const std::vector<FeatureId>& ids, const QString& text);
    // Replaces features' geometry, properties and/or layer, keeping their
    // ids and drawing order (a feature moved to another layer goes on top of
    // it). Successive edits with the same non-zero `mergeKey` and the same
    // features become one undo step (e.g. the steps of a drag).
    void modify(std::vector<std::pair<FeatureId, Feature>> edits, const QString& text, int mergeKey = 0);
    void modify(FeatureId id, Feature f, const QString& text, int mergeKey = 0);
    void clear();  // everything; not undoable (clears the stack)

    // Visible features whose bounds intersect r, in drawing order.
    std::vector<FeatureId> visibleIn(const QRectF& r) const;
    bool anyVisibleIn(const QRectF& r) const;
    // Topmost visible feature at p within tol (level-0 px), or 0.
    FeatureId hitTest(QPointF p, double tol) const;
    // Visible features entirely inside r, in drawing order.
    std::vector<FeatureId> visibleWithin(const QRectF& r) const;

    // Files. Import adds layers (undo stack cleared); returns false + error.
    bool importFile(const QString& path, QString* error);
    bool exportGeoJSON(const QString& path, QString* error) const;    // QuPath-compatible
    bool exportWsiViewer(const QString& path, QString* error) const;  // wsi-viewer layers
    // The wsi-viewer layer document ({"layers": [...]}); keeps everything we
    // model, so autosave uses it too.
    QJsonObject layersJson() const;

    // Synthetic polygons for benchmarks, scattered over `area`.
    void addSynthetic(int n, const QRectF& area, quint32 seed = 1);

    // Selection (not part of the document, not undoable), in the order the
    // features were selected: operations such as subtract treat the first
    // one specially.
    const std::vector<FeatureId>& selection() const { return m_selection; }
    FeatureId selected() const { return m_selection.empty() ? 0 : m_selection.front(); }
    bool isSelected(FeatureId id) const { return m_selSet.count(id) != 0; }
    void setSelection(std::vector<FeatureId> ids);
    void setSelected(FeatureId id);  // just this one (0 = none)
    void toggleSelected(FeatureId id);
    void selectAll();                // everything in the visible layers
    void invertSelection();  // the shapes in visible layers that aren't selected
    // The selected features that can be edited (not locked).
    std::vector<FeatureId> editableSelection() const;

signals:
    // Something in `area` (level-0 px; null = everywhere) needs repainting.
    void changed(QRectF area);
    void layersChanged();
    void selectionChanged();
    // The document changed (features or layers): time to autosave.
    void modified();

private:
    friend class AddFeaturesCmd;
    friend class RemoveFeaturesCmd;
    friend class ModifyFeaturesCmd;
    Feature replaceFeature(FeatureId id, Feature f);
    // Undo commands bracket their changes so signals go out once, at the end.
    void beginEdit();
    void endEdit();
    void notify(const QRectF& dirty, bool layers, bool selection);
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
    std::vector<FeatureId> m_selection;
    std::unordered_set<FeatureId> m_selSet;  // read by painter threads (under the lock)
    bool m_batch = false;  // bulk load: one changed() at the end
    int m_editDepth = 0;
    QRectF m_editDirty;
    bool m_editAny = false, m_editLayers = false, m_editSel = false;

};

// Whether p (level-0 px) is on or inside f, within tol.
bool hitsFeature(const Feature& f, QPointF p, double tol);

// GeoJSON <-> Feature.

bool featureFromJson(const QJsonObject& o, Feature* f, QString* error);
QJsonObject featureToJson(const Feature& f);
QString newFeatureId(const QString& tool);
