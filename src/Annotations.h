// Annotation model: GeoJSON features in level-0 pixel coordinates, grouped
// in layers, with a uniform-grid spatial index and undoable edits.
//
// The document is wsi-annotations' canonical model, spec 1.0 (its model.md):
// wsi-viewer's layer list plus a class list, colors "#rrggbb". Files in other
// formats (GeoJSON, QuPath, Aperio, NDPA, ASAP, ...) are read and written
// through the library (AnnotationIO). A class's color lives only in the class
// list (a feature's classification is just {name}); a class may have none,
// and its features then take their layer's. Locking follows QuPath
// (properties.isLocked); layers add a "locked" flag. Whatever we don't
// interpret is kept: feature properties (measurements, a vendor's block), a
// class's codes, a layer's provenance, and unknown class, layer and document
// keys. Features we create follow wsi-viewer: id "<tool>_<ms>", properties
// name/created, arrows are LineStrings with type "arrow", circles are
// polygons with a radius property.
#pragma once

#include <QColor>
#include <QJsonObject>
#include <QObject>
#include <QPolygonF>
#include <QHash>
#include <QReadWriteLock>
#include <QSet>
#include <QRectF>
#include <QString>
#include <QUndoStack>

#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "AnnotationIO.h"

class DisplayCache;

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
    // A measurement: a line drawn with end ticks and its length.
    bool isMeasure() const;
    QString name() const;
    QString className() const;
    // The feature's own color (properties.color, as QuPath's object
    // color), else invalid.
    QColor ownColor() const;
    // QuPath's properties.isLocked.
    bool locked() const;

    // Per-shape style, in screen px (other apps ignore these properties):
    // a point's marker (properties.markerShape, markerSize = its diameter)
    // and an arrow's head (properties.arrowSize = its length). The limits
    // keep them within SlideView::slideLayerMargin of the shape.
    enum class Marker { Circle, Square, Diamond, Cross };
    static constexpr double kDefaultMarkerSize = 10, kMinMarkerSize = 4, kMaxMarkerSize = 24;
    static constexpr double kDefaultArrowSize = 15, kMinArrowSize = 4, kMaxArrowSize = 30;
    Marker markerShape() const;
    double markerSize() const;
    double arrowSize() const;
    // Fill opacity, 0-1: the shape's own (properties.fillOpacity, the spec's
    // per-feature override; 0 is an outline only), else its layer's.
    double fillOpacity(double layerFill) const;
    static QString markerName(Marker m);  // as stored: "circle", "square", ...
    static Marker markerFromName(const QString& s);
};

// A class (QuPath's PathClass / classification): a shape's meaning, which
// gives it its color unless the shape has its own.
struct PathClass {
    QString name;
    QColor color;  // invalid: none, so its shapes take their layer's
    // Every other key the document gave it (category, code, modifiers, and
    // ones we don't know), written back as they came.
    QJsonObject extra;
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
    // Every other key the document gave it (provenance, a vendor's block,
    // and ones we don't know), written back as they came.
    QJsonObject extra;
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
    ~AnnotationModel() override;

    QUndoStack* undoStack() { return &m_undo; }

    // Edits happen on the GUI thread under the write lock. Other threads
    // (annotation tile painters) must hold the read lock while reading;
    // the GUI thread can read without it.
    QReadWriteLock& lock() const { return m_lock; }
    // Display copies of big area shapes for the tile painters (see
    // DisplayCache.h); dropped here whenever a shape changes.
    DisplayCache& displayCache() const { return *m_display; }

    // The slide's µm per level-0 px (0 when unknown), for measurements'
    // labels. Read under the lock by the tile painters.
    void setUmPerPx(double v);
    double umPerPx() const { return m_umPerPx; }
    // The open slide's geometry, for formats in physical units (NDPA) and the
    // document's slide block; none when no slide is open.
    void setSlideGeometry(std::optional<annio::SlideGeometry> g) { m_slideGeometry = std::move(g); }
    const std::optional<annio::SlideGeometry>& slideGeometry() const { return m_slideGeometry; }

    // Layers (bottom to top).
    const std::vector<Layer>& layers() const { return m_layers; }
    const Layer* layer(LayerId uid) const;
    LayerId addLayer(Layer l);          // not undoable
    void setLayerVisible(LayerId uid, bool on);
    void setLayerLocked(LayerId uid, bool on);
    void setLayerName(LayerId uid, const QString& name);
    void setLayerColor(LayerId uid, const QColor& c);
    void setLayerOpacity(LayerId uid, double opacity);  // 0-1, the whole layer
    // Reorders the layers (bottom to top); uids not listed keep their place
    // after the listed ones.
    void setLayerOrder(const std::vector<LayerId>& bottomToTop);
    // Removes a layer and its shapes, undoably.
    void removeLayer(LayerId uid, const QString& text);
    // Moves shapes to another layer (on top of it), undoably.
    void moveToLayer(const std::vector<FeatureId>& ids, LayerId uid, const QString& text);
    LayerId activeLayer();              // creates "Annotations" if there are none
    void setActiveLayer(LayerId uid) { m_active = uid; }
    // The layer new shapes go to, without creating one (0 if there are none).
    LayerId currentLayerId() const;

    // The slide's classes, in the order the user keeps them: empty to start,
    // then the classes added by hand and those found on shapes that come in
    // (files, paste, undo), with the shape's color. Saved with the slide's
    // annotations (layersJson's "classes"); clear() empties it. Edits to the
    // list aren't undoable; the shapes they change are.
    const std::vector<PathClass>& classes() const { return m_classes; }
    // Colors the app remembers for class names (from other slides): a class
    // added without a color of its own takes the remembered one.
    const QHash<QString, QColor>& rememberedColors() const { return m_remembered; }
    void setRememberedColors(QHash<QString, QColor> colors) { m_remembered = std::move(colors); }
    const PathClass* pathClass(const QString& name) const;
    void setClasses(std::vector<PathClass> list);
    // Adds `name` if it's new (with `color`, else the remembered one, else
    // the next palette color).
    void ensureClass(const QString& name, QColor color = {});
    // An invalid color clears it: the class's shapes then take their layer's.
    void setClassColor(const QString& name, const QColor& c);
    void renameClass(const QString& from, const QString& to);  // and its shapes
    void removeClass(const QString& name);                     // its shapes become unclassified
    void moveClass(int from, int to);
    // Hidden classes aren't drawn or picked; "" is the unclassified shapes.
    bool classVisible(const QString& name) const { return !m_hiddenClasses.contains(name); }
    void setClassVisible(const QString& name, bool on);
    // The class new shapes get ("" for none).
    QString currentClass() const { return m_currentClass; }
    void setCurrentClass(const QString& name);
    void applyCurrentClass(Feature& f) const;
    // Sets (or with "", clears) the class of these shapes: one undo step.
    void setClassOf(const std::vector<FeatureId>& ids, const QString& name, const QString& text);
    // The color a shape is drawn in: its own, else its class's (when the
    // class has one), else its layer's.
    QColor colorOf(const Feature& f) const;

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

    // Visible features whose bounds intersect r, in drawing order: areas,
    // then lines, then points (so markers and lines stay on top), each by
    // layer from the bottom, then by id.
    std::vector<FeatureId> visibleIn(const QRectF& r) const;
    bool anyVisibleIn(const QRectF& r) const;
    // The visible features at p within tol (level-0 px), best pick first:
    // points, lines, areas whose border is within tol (each topmost first),
    // then areas p is inside, smallest first, so what's on or inside
    // something bigger can still be clicked. With `screenPx` (level-0 px per
    // screen px), a point counts as hit anywhere on its marker.
    std::vector<FeatureId> hitStack(QPointF p, double tol, double screenPx = 0) const;
    // The first of hitStack, or 0.
    FeatureId hitTest(QPointF p, double tol, double screenPx = 0) const;
    // Visible features entirely inside r, in drawing order.
    std::vector<FeatureId> visibleWithin(const QRectF& r) const;

    // Files. Import reads any format wsi-annotations knows and adds its
    // layers and classes (undo stack cleared); returns false + error. What
    // the reader changed or skipped goes to `issues`.
    bool importFile(const QString& path, QString* error, QList<annio::Note>* issues = nullptr);
    // Adds a canonical document's classes and layers, and keeps its other
    // keys (those already kept win). False when it added nothing.
    bool importDocument(const QJsonObject& doc);
    // Writes the document as `format`; what the format couldn't hold goes
    // to `drops`.
    bool exportFile(const QString& path, annio::Format format, QString* error, QList<annio::Note>* drops = nullptr) const;
    // The canonical document (spec 1.0): everything we model and everything
    // we kept, so autosave uses it too.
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
    void classesChanged();
    void selectionChanged();
    // The document changed (features or layers): time to autosave.
    void modified();

private:
    friend class AddFeaturesCmd;
    friend class RemoveFeaturesCmd;
    friend class ModifyFeaturesCmd;
    friend class RemoveLayerCmd;
    // Adds a shape's class to the list if it's new, and takes any color off
    // its classification.
    void noteClass(Feature& f);
    // Adds `name` if it's new: with `c`, else the remembered color, else the
    // next palette color.
    void noteClass(const QString& name, QColor c);
    void layerPropertyChanged(bool repaint);
    bool shown(const Feature& f) const;  // layer and class visible
    Feature replaceFeature(FeatureId id, Feature f);
    // Undo commands bracket their changes so signals go out once, at the end.
    void beginEdit();
    void endEdit();
    void notify(const QRectF& dirty, bool layers, bool selection);
    FeatureId insertFeature(Feature f, FeatureId id = 0, size_t order = size_t(-1));
    Feature takeFeature(FeatureId id, size_t* order = nullptr);
    Layer* layerMut(LayerId uid);
    LayerId importLayerJson(const QJsonObject& o);

    QUndoStack m_undo;
    mutable QReadWriteLock m_lock{QReadWriteLock::Recursive};
    double m_umPerPx = 0;
    std::optional<annio::SlideGeometry> m_slideGeometry;
    QJsonObject m_docExtra;  // the document's keys we don't model (its slide block, ...)
    std::vector<Layer> m_layers;
    std::unordered_map<FeatureId, Feature> m_features;
    std::unique_ptr<DisplayCache> m_display;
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
    std::vector<PathClass> m_classes;
    QHash<QString, int> m_classIndex;  // name -> index in m_classes (read by painters, under the lock)
    QSet<QString> m_hiddenClasses;
    QString m_currentClass;
    QHash<QString, QColor> m_remembered;
    bool m_classesGrew = false;
    void reindexClasses();

};

// Whether p (level-0 px) is on or inside f, within tol (or, for a point
// and nonzero screenPx, its marker; see AnnotationModel::hitTest).
bool hitsFeature(const Feature& f, QPointF p, double tol, double screenPx = 0);
// How: not at all, on it (a point's marker, a line, an area's border), or
// inside an area.
enum class HitKind { None, On, Inside };
HitKind hitKind(const Feature& f, QPointF p, double tol, double screenPx = 0);

// GeoJSON <-> Feature.

bool featureFromJson(const QJsonObject& o, Feature* f, QString* error);
QJsonObject featureToJson(const Feature& f);
QString newFeatureId(const QString& tool);
