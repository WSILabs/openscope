// Annotation model, file formats and drawing tools.
//
// The tool tests drive a real SlideView with synthetic mouse events; they
// need a slide (OPENSCOPE_TEST_SLIDE=path) and are skipped without one.
#include <QElapsedTimer>
#include <thread>
#include <QJsonArray>
#include <cmath>
#include <QJsonDocument>
#include <QJsonObject>
#include <QGroupBox>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QPlainTextEdit>
#include <QImageWriter>
#include <QTemporaryDir>
#include <QTest>
#include <QSet>
#include <QDirIterator>
#include <QRegularExpression>
#include <QMainWindow>
#include <QWindow>
#include <QAction>

#include <QClipboard>
#include <QDir>
#include <QFileInfo>
#include <QWheelEvent>
#include <QGuiApplication>
#include <QStandardPaths>

#include "AboutDialog.h"
#include "ChannelProbe.h"
#include "GpuMemory.h"
#include "ChannelsPanel.h"
#include "LayerClassPanels.h"
#include <QTreeWidget>
#include <numeric>
#include <QLineEdit>
#include <QTabWidget>
#include <QTableWidget>
#include <QStyleHints>
#include "AnnotationTools.h"
#include "Annotations.h"
#include "PropertiesPanel.h"
#include "AppPaths.h"
#include "DisplayCache.h"
#include "Autosave.h"
#include "Extract.h"
#include "ExtractDialog.h"
#include "Snapshot.h"
#include "SnapshotDialog.h"
#include <QRadioButton>
#include "Geometry.h"
#include "Operations.h"
#include "RecentTools.h"
#include "ImageSource.h"
#include "Slide.h"
#include "SlideGallery.h"
#include "MainWindow.h"
#include "wsireader.h"
#include "SlideInfoDialog.h"
#include "Tissue.h"
#include "Sam.h"
#include "Wand.h"
#include "LabelOrientation.h"
#include "SlideView.h"
#include "TissueDialog.h"
#include "ToolOptionsBar.h"

#include <QCheckBox>
#include <QTextBrowser>
#include <QToolButton>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPainter>
#include <QSettings>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QThreadPool>
#include <mutex>

namespace {

QString writeFile(const QTemporaryDir& dir, const QString& name, const QJsonDocument& doc) {
    const QString path = dir.filePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.write(doc.toJson());
    return path;
}

QJsonDocument readFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(f.readAll());
}

// Wraps one element in an array (QJsonArray{QJsonArray{...}} with a single
// element is a copy, not nesting).
QJsonArray wrap(const QJsonArray& a) {
    QJsonArray o;
    o.append(a);
    return o;
}

QJsonObject square(double x, double y, double s, const QJsonObject& props = {}, const QString& id = {}) {
    QJsonObject o{{"type", "Feature"},
                  {"geometry", QJsonObject{{"type", "Polygon"},
                                           {"coordinates", wrap(QJsonArray{QJsonArray{x, y}, QJsonArray{x + s, y}, QJsonArray{x + s, y + s},
                                                                           QJsonArray{x, y + s}, QJsonArray{x, y}})}}},
                  {"properties", props}};
    if (!id.isEmpty()) o["id"] = id;
    return o;
}

// A brush diameter in screen px.
void setBrush(AnnotationTool& tool, double px) {
    ToolOptions o = tool.options();
    o.brushFixedUm = false;
    o.brushPx = px;
    tool.setOptions(o);
}

}  // namespace

class TestAnnotations : public QObject {
    Q_OBJECT
private slots:
    void extractArguments();
    void extractParse();
    void extractAnnotations();
    void extractRun();
    void extractDialog();
    void extractStitched();
    void snapshotGeometry();
    void snapshotRender();
    void snapshotDialog();
    void slideFolderScan();
    void slideThumbnail();
    void galleryUsesOpenSlide();
    void openInBackground();
    void convertSlide();
    void indexInBackground();
    void indexCacheOnDisk();
    void galleryPreIndex();
    void viewRotation();
    void fluorescenceSlide();
    void fluorescenceView();
    void channelsPanel();
    void galleryChannelThumbnails();
    void visibilityEyes();
    void gpuMemoryCap();
    void mrxsThumbnailSeams();
    void labelOrientation();
    void labelOrientationSet();
    void galleryTiming();
    void tissueCore();
    void tissueRefine();
    void tissueSlide();
    void tissueDialog();
    void wandCore();
    void wandTool();
    void aboutDialog();
    void samCore();
    void samTool();
    void toolOptionsTyping();
    void manyHoles();
    void displayCache();
    void quPathRoundTrip();
    void wsiViewerRoundTrip();
    void rejectsNonGeoJson();
    void keepsUnknownKeys();
    void turnedShapeHint();
    void classWithoutColor();
    void aperioRoundTrip();
    void ndpaNeedsSlide();
    void exportReportsDrops();
    void sidecars();
    void ndpiSlideCenterOffset();
    void undoRedo();
    void hitTest();
    void drawingOrderAndVisibility();
    void negativeCoordinates();
    void geometryBooleans();
    void recentTools();
    void slideInfo();
    void plainImages();
    void geometryOffsetSimplify();
    void operationsCombine();
    void operationsShape();
    void operationsSplit();
    void modifyUndo();
    void multiSelect();
    void pointRepaintArea();
    void invertSelection();
    void classes();
    void classListPerSlide();
    void layerEdits();
    void currentClassOnNewShapes();
    void locking();
    void autosaveRoundTrip();
    void portableMode();
    void vertexEdits();
    void canceledEditLeavesNoUndo();

    void tools_data();
    void tools();
    void polygonTool();
    void selectAndDelete();
    void multiSelectTool();
    void vertexHandles();
    void moveAndNudge();
    void resizeRectAndCircle();
    void squareAndEllipse();
    void transformBox();
    void clipboard();
    void boxAndLassoSelect();
    void vertexSelection();
    void addSubtractClip();
    void brushAndEraser();
    void nudgeBorder();
    void penRedraw();
    void wheelZoom();
    void zoomLimits();
    void escapeReachesWindow();
    void hitPriority();
    void clickSteppingDown();
    void escapeToSelect();
    void measurePaint();
    void pointAndArrowStyle();
    void shapeFill();
    void toolOptionsPages();
    void toolOptionsApply();

private:
    std::unique_ptr<SlideView> makeView();
};

void TestAnnotations::quPathRoundTrip() {
    QTemporaryDir dir;
    // A QuPath-style export: classification, measurements, a MultiPolygon
    // with a hole, a UUID id.
    QJsonObject multi{{"type", "Feature"},
                      {"id", "0b9e0c0e-1111-2222-3333-444455556666"},
                      {"geometry", QJsonObject{{"type", "MultiPolygon"},
                                               {"coordinates", QJsonArray{
                                                   QJsonArray{QJsonArray{QJsonArray{0, 0}, QJsonArray{100, 0}, QJsonArray{100, 100}, QJsonArray{0, 100}, QJsonArray{0, 0}},
                                                              QJsonArray{QJsonArray{40, 40}, QJsonArray{60, 40}, QJsonArray{60, 60}, QJsonArray{40, 60}, QJsonArray{40, 40}}},
                                                   wrap(QJsonArray{QJsonArray{200, 0}, QJsonArray{300, 0}, QJsonArray{300, 50}, QJsonArray{200, 0}})}}}},
                      {"properties", QJsonObject{{"objectType", "annotation"},
                                                 {"classification", QJsonObject{{"name", "Tumor"}, {"color", QJsonArray{200, 0, 0}}}},
                                                 {"measurements", QJsonObject{{"Area Âµm^2", 1234.5}}}}}};
    const QString in = writeFile(dir, "qupath.geojson", QJsonDocument(QJsonObject{{"type", "FeatureCollection"}, {"features", QJsonArray{multi, square(500, 500, 10)}}}));

    AnnotationModel m;
    QString err;
    QVERIFY2(m.importFile(in, &err), qPrintable(err));
    QCOMPARE(m.featureCount(), size_t(2));
    QCOMPARE(m.layers().size(), size_t(1));
    QCOMPARE(m.layers()[0].name, QString("qupath"));
    const Feature* f = m.feature(m.layers()[0].features[0]);
    QCOMPARE(f->geomType, QString("MultiPolygon"));
    QCOMPARE(f->parts.size(), size_t(2));
    QCOMPARE(f->parts[0].size(), size_t(2));  // exterior + hole
    QCOMPARE(f->className(), QString("Tumor"));
    // The class's color is the class list's (spec 1.0), not the shape's.
    QVERIFY(!f->ownColor().isValid());
    QVERIFY(!f->properties["classification"].toObject().contains("color"));
    QCOMPARE(m.pathClass("Tumor")->color, QColor(200, 0, 0));
    QCOMPARE(m.colorOf(*f), QColor(200, 0, 0));
    QCOMPARE(f->bounds, QRectF(0, 0, 300, 100));

    // The QuPath export puts each shape's class color back on it.
    const QString out = dir.filePath("out.geojson");
    QVERIFY2(m.exportFile(out, annio::Format::Qupath, &err), qPrintable(err));
    const QJsonObject doc = readFile(out).object();
    QCOMPARE(doc["type"].toString(), QString("FeatureCollection"));
    const QJsonArray feats = doc["features"].toArray();
    QCOMPARE(feats.size(), 2);
    // Everything we read comes back unchanged...
    QCOMPARE(feats[0].toObject(), multi);
    // ...and our additions are QuPath conventions.
    const QJsonObject p2 = feats[1].toObject()["properties"].toObject();
    QCOMPARE(p2["objectType"].toString(), QString("annotation"));
    QVERIFY(p2["color"].isArray());

    // A bare array of features (QuPath's other export style) imports too.
    const QString arr = writeFile(dir, "array.json", QJsonDocument(QJsonArray{square(0, 0, 5), square(10, 10, 5)}));
    AnnotationModel m2;
    QVERIFY2(m2.importFile(arr, &err), qPrintable(err));
    QCOMPARE(m2.featureCount(), size_t(2));
}

void TestAnnotations::wsiViewerRoundTrip() {
    QTemporaryDir dir;
    // As wsi-viewer's saveLayers() writes it.
    QJsonObject arrow{{"type", "Feature"},
                      {"id", "arrow_1700000000000"},
                      {"geometry", QJsonObject{{"type", "LineString"}, {"coordinates", QJsonArray{QJsonArray{0, 0}, QJsonArray{50, 50}}}}},
                      {"properties", QJsonObject{{"name", "Arrow"}, {"type", "arrow"}, {"created", "2025-01-01T00:00:00.000Z"}}}};
    QJsonObject point{{"type", "Feature"},
                      {"id", "point_1700000000001"},
                      {"geometry", QJsonObject{{"type", "Point"}, {"coordinates", QJsonArray{10, 20}}}},
                      {"properties", QJsonObject{{"name", "Point"}}}};
    QJsonObject layerA{{"id", "layer_a"}, {"name", "Tumor"}, {"color", "#00ff00"}, {"fillOpacity", 0.5}, {"strokeWidth", 3},
                       {"visible", true}, {"opacity", 0.8}, {"type", "canvas"},
                       {"features", QJsonObject{{"type", "FeatureCollection"}, {"features", QJsonArray{arrow, point}}}}};
    QJsonObject layerB{{"id", "layer_b"}, {"name", "Hidden"}, {"color", "#0000ff"}, {"fillOpacity", 0.3}, {"strokeWidth", 2},
                       {"visible", false}, {"opacity", 1}, {"type", "indexed"},
                       {"features", QJsonObject{{"type", "FeatureCollection"}, {"features", QJsonArray{square(0, 0, 10, {}, "rectangle_1")}}}}};
    const QString in = writeFile(dir, "slide_annotations.json", QJsonDocument(QJsonObject{{"layers", QJsonArray{layerA, layerB}}}));

    AnnotationModel m;
    QString err;
    QVERIFY2(m.importFile(in, &err), qPrintable(err));
    QCOMPARE(m.layers().size(), size_t(2));
    const Layer& a = m.layers()[0];
    QCOMPARE(a.name, QString("Tumor"));
    QCOMPARE(a.color, QColor("#00ff00"));
    QCOMPARE(a.fillOpacity, 0.5);
    QCOMPARE(a.strokeWidth, 3.0);
    QCOMPARE(a.opacity, 0.8);
    QVERIFY(!m.layers()[1].visible);
    QVERIFY(m.feature(a.features[0])->isArrow());

    const QString out = dir.filePath("out.json");
    QVERIFY2(m.exportFile(out, annio::Format::Json, &err), qPrintable(err));
    const QJsonArray layers = readFile(out).object()["layers"].toArray();
    QCOMPARE(layers.size(), 2);
    QCOMPARE(layers[0].toObject(), layerA);
    QCOMPARE(layers[1].toObject(), layerB);
}

void TestAnnotations::rejectsNonGeoJson() {
    QTemporaryDir dir;
    AnnotationModel m;
    QString err;
    QVERIFY(!m.importFile(writeFile(dir, "x.json", QJsonDocument(QJsonObject{{"hello", 1}})), &err));
    QVERIFY(!err.isEmpty());
    QFile bad(dir.filePath("bad.json"));
    QVERIFY(bad.open(QIODevice::WriteOnly));
    bad.write("{not json");
    bad.close();
    QVERIFY(!m.importFile(bad.fileName(), &err));
    QCOMPARE(m.featureCount(), size_t(0));
}

static Feature makeSquare(double x, double y, double s);

// The library's conformance corpus (cmake/wsiannotations.cmake).
// WSIANNOTATIONS_CORPUS in the environment overrides it (a checkout with
// the slides fetched, for ndpiSlideCenterOffset).
static QString corpus(const QString& rel) {
    return QDir(qEnvironmentVariable("WSIANNOTATIONS_CORPUS", QStringLiteral(WSIANNOTATIONS_CORPUS))).filePath(rel);
}

static size_t featuresIn(const QJsonObject& doc) {
    size_t n = 0;
    for (const QJsonValue& l : doc["layers"].toArray()) {
        const QJsonValue fv = l.toObject()["features"];
        n += size_t((fv.isArray() ? fv.toArray() : fv.toObject()["features"].toArray()).size());
    }
    return n;
}

// The CMU-1.ndpi geometry, as the corpus's slides.json gives it.
static annio::SlideGeometry cmu1Ndpi() {
    annio::SlideGeometry g;
    g.width = 51200;
    g.height = 38144;
    g.mppX = 0.45641259698767686;
    g.mppY = 0.45506257110352677;
    g.hasOffset = true;
    g.offsetXnm = 4876667;
    g.offsetYnm = -2340000;
    return g;
}

// A class's codes, a layer's provenance, and keys nobody knows (on the
// document, a class and a layer) survive import, autosave and export.
void TestAnnotations::keepsUnknownKeys() {
    const QJsonObject code{{"scheme", "SCT"}, {"value", "108369006"}, {"meaning", "Neoplasm"}};
    const QJsonObject category{{"scheme", "SCT"}, {"value", "49755003"}, {"meaning", "Morphologically abnormal structure"}};
    const QJsonArray modifiers{QJsonObject{{"scheme", "SCT"}, {"value", "7771000"}, {"meaning", "Left"}}};
    const QJsonObject provenance{{"creator", "Dr. A"}, {"method", "semiautomatic"},
                                 {"algorithm", QJsonObject{{"name", "tumor-seg"}, {"version", "1.4"}}}};
    const QJsonObject layer{{"id", "layer_a"}, {"name", "Review"}, {"color", "#00ff00"}, {"provenance", provenance},
                            {"labNotes", "kept"},
                            {"features", QJsonObject{{"type", "FeatureCollection"},
                                                     {"features", QJsonArray{square(0, 0, 10, QJsonObject{{"classification", QJsonObject{{"name", "Tumor"}}}}, "a")}}}}};
    const QJsonObject doc{{"wsiAnnotations", QJsonObject{{"version", "1.0"}}},
                          {"project", QJsonObject{{"name", "study 7"}}},
                          {"classes", QJsonArray{QJsonObject{{"name", "Tumor"}, {"color", "#c83232"}, {"category", category},
                                                             {"code", code}, {"modifiers", modifiers}, {"reviewed", true}}}},
                          {"layers", QJsonArray{layer}}};
    QTemporaryDir dir;
    AnnotationModel m;
    QString err;
    QVERIFY2(m.importFile(writeFile(dir, "in.json", QJsonDocument(doc)), &err), qPrintable(err));
    QCOMPARE(m.classes()[0].extra["code"].toObject(), code);
    QCOMPARE(m.layers()[0].extra["provenance"].toObject(), provenance);

    auto check = [&](const QJsonObject& out) {
        QCOMPARE(out["project"].toObject(), doc["project"].toObject());
        const QJsonObject c = out["classes"].toArray()[0].toObject();
        QCOMPARE(c["code"].toObject(), code);
        QCOMPARE(c["category"].toObject(), category);
        QCOMPARE(c["modifiers"].toArray(), modifiers);
        QCOMPARE(c["reviewed"], QJsonValue(true));
        QCOMPARE(c["color"].toString(), QString("#c83232"));
        const QJsonObject l = out["layers"].toArray()[0].toObject();
        QCOMPARE(l["provenance"].toObject(), provenance);
        QCOMPARE(l["labNotes"].toString(), QString("kept"));
    };
    check(m.layersJson());  // what autosave writes
    QCOMPARE(m.layersJson()["wsiAnnotations"].toObject()["version"].toString(), QString("1.1"));
    QList<annio::Note> drops;
    QVERIFY2(m.exportFile(dir.filePath("out.json"), annio::Format::Json, &err, &drops), qPrintable(err));
    QVERIFY2(drops.isEmpty(), qPrintable(annio::details(drops)));
    check(readFile(dir.filePath("out.json")).object());

    // Imported again (keys kept already win), and gone after clear().
    QVERIFY(m.importFile(dir.filePath("out.json"), &err));
    check(m.layersJson());
    m.clear();
    QVERIFY(!m.layersJson().contains("project"));
}

// Spec 1.1's angle hint: a turned rectangle keeps it through import and
// export (HistomicsTK writes it turned), and loses it with the other hints
// when an edit makes it a plain polygon.
void TestAnnotations::turnedShapeHint() {
    // 200 x 100, centered on (1000, 1000), turned 30 degrees; its first side along the angle.
    const double t = 30 * 3.14159265358979323846 / 180, c = std::cos(t), s = std::sin(t);
    QJsonArray ring;
    for (const auto& [a, b] : {std::pair{-100.0, -50.0}, {100.0, -50.0}, {100.0, 50.0}, {-100.0, 50.0}, {-100.0, -50.0}})
        ring.append(QJsonArray{1000 + a * c - b * s, 1000 + a * s + b * c});
    const QJsonObject feature{{"type", "Feature"},
                              {"geometry", QJsonObject{{"type", "Polygon"}, {"coordinates", wrap(ring)}}},
                              {"properties", QJsonObject{{"angle", 30}}}};
    const QJsonObject doc{{"wsiAnnotations", QJsonObject{{"version", "1.1"}}},
                          {"layers", QJsonArray{QJsonObject{{"id", "a"}, {"name", "A"},
                                                            {"features", QJsonObject{{"type", "FeatureCollection"},
                                                                                     {"features", QJsonArray{feature}}}}}}}};
    QTemporaryDir dir;
    AnnotationModel m;
    QString err;
    QVERIFY2(m.importFile(writeFile(dir, "in.json", QJsonDocument(doc)), &err), qPrintable(err));
    QCOMPARE(m.layers()[0].features.size(), size_t(1));
    const FeatureId id = m.layers()[0].features[0];
    const Feature f = *m.feature(id);
    QCOMPARE(f.properties["angle"].toDouble(), 30.0);
    QCOMPARE(m.layersJson()["wsiAnnotations"].toObject()["version"].toString(), QString("1.1"));

    // HistomicsTK has turned rectangles: written as one, turned.
    auto histomicsElement = [&](const QString& name) {
        QList<annio::Note> drops;
        if (!m.exportFile(dir.filePath(name), annio::Format::Histomicstk, &err, &drops)) return QJsonObject();
        const QJsonDocument d = readFile(dir.filePath(name));
        const QJsonArray els = d.array()[0].toObject()["elements"].toArray();  // one annotation per layer
        return els.isEmpty() ? QJsonObject() : els[0].toObject();
    };
    const QJsonObject turned = histomicsElement("turned.json");
    QCOMPARE(turned["type"].toString(), QString("rectangle"));
    QVERIFY2(qAbs(turned["rotation"].toDouble() - t) < 1e-6, qPrintable(QJsonDocument(turned).toJson(QJsonDocument::Compact)));

    // Made a plain polygon, it loses the angle and is written as a polygon.
    Feature plain = f;
    geom::dropShapeHints(plain.properties);
    QVERIFY(!plain.properties.contains("angle"));
    m.modify(id, plain, "plain");
    QCOMPARE(histomicsElement("plain.json")["type"].toString(), QString("polyline"));
}

// A class may have no color: its shapes take their layer's, and it's
// written without one.
void TestAnnotations::classWithoutColor() {
    const QJsonObject doc{{"classes", QJsonArray{QJsonObject{{"name", "Gland"}}}},
                          {"layers", QJsonArray{QJsonObject{{"name", "L"}, {"color", "#0000ff"},
                                                            {"features", QJsonArray{square(0, 0, 10, QJsonObject{{"classification", QJsonObject{{"name", "Gland"}}}})}}}}}};
    QTemporaryDir dir;
    AnnotationModel m;
    m.setRememberedColors({{"Gland", QColor(1, 2, 3)}});  // a listed class keeps having none
    QString err;
    QVERIFY2(m.importFile(writeFile(dir, "in.json", QJsonDocument(doc)), &err), qPrintable(err));
    QVERIFY(m.pathClass("Gland"));
    QVERIFY(!m.pathClass("Gland")->color.isValid());
    QCOMPARE(m.colorOf(*m.feature(m.layers()[0].features[0])), QColor(0, 0, 255));
    const QJsonObject c = m.layersJson()["classes"].toArray()[0].toObject();
    QVERIFY(!c.contains("color"));
    // Every color is written #rrggbb.
    m.setClassColor("Gland", QColor(200, 50, 50));
    QCOMPARE(m.layersJson()["classes"].toArray()[0].toObject()["color"].toString(), QString("#c83232"));
}

// An ImageScope file reads through the library, and written back as Aperio
// it loses nothing: its "aperio" blocks (document and layers) were kept.
void TestAnnotations::aperioRoundTrip() {
    const QString in = corpus("formats/aperio/CMU-1-Small-Region.one-of-each.xml");
    if (!QFileInfo::exists(in)) QSKIP("no wsiannotations corpus");
    const QJsonObject expected = readFile(corpus("formats/aperio/CMU-1-Small-Region.one-of-each.expected.json")).object();
    AnnotationModel m;
    QString err;
    QList<annio::Note> issues;
    QVERIFY2(m.importFile(in, &err, &issues), qPrintable(err));
    QCOMPARE(m.layers().size(), size_t(expected["layers"].toArray().size()));
    QCOMPARE(m.featureCount(), featuresIn(expected));
    QCOMPARE(m.layers()[0].name, expected["layers"].toArray()[0].toObject()["name"].toString());
    QVERIFY(m.layers()[0].extra.contains("aperio"));

    QTemporaryDir dir;
    QList<annio::Note> drops;
    QVERIFY2(m.exportFile(dir.filePath("out.xml"), annio::Format::Aperio, &err, &drops), qPrintable(err));
    QVERIFY2(drops.isEmpty(), qPrintable(annio::details(drops)));
    AnnotationModel back;
    QVERIFY2(back.importFile(dir.filePath("out.xml"), &err), qPrintable(err));
    QCOMPARE(back.featureCount(), m.featureCount());
}

// NDPA is in nm from the slide's center: reading or writing it needs the
// slide's geometry, offset included.
void TestAnnotations::ndpaNeedsSlide() {
    const QString in = corpus("formats/ndpa/CMU-1.one-of-each.ndpa");
    if (!QFileInfo::exists(in)) QSKIP("no wsiannotations corpus");
    AnnotationModel m;
    QString err;
    QVERIFY(!m.importFile(in, &err));
    QVERIFY2(err.contains("offset", Qt::CaseInsensitive), qPrintable(err));

    m.setSlideGeometry(cmu1Ndpi());
    QVERIFY2(m.importFile(in, &err), qPrintable(err));
    const QJsonObject expected = readFile(corpus("formats/ndpa/CMU-1.one-of-each.expected.json")).object();
    QCOMPARE(m.featureCount(), featuresIn(expected));
    // Level-0 px, as the corpus reads it.
    const QJsonObject f0 = expected["layers"].toArray()[0].toObject()["features"].toObject()["features"].toArray()[0].toObject();
    const Feature* g0 = m.feature(m.layers()[0].features[0]);
    QCOMPARE(g0->id, f0["id"].toString());
    const QJsonArray p0 = f0["geometry"].toObject()["coordinates"].toArray()[0].toArray()[0].toArray();
    QVERIFY(std::abs(g0->parts[0][0][0].x() - p0[0].toDouble()) < 1e-6);

    QTemporaryDir dir;
    QList<annio::Note> drops;
    QVERIFY2(m.exportFile(dir.filePath("out.ndpa"), annio::Format::Ndpa, &err, &drops), qPrintable(err));
    QVERIFY2(drops.isEmpty(), qPrintable(annio::details(drops)));
    // The document keeps the slide block, so the slide's geometry goes
    // with it (and a writer can use it with no slide open).
    QCOMPARE(m.layersJson()["slide"].toObject()["offsetXnm"].toDouble(), 4876667.0);
    m.setSlideGeometry(std::nullopt);
    QVERIFY2(m.exportFile(dir.filePath("out2.ndpa"), annio::Format::Ndpa, &err), qPrintable(err));
    // Without either, there's nothing to convert with.
    AnnotationModel noSlide;
    QVERIFY(!noSlide.importFile(dir.filePath("out.ndpa"), &err));
    noSlide.add(makeSquare(0, 0, 10), "a");
    QVERIFY(!noSlide.exportFile(dir.filePath("out3.ndpa"), annio::Format::Ndpa, &err));
    QVERIFY(!err.isEmpty());
}

// Every writer works on our document, and says what its format can't hold.
void TestAnnotations::exportReportsDrops() {
    AnnotationModel m;
    m.setClasses({{"Tumor", QColor(200, 0, 0), {}}});
    Feature f = makeSquare(0, 0, 100);
    f.parts[0].push_back(QPolygonF({{40, 40}, {60, 40}, {60, 60}, {40, 60}, {40, 40}}));  // a hole
    f.properties["classification"] = QJsonObject{{"name", "Tumor"}};
    m.add(f, "a");
    m.add(makeSquare(200, 0, 10), "b");
    QTemporaryDir dir;
    for (const annio::FormatInfo& info : annio::exportFormats()) {
        if (info.format == annio::Format::Ndpa) continue;  // needs a slide
        QString err;
        QList<annio::Note> drops;
        const QString out = dir.filePath(QStringLiteral("out%1").arg(info.suffix));
        QVERIFY2(m.exportFile(out, info.format, &err, &drops), qPrintable(info.title + ": " + err));
        QVERIFY2(QFileInfo(out).size() > 0, qPrintable(info.title));
        AnnotationModel back;
        QVERIFY2(back.importFile(out, &err), qPrintable(info.title + ": " + err));
        // ASAP has no holes: the hole comes back as a polygon of its own.
        QCOMPARE(back.featureCount(), size_t(info.format == annio::Format::Asap ? 3 : 2));
        if (info.format == annio::Format::Json) QVERIFY2(drops.isEmpty(), qPrintable(annio::details(drops)));
        // Plain GeoJSON has no class list; ASAP no holes.
        if (info.format == annio::Format::Geojson || info.format == annio::Format::Asap)
            QVERIFY2(!drops.isEmpty(), qPrintable(info.title));
    }
    // The QuPath export carries the class color on the shape, as QuPath wants.
    QString err;
    QVERIFY(m.exportFile(dir.filePath("q.geojson"), annio::Format::Qupath, &err));
    const QJsonObject p = readFile(dir.filePath("q.geojson")).object()["features"].toArray()[0].toObject()["properties"].toObject();
    QCOMPARE(p["classification"].toObject()["color"].toArray(), QJsonArray({200, 0, 0}));
}

void TestAnnotations::sidecars() {
    QTemporaryDir dir;
    auto touch = [&](const QString& name) { return QFile(dir.filePath(name)).open(QIODevice::WriteOnly); };
    const QString slide = dir.filePath("case.ndpi");
    QVERIFY(touch("case.ndpi"));
    QVERIFY(annio::sidecarsFor(slide).isEmpty());
    for (const char* name : {"case.ndpi.ndpa", "case.xml", "case.geojson", "other.xml"}) QVERIFY(touch(name));
    QCOMPARE(annio::sidecarsFor(slide),
             QStringList({dir.filePath("case.ndpi.ndpa"), dir.filePath("case.xml"), dir.filePath("case.geojson")}));
    QVERIFY(annio::sidecarsFor(dir.path()).isEmpty());  // a folder slide
}

// libwsireader doesn't report the NDPI offsets yet; Slide reads the tags.
void TestAnnotations::ndpiSlideCenterOffset() {
    const QString path = corpus("formats/ndpa/CMU-1.ndpi");
    if (!QFileInfo::exists(path)) QSKIP("no CMU-1.ndpi in the corpus (tools/fetch_slides.py)");
    QString err;
    std::unique_ptr<Slide> s = Slide::open(path, &err);
    QVERIFY2(s, qPrintable(err));
    double x = 0, y = 0;
    QVERIFY(s->slideCenterOffsetNm(&x, &y));
    QCOMPARE(x, 4876667.0);
    QCOMPARE(y, -2340000.0);
}

static Feature makeSquare(double x, double y, double s) {
    Feature f;
    f.geomType = "Polygon";
    f.parts = {{QPolygonF{{x, y}, {x + s, y}, {x + s, y + s}, {x, y + s}, {x, y}}}};
    return f;
}

void TestAnnotations::undoRedo() {
    AnnotationModel m;
    QSignalSpy changed(&m, &AnnotationModel::changed);
    m.add(makeSquare(0, 0, 10), "a");
    m.add(makeSquare(20, 0, 10), "b");
    m.add(makeSquare(40, 0, 10), "c");
    QCOMPARE(m.featureCount(), size_t(3));
    QVERIFY(!m.undoStack()->isClean());
    QVERIFY(changed.count() >= 3);
    const std::vector<FeatureId> ids = m.layers()[0].features;
    QVERIFY(m.feature(ids[0])->properties.contains("created"));

    m.remove({ids[1]}, "remove b");
    QCOMPARE(m.layers()[0].features, (std::vector<FeatureId>{ids[0], ids[2]}));
    m.undoStack()->undo();
    // Restored in its old place, under its old id.
    QCOMPARE(m.layers()[0].features, ids);
    m.undoStack()->undo();  // undo add c
    m.undoStack()->undo();  // undo add b
    QCOMPARE(m.featureCount(), size_t(1));
    m.undoStack()->redo();
    m.undoStack()->redo();
    QCOMPARE(m.layers()[0].features, ids);
    QVERIFY(m.visibleIn(QRectF(15, -5, 50, 20)).size() == 2);
}

void TestAnnotations::hitTest() {
    AnnotationModel m;
    Feature donut;
    donut.geomType = "Polygon";
    donut.parts = {{QPolygonF{{0, 0}, {100, 0}, {100, 100}, {0, 100}, {0, 0}}, QPolygonF{{40, 40}, {60, 40}, {60, 60}, {40, 60}, {40, 40}}}};
    m.add(donut, "donut");
    Feature line;
    line.geomType = "LineString";
    line.parts = {{QPolygonF{{200, 0}, {300, 100}}}};
    m.add(line, "line");
    Feature pt;
    pt.geomType = "Point";
    pt.parts = {{QPolygonF{{500, 500}}}};
    m.add(pt, "point");
    const auto& ids = m.layers()[0].features;
    QCOMPARE(m.hitTest({10, 10}, 2), ids[0]);
    QCOMPARE(m.hitTest({50, 50}, 2), FeatureId(0));  // in the hole
    QCOMPARE(m.hitTest({40.5, 50}, 2), ids[0]);     // on the hole's edge
    QCOMPARE(m.hitTest({251, 49}, 2), ids[1]);
    QCOMPARE(m.hitTest({260, 30}, 2), FeatureId(0));
    QCOMPARE(m.hitTest({501, 501}, 2), ids[2]);
    QCOMPARE(m.hitTest({1000, 1000}, 2), FeatureId(0));
}

void TestAnnotations::drawingOrderAndVisibility() {
    AnnotationModel m;
    Layer bottom;
    bottom.name = "bottom";
    const LayerId lb = m.addLayer(bottom);
    Layer top;
    top.name = "top";
    const LayerId lt = m.addLayer(top);
    Feature t = makeSquare(0, 0, 100);
    t.layer = lt;
    m.add(t, "t");
    Feature b = makeSquare(10, 10, 10);
    b.layer = lb;
    m.add(b, "b");
    std::vector<FeatureId> vis = m.visibleIn(QRectF(0, 0, 50, 50));
    QCOMPARE(vis.size(), size_t(2));
    QCOMPARE(m.feature(vis[0])->layer, lb);  // bottom layer first despite being added later
    QCOMPARE(m.hitTest({15, 15}, 1), vis[0]);  // the smaller, though it's under
    m.setLayerVisible(lt, false);
    vis = m.visibleIn(QRectF(0, 0, 50, 50));
    QCOMPARE(vis.size(), size_t(1));
    QCOMPARE(m.hitTest({50, 50}, 1), FeatureId(0));
    QVERIFY(!m.anyVisibleIn(QRectF(50, 50, 10, 10)));
}

void TestAnnotations::negativeCoordinates() {
    AnnotationModel m;
    m.add(makeSquare(-5000, -5000, 100), "neg");
    QCOMPARE(m.visibleIn(QRectF(-4990, -4990, 1, 1)).size(), size_t(1));
    QCOMPARE(m.visibleIn(QRectF(0, 0, 10, 10)).size(), size_t(0));
}

// ---- geometry -------------------------------------------------------------

static geom::MultiPolygon squareMp(double x, double y, double s) {
    return {{QPolygonF{{x, y}, {x + s, y}, {x + s, y + s}, {x, y + s}, {x, y}}}};
}

// The slide's right-click menu offers the newest tool that is neither
// Select / Pan nor the current one.
void TestAnnotations::recentTools() {
    enum Tool { None, Select, A, B, C };
    RecentTools<Tool> r(Select);
    QCOMPARE(r.offer(Select, None), None);  // nothing used yet
    r.used(A);
    QCOMPARE(r.offer(A, None), None);  // only the current tool
    r.used(Select);
    QCOMPARE(r.offer(Select, None), A);
    // B, Select, A, Select, A (current): B.
    RecentTools<Tool> h(Select);
    for (Tool t : {B, Select, A, Select, A}) h.used(t);
    QCOMPARE(h.offer(A, None), B);
    h.used(Select);
    QCOMPARE(h.offer(Select, None), A);
    // Each tool once, newest first; only the last few are kept.
    RecentTools<Tool> k(Select, 2);
    for (Tool t : {A, B, C}) k.used(t);
    QCOMPARE(k.offer(C, None), B);
    k.used(A);
    QCOMPARE(k.offer(A, None), C);
}

// Slide Info: what the file says, in the dialog's tabs and as text.
// A plain picture opens as a one-level slide, with smaller copies made at
// open: its pixels, white outside it, a scale only when the file's is a real
// one, no associated images.
void TestAnnotations::plainImages() {
    QTemporaryDir dir;
    QImage src(1500, 900, QImage::Format_RGB888);
    for (int y = 0; y < src.height(); ++y)
        for (int x = 0; x < src.width(); ++x) src.setPixelColor(x, y, QColor(x % 256, y % 256, (x / 7 + y / 5) % 256));
    src.setDotsPerMeterX(250000);  // 4 µm a pixel: a microscope export's
    src.setDotsPerMeterY(250000);
    const QString png = dir.filePath("export.png");
    QVERIFY(src.save(png));
    QString err;
    std::unique_ptr<Slide> s = Slide::open(png, &err);
    QVERIFY2(s, qPrintable(err));
    QVERIFY(s->isPlainImage());
    QCOMPARE(s->levels().size(), 3);  // 1500, 750, 375
    QCOMPARE(s->levels()[1].width, 750);
    QCOMPARE(s->levels()[2].height, 225);
    QCOMPARE(s->levels()[1].downsample, 2.0);
    QCOMPARE(s->mppX(), 4.0);
    // A tile: its pixels; the last one in a row is cut at the edge.
    const QImage t = s->decodeTile(0, 1, 0);
    QCOMPARE(t.size(), QSize(512, 512));
    QCOMPARE(t.pixelColor(10, 20), src.pixelColor(522, 20));
    QCOMPARE(s->decodeTile(0, 2, 1).size(), QSize(1500 - 1024, 900 - 512));
    // A region partly outside: white there.
    const QImage r = s->readRegion(0, QRect(1400, 800, 200, 200));
    QCOMPARE(r.size(), QSize(200, 200));
    QCOMPARE(r.pixelColor(50, 50), src.pixelColor(1450, 850));
    QCOMPARE(r.pixelColor(150, 150), QColor(Qt::white));
    QCOMPARE(s->thumbnailImage(256).width(), 256);  // from the 750 px copy
    QVERIFY(s->associatedImage("label", 512).isNull());
    const SlideDetails d = s->details();
    QCOMPARE(d.format, QString("PNG image"));
    QCOMPARE(d.levelCompression.first(), QString("PNG"));
    QCOMPARE(d.files, QStringList{QFileInfo(png).absoluteFilePath()});
    QVERIFY(s->indexLevels());
    QVERIFY(!s->needsIndexing());
    {
        // Slide Info: the picture as it is, not the copies made to show it.
        SlideInfoDialog dlg(*s);
        QVERIFY(!dlg.findChild<QTableWidget*>("levels"));
        QVERIFY(!dlg.text().contains("Magnification") && !dlg.text().contains("Focal planes"));
        QVERIFY2(dlg.text().contains("Resolution: 4.0000 × 4.0000 µm/px"), qPrintable(dlg.text()));
        QVERIFY(dlg.text().contains("Compression: PNG"));
        QVERIFY(dlg.text().contains("Pixels: RGB, 8 bits per sample"));
        QVERIFY(dlg.text().contains("Reader: Qt"));
    }

    // A photo's 72 dpi isn't a scale.
    QImage photo = src.copy(0, 0, 400, 300);
    photo.setDotsPerMeterX(2835);
    photo.setDotsPerMeterY(2835);
    const QString jpg = dir.filePath("photo.jpg");
    QVERIFY(photo.save(jpg, "JPEG", 90));
    s = Slide::open(jpg, &err);
    QVERIFY2(s, qPrintable(err));
    QCOMPARE(s->levels().size(), 1);
    QCOMPARE(s->mppX(), 0.0);
    QCOMPARE(s->details().format, QString("JPEG image"));
    QVERIFY2(SlideInfoDialog(*s).text().contains("Resolution: none (the file says 72 dpi"), "a photo's dpi, said as such");

    // Its gallery card: no label box, the thumbnail across the card.
    {
        SlideGallery g;
        const QString slide = qEnvironmentVariable("OPENSCOPE_TEST_SLIDE");  // a slide's card, for comparison
        g.addSlides(slide.isEmpty() ? QStringList{png, jpg} : QStringList{slide, png, jpg});
        g.resize(400, 500);
        QTRY_VERIFY_WITH_TIMEOUT(!g.thumbnail(png).isNull() && !g.thumbnail(jpg).isNull(), 10000);
        QVERIFY(g.isPicture(png) && g.isPicture(jpg));
        if (!slide.isEmpty()) {
            QTRY_VERIFY_WITH_TIMEOUT(!g.thumbnail(slide).isNull(), 10000);
            QVERIFY(!g.isPicture(slide));
        }
        QVERIFY2(g.thumbnail(png).width() > 320, "read for the whole card, not the thumbnail box");
        if (qEnvironmentVariableIsSet("GALLERY_SNAP")) {
            g.show();
            QTest::qWait(300);
            QVERIFY(g.grab().save(qEnvironmentVariable("GALLERY_SNAP")));
        }
    }

    // TIFF, through the Qt Image Formats module.
    QVERIFY2(QImageWriter::supportedImageFormats().contains("tiff"), "no TIFF plugin (qtimageformats) beside the tests");
    QVERIFY(ImageSource::plainSuffixes().contains("tif"));
    const QString tif = dir.filePath("flat.tif");
    QVERIFY(src.save(tif, "TIFF"));
    s = Slide::open(tif, &err);
    QVERIFY2(s, qPrintable(err));
    QVERIFY(s->isPlainImage());
    QCOMPARE(s->decodeTile(0, 0, 0).pixelColor(100, 100), src.pixelColor(100, 100));

    // Not a picture either: wsireader's error stands.
    const QString txt = dir.filePath("notes.png");
    QFile f(txt);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("not a picture");
    f.close();
    QVERIFY(!Slide::open(txt, &err));
    QVERIFY(!err.isEmpty());
}

void TestAnnotations::slideInfo() {
    const QString path = qEnvironmentVariable("OPENSCOPE_TEST_SLIDE");
    if (path.isEmpty()) QSKIP("set OPENSCOPE_TEST_SLIDE");
    QString err;
    std::unique_ptr<Slide> s = Slide::open(path, &err);
    QVERIFY2(s, qPrintable(err));
    const SlideDetails d = s->details();
    QVERIFY(!d.format.isEmpty() && d.format != QLatin1String("unknown"));
    QCOMPARE(d.levelCompression.size(), s->levels().size());
    QVERIFY(!d.files.isEmpty());
    for (const QString& f : d.files) QVERIFY2(QFileInfo(f).isFile(), qPrintable(f));
    if (d.format == QLatin1String("Aperio SVS")) {
        // The maker, not "Aperio": a GT450 scan is Leica Biosystems.
        QVERIFY(!d.manufacturer.isEmpty());
        QVERIFY(d.description.startsWith(QLatin1String("Aperio")));
        QVERIFY(std::any_of(d.properties.begin(), d.properties.end(), [](const auto& p) { return p.first == QLatin1String("aperio.AppMag"); }));
        QVERIFY(std::any_of(d.associated.begin(), d.associated.end(), [](const auto& a) { return a.type == QLatin1String("label"); }));
        QCOMPARE(d.files.size(), qsizetype(1));
    }

    SlideInfoDialog dlg(*s);
    auto* levels = dlg.findChild<QTableWidget*>("levels");
    QVERIFY(levels);
    QCOMPARE(levels->rowCount(), int(s->levels().size()));
    QVERIFY(dlg.text().contains(QStringLiteral("Format: ") + d.format));
    QVERIFY(dlg.text().contains(QStringLiteral("Compression ratio: ")));
    auto* tabs = dlg.findChild<QTabWidget*>();
    QVERIFY(tabs);
    QCOMPARE(tabs->count(), 1 + (d.properties.empty() ? 0 : 1) + int(d.associated.size()));
    if (!d.properties.empty()) {
        auto* props = dlg.findChild<QTableWidget*>("properties");
        auto* filter = dlg.findChild<QLineEdit*>("filter");
        QVERIFY(props && filter);
        QCOMPARE(props->rowCount(), int(d.properties.size()));
        const QString key = d.properties.front().first;
        filter->setText(key);
        int shown = 0;
        for (int i = 0; i < props->rowCount(); ++i) shown += !props->isRowHidden(i);
        QVERIFY(shown >= 1);
        QVERIFY(!props->isRowHidden(0));
        filter->clear();
        for (int i = 0; i < props->rowCount(); ++i) QVERIFY(!props->isRowHidden(i));
        QVERIFY(dlg.text().contains(key + QLatin1Char('\t')));
    }
}

void TestAnnotations::geometryBooleans() {
    using namespace geom;
    const MultiPolygon a = squareMp(0, 0, 100), b = squareMp(50, 0, 100);
    QCOMPARE(area(unite(a, b)), 15000.0);
    QCOMPARE(unite(a, b).size(), size_t(1));
    QCOMPARE(area(subtract(a, b)), 5000.0);
    QCOMPARE(area(intersect(a, b)), 5000.0);
    QCOMPARE(area(xorOf(a, b)), 10000.0);
    QCOMPARE(xorOf(a, b).size(), size_t(2));
    // Disjoint: a multipolygon.
    QCOMPARE(unite(a, squareMp(500, 0, 10)).size(), size_t(2));

    // A hole cut from inside, and its ring orientation doesn't matter.
    MultiPolygon donut = subtract(a, squareMp(40, 40, 20));
    QCOMPARE(donut.size(), size_t(1));
    QCOMPARE(holeCount(donut), 1);
    QCOMPARE(area(donut), 9600.0);
    QVERIFY(donut[0][0].first() == donut[0][0].last());  // closed rings, as GeoJSON
    MultiPolygon reversed = squareMp(0, 0, 100);
    std::reverse(reversed[0][0].begin(), reversed[0][0].end());
    QCOMPARE(area(subtract(reversed, squareMp(40, 40, 20))), 9600.0);

    // Filling the hole with another shape removes it; an island inside a hole
    // comes back as its own polygon.
    QCOMPARE(holeCount(unite(donut, squareMp(40, 40, 20))), 0);
    const MultiPolygon withIsland = unite(donut, squareMp(45, 45, 10));
    QCOMPARE(withIsland.size(), size_t(2));
    QCOMPARE(area(withIsland), 9700.0);
    QCOMPARE(perimeter(donut), 480.0);

    // Feature round trip.
    Feature f;
    QVERIFY(setGeometry(f, withIsland));
    QCOMPARE(f.geomType, QString("MultiPolygon"));
    QCOMPARE(area(fromFeature(f)), 9700.0);
    QVERIFY(!setGeometry(f, {}));
    // Sub-pixel coordinates survive (1/256 px).
    const MultiPolygon fine = normalized(squareMp(0.25, 0.5, 10.125));
    QCOMPARE(fine[0][0].boundingRect(), QRectF(0.25, 0.5, 10.125, 10.125));

    // Results are valid: a ring touching itself at a vertex comes back split
    // there (wsiannotations), with the same area. Two squares meeting at a
    // corner, drawn as one ring:
    const MultiPolygon eight{{QPolygonF{{0, 0}, {10, 0}, {10, 10}, {20, 10}, {20, 20}, {10, 20}, {10, 10}, {0, 10}, {0, 0}}}};
    const MultiPolygon split = normalized(eight);
    QCOMPARE(split.size(), size_t(2));
    QCOMPARE(area(split), 200.0);
    QCOMPARE(vertexCount(split), 8);
    // A cut that leaves two squares touching at a corner: two polygons.
    const MultiPolygon cut = subtract(squareMp(0, 0, 20), unite(squareMp(10, 0, 10), squareMp(0, 10, 10)));
    QCOMPARE(area(cut), 200.0);
    QCOMPARE(cut.size(), size_t(2));
}

void TestAnnotations::geometryOffsetSimplify() {
    using namespace geom;
    const MultiPolygon sq = squareMp(0, 0, 100);
    // Round corners: (s + 2d)^2 - (4 - pi) d^2.
    const double grown = area(offset(sq, 10));
    QVERIFY(qAbs(grown - (120.0 * 120 - (4 - 3.14159265) * 100)) < 5);
    QCOMPARE(area(offset(sq, 10, Join::Miter)), 14400.0);
    QCOMPARE(area(offset(sq, -10)), 6400.0);
    QVERIFY(offset(sq, -60).empty());
    // A hole shrinks as the shape grows.
    const MultiPolygon donut = subtract(sq, squareMp(30, 30, 40));
    QCOMPARE(area(offset(donut, 5, Join::Miter)), 110.0 * 110 - 30.0 * 30);
    // A line widened to a band.
    QVERIFY(qAbs(area(buffer(QPolygonF{{0, 0}, {100, 0}}, 10, Join::Miter)) - 1000) < 1);
    // Simplify drops near-collinear vertices.
    MultiPolygon wobbly{{QPolygonF{{0, 0}, {50, 0.2}, {100, 0}, {100, 100}, {0, 100}, {0, 0}}}};
    QCOMPARE(vertexCount(simplify(wobbly, 1)), 4);
    QCOMPARE(vertexCount(wobbly), 5);
}

// ---- edits, selection, locking, autosave ----------------------------------

static Feature polyFeature(geom::MultiPolygon mp, const QString& id = {}) {
    Feature f;
    f.id = id;
    geom::setGeometry(f, std::move(mp));
    return f;
}
static Feature lineFeature(QPolygonF pts) {
    Feature f;
    f.geomType = "LineString";
    f.parts = {{pts}};
    f.properties["type"] = "line";
    return f;
}
static double fArea(const AnnotationModel& m, FeatureId id) { return geom::area(geom::fromFeature(*m.feature(id))); }

void TestAnnotations::operationsCombine() {
    using ops::Op;
    AnnotationModel m;
    const FeatureId a = m.add(polyFeature(squareMp(0, 0, 100), "rect_1"), "a");
    const FeatureId b = m.add(polyFeature(squareMp(50, 0, 100)), "b");
    const std::vector<FeatureId> ab{a, b};
    QString why;

    QVERIFY(!ops::unavailable(m, {a}, Op::Merge).isEmpty());  // needs two
    QVERIFY(ops::unavailable(m, ab, Op::Merge).isEmpty());

    // Merge: one shape with the first's id, one undo step.
    const int n0 = m.undoStack()->index();
    QVERIFY(ops::run(m, ab, Op::Merge, {}));
    QCOMPARE(m.featureCount(), size_t(1));
    QCOMPARE(fArea(m, a), 15000.0);
    QCOMPARE(m.feature(a)->id, QString("rect_1"));
    QCOMPARE(m.selection(), std::vector<FeatureId>{a});
    QCOMPARE(m.undoStack()->index(), n0 + 1);
    m.undoStack()->undo();
    QCOMPARE(m.featureCount(), size_t(2));
    QCOMPARE(fArea(m, a), 10000.0);

    // Subtract keeps the others.
    QVERIFY(ops::run(m, ab, Op::Subtract, {}));
    QCOMPARE(fArea(m, a), 5000.0);
    QCOMPARE(m.featureCount(), size_t(2));
    m.undoStack()->undo();
    QVERIFY(ops::run(m, ab, Op::Intersect, {}));
    QCOMPARE(fArea(m, a), 5000.0);
    QCOMPARE(m.featureCount(), size_t(1));
    m.undoStack()->undo();
    QVERIFY(ops::run(m, ab, Op::Xor, {}));
    QCOMPARE(fArea(m, a), 10000.0);
    QCOMPARE(m.feature(a)->parts.size(), size_t(2));
    m.undoStack()->undo();

    // No overlap: nothing happens, and it says why.
    const FeatureId c = m.add(polyFeature(squareMp(500, 500, 10)), "c");
    const int n1 = m.undoStack()->index();
    QVERIFY(!ops::run(m, {a, c}, Op::Intersect, {}, &why));
    QVERIFY(!why.isEmpty());
    QCOMPARE(m.undoStack()->index(), n1);

    // Locked shapes are left out.
    Feature lb = *m.feature(b);
    lb.properties["isLocked"] = true;
    m.modify(b, lb, "lock");
    QVERIFY(!ops::unavailable(m, ab, Op::Merge).isEmpty());
    QVERIFY(!ops::unavailable(m, {b}, Op::FillHoles).isEmpty());
}

void TestAnnotations::operationsShape() {
    using ops::Op;
    AnnotationModel m;
    // A square with a 20 x 20 hole.
    geom::MultiPolygon holed{{squareMp(0, 0, 100)[0][0], squareMp(40, 40, 20)[0][0]}};
    const FeatureId h = m.add(polyFeature(holed), "h");
    const FeatureId plain = m.add(polyFeature(squareMp(200, 0, 100)), "p");
    QVERIFY(!ops::unavailable(m, {plain}, Op::FillHoles).isEmpty());  // no holes
    QVERIFY(ops::run(m, {h}, Op::FillHoles, {}));
    QCOMPARE(fArea(m, h), 10000.0);
    QCOMPARE(geom::holeCount(geom::fromFeature(*m.feature(h))), 0);
    m.undoStack()->undo();

    // Remove small holes and pieces.
    geom::MultiPolygon withBits = holed;
    withBits.push_back(squareMp(150, 0, 5)[0]);  // a 25 px² piece
    const FeatureId bits = m.add(polyFeature(withBits), "bits");
    ops::Params small;
    small.minHole = 500;  // the hole is 400
    small.minPiece = 50;
    QVERIFY(ops::run(m, {bits}, Op::RemoveSmall, small));
    QCOMPARE(m.feature(bits)->parts.size(), size_t(1));
    QCOMPARE(fArea(m, bits), 10000.0);

    // Expand and contract; mitered corners make the areas exact.
    ops::Params grow;
    grow.distance = 10;
    grow.join = geom::Join::Miter;
    QVERIFY(ops::run(m, {plain}, Op::Offset, grow));
    QCOMPARE(fArea(m, plain), 14400.0);
    m.undoStack()->undo();
    grow.join = geom::Join::Round;
    QVERIFY(ops::run(m, {plain}, Op::Offset, grow));
    QVERIFY(std::abs(fArea(m, plain) - (10000 + 4000 + 3.14159265 * 100)) < 5);
    m.undoStack()->undo();
    grow.distance = -10;
    QVERIFY(ops::run(m, {plain}, Op::Offset, grow));
    QCOMPARE(fArea(m, plain), 6400.0);
    m.undoStack()->undo();
    // Contracting it away removes it.
    grow.distance = -60;
    QVERIFY(ops::run(m, {plain}, Op::Offset, grow));
    QVERIFY(!m.feature(plain));
    m.undoStack()->undo();
    // A ring from -10 to +10.
    ops::Params ring;
    ring.distance = 10;
    ring.join = geom::Join::Miter;
    QVERIFY(ops::run(m, {plain}, Op::Ring, ring));
    QCOMPARE(fArea(m, plain), 14400.0 - 6400.0);
    QCOMPARE(geom::holeCount(geom::fromFeature(*m.feature(plain))), 1);
    m.undoStack()->undo();

    // Line to area: a band with round ends; it's an area now.
    const FeatureId line = m.add(lineFeature({QPointF(0, 300), QPointF(100, 300)}), "line");
    QVERIFY(!ops::unavailable(m, {plain}, Op::LineToArea).isEmpty());
    ops::Params band;
    band.distance = 20;
    QVERIFY(ops::run(m, {line}, Op::LineToArea, band));
    QVERIFY(geom::isArea(*m.feature(line)));
    QVERIFY(!m.feature(line)->properties.contains("type"));
    QVERIFY(std::abs(fArea(m, line) - (2000 + 3.14159265 * 100)) < 5);

    // Simplify: an area with near-collinear points, and a line.
    QPolygonF wobbly{QPointF(0, 500), QPointF(50, 500.2), QPointF(100, 500), QPointF(100, 600), QPointF(50, 599.8), QPointF(0, 600), QPointF(0, 500)};
    const FeatureId w = m.add(polyFeature({{wobbly}}), "w");
    const FeatureId zig = m.add(lineFeature({QPointF(0, 700), QPointF(25, 700.3), QPointF(50, 699.7), QPointF(75, 700.2), QPointF(100, 700)}), "zig");
    ops::Params tol;
    tol.tolerance = 1;
    QVERIFY(ops::run(m, {w, zig}, Op::Simplify, tol));
    QCOMPARE(geom::vertexCount(geom::fromFeature(*m.feature(w))), 4);
    QCOMPARE(m.feature(zig)->parts[0][0].size(), qsizetype(2));
    QCOMPARE(m.feature(zig)->parts[0][0].first(), QPointF(0, 700));

    // Convex hull of an L: the notch's triangle is filled.
    QPolygonF ell{QPointF(0, 800), QPointF(100, 800), QPointF(100, 850), QPointF(50, 850), QPointF(50, 900), QPointF(0, 900), QPointF(0, 800)};
    const FeatureId l = m.add(polyFeature({{ell}}), "ell");
    QVERIFY(ops::run(m, {l}, Op::ConvexHull, {}));
    QCOMPARE(fArea(m, l), 8750.0);

    // Make inverse: a new shape, the slide minus the selection.
    ops::Params inv;
    inv.slide = QRectF(0, 0, 1000, 1000);
    const size_t before = m.featureCount();
    QVERIFY(ops::run(m, {h, l}, Op::Inverse, inv));
    QCOMPARE(m.featureCount(), before + 1);
    QCOMPARE(fArea(m, m.selected()), 1000.0 * 1000.0 - (10000 - 400) - 8750);
    QVERIFY(m.feature(h) && m.feature(l));
}

void TestAnnotations::operationsSplit() {
    using ops::Op;
    AnnotationModel m;
    geom::MultiPolygon two = squareMp(0, 0, 100);
    two.push_back(squareMp(300, 0, 100)[0]);
    const FeatureId t = m.add(polyFeature(two, "poly_1"), "two");
    QVERIFY(ops::run(m, {t}, Op::Split, {}));
    QCOMPARE(m.featureCount(), size_t(2));
    QCOMPARE(m.feature(t)->parts.size(), size_t(1));
    QCOMPARE(m.selection().size(), size_t(2));
    const FeatureId other = m.selection()[1];
    QVERIFY(m.feature(other)->id.startsWith("poly_"));
    QVERIFY(m.feature(other)->id != "poly_1");
    m.undoStack()->undo();
    QCOMPARE(m.featureCount(), size_t(1));

    // Split by a line across it; the line is used up.
    const FeatureId sq = m.add(polyFeature(squareMp(0, 200, 100)), "sq");
    const FeatureId cut = m.add(lineFeature({QPointF(50, 190), QPointF(50, 310)}), "cut");
    QVERIFY(ops::unavailable(m, {sq, cut}, Op::SplitByLine).isEmpty());
    QVERIFY(ops::run(m, {sq, cut}, Op::SplitByLine, {}));
    QVERIFY(!m.feature(cut));
    QCOMPARE(m.selection().size(), size_t(2));
    for (FeatureId id : m.selection()) QVERIFY(std::abs(fArea(m, id) - 5000) < 5);
    m.undoStack()->undo();
    QVERIFY(m.feature(cut));
    // A line that doesn't cross it: nothing.
    const FeatureId stub = m.add(lineFeature({QPointF(50, 190), QPointF(50, 250)}), "stub");
    QString why;
    QVERIFY(!ops::run(m, {sq, stub}, Op::SplitByLine, {}, &why));
    QVERIFY(m.feature(stub));
    QVERIFY(!why.isEmpty());
}

void TestAnnotations::modifyUndo() {
    AnnotationModel m;
    const FeatureId id = m.add(makeSquare(0, 0, 10), "a");
    Layer other;
    other.name = "other";
    const LayerId lo = m.addLayer(other);
    const LayerId l0 = m.feature(id)->layer;
    QSignalSpy modified(&m, &AnnotationModel::modified);

    Feature f = *m.feature(id);
    f.parts = squareMp(100, 100, 50);
    f.properties["name"] = "moved";
    f.layer = lo;
    m.modify(id, f, "edit");
    QCOMPARE(modified.count(), 1);
    QCOMPARE(m.feature(id)->bounds, QRectF(100, 100, 50, 50));
    QCOMPARE(m.feature(id)->name(), QString("moved"));
    QCOMPARE(m.layer(lo)->features, std::vector<FeatureId>{id});
    QVERIFY(m.layer(l0)->features.empty());
    QCOMPARE(m.hitTest({120, 120}, 1), id);
    QCOMPARE(m.hitTest({5, 5}, 1), FeatureId(0));

    m.undoStack()->undo();
    QCOMPARE(m.feature(id)->bounds, QRectF(0, 0, 10, 10));
    QVERIFY(m.feature(id)->name().isEmpty());
    QCOMPARE(m.layer(l0)->features, std::vector<FeatureId>{id});
    QCOMPARE(m.hitTest({5, 5}, 1), id);
    m.undoStack()->redo();
    QCOMPARE(m.feature(id)->bounds, QRectF(100, 100, 50, 50));

    // Steps with the same merge key are one undo step (a drag).
    const int before = m.undoStack()->count();
    for (int i = 1; i <= 5; ++i) {
        Feature g = *m.feature(id);
        g.parts = squareMp(100 + i, 100, 50);
        m.modify(id, g, "drag", 42);
    }
    QCOMPARE(m.undoStack()->count(), before + 1);
    QCOMPARE(m.feature(id)->bounds.left(), 105.0);
    m.undoStack()->undo();
    QCOMPARE(m.feature(id)->bounds.left(), 100.0);
}

void TestAnnotations::multiSelect() {
    AnnotationModel m;
    const FeatureId a = m.add(makeSquare(0, 0, 10), "a");
    const FeatureId b = m.add(makeSquare(20, 0, 10), "b");
    const FeatureId c = m.add(makeSquare(40, 0, 10), "c");
    QSignalSpy sel(&m, &AnnotationModel::selectionChanged);
    m.setSelection({b, a, b});
    QCOMPARE(m.selection(), (std::vector<FeatureId>{b, a}));  // order kept, no duplicates
    QCOMPARE(m.selected(), b);
    QVERIFY(m.isSelected(a) && !m.isSelected(c));
    m.toggleSelected(c);
    m.toggleSelected(b);
    QCOMPARE(m.selection(), (std::vector<FeatureId>{a, c}));
    QCOMPARE(sel.count(), 3);
    // Deleting drops it from the selection; undo doesn't bring the selection back.
    m.remove({a}, "rm");
    QCOMPARE(m.selection(), std::vector<FeatureId>{c});
    m.undoStack()->undo();
    m.selectAll();
    QCOMPARE(m.selection().size(), size_t(3));
    m.setLayerVisible(m.layers()[0].uid, false);
    m.selectAll();
    QVERIFY(m.selection().empty());
    m.setLayerVisible(m.layers()[0].uid, true);
    QCOMPARE(m.visibleWithin(QRectF(-1, -1, 32, 12)), (std::vector<FeatureId>{a, b}));
}

// A point has no size; selecting, editing or removing it must still mark
// its tiles for repainting (a null area would be skipped or mean "all").
void TestAnnotations::pointRepaintArea() {
    AnnotationModel m;
    Feature pt;
    pt.geomType = "Point";
    pt.parts = {{QPolygonF{QPointF(500, 700)}}};
    std::vector<QRectF> areas;
    connect(&m, &AnnotationModel::changed, &m, [&](QRectF r) { areas.push_back(r); });
    const FeatureId a = m.add(pt, "add");
    Feature pt2 = pt;
    pt2.parts = {{QPolygonF{QPointF(900, 100)}}};
    const FeatureId b = m.add(pt2, "add");
    auto check = [&](const char* what) {
        QVERIFY2(!areas.empty(), what);
        QVERIFY2(!areas.back().isNull(), what);
    };
    areas.clear();
    m.setSelected(a);
    check("select");
    QVERIFY(areas.back().contains(QPointF(500, 700)));
    areas.clear();
    m.setSelection({a, b});  // adds b
    check("add to selection");
    QVERIFY(areas.back().contains(QPointF(900, 100)));
    areas.clear();
    m.setSelection({b});  // deselects a
    check("deselect");
    QVERIFY(areas.back().contains(QPointF(500, 700)));
    areas.clear();
    Feature moved = *m.feature(b);
    moved.parts = {{QPolygonF{QPointF(950, 150)}}};
    m.modify(b, moved, "move");
    check("move");
    QVERIFY(areas.back().contains(QPointF(900, 100)) && areas.back().contains(QPointF(950, 150)));
    areas.clear();
    m.remove({a}, "remove");
    check("remove");
    QVERIFY(areas.back().contains(QPointF(500, 700)));
}

void TestAnnotations::invertSelection() {
    AnnotationModel m;
    const FeatureId a = m.add(makeSquare(0, 0, 10), "a");
    const FeatureId b = m.add(makeSquare(20, 0, 10), "b");
    const FeatureId c = m.add(makeSquare(40, 0, 10), "c");
    m.setSelection({a});
    m.invertSelection();
    QCOMPARE(m.selection(), (std::vector<FeatureId>{b, c}));
    m.invertSelection();
    QCOMPARE(m.selection(), std::vector<FeatureId>{a});
    // Hidden layers stay out of it, as with Select All.
    Layer hidden;
    hidden.name = "hidden";
    m.setActiveLayer(m.addLayer(hidden));
    const FeatureId d = m.add(makeSquare(60, 0, 10), "d");
    m.setLayerVisible(m.feature(d)->layer, false);
    m.setSelected(0);
    m.invertSelection();
    QCOMPARE(m.selection(), (std::vector<FeatureId>{a, b, c}));
}

static std::vector<PathClass> testClasses() {
    return {{"Tumor", QColor(200, 0, 0)}, {"Stroma", QColor(150, 200, 150)}, {"Necrosis", QColor(50, 50, 50)}};
}

void TestAnnotations::classes() {
    AnnotationModel m;
    m.setClasses(testClasses());
    const FeatureId a = m.add(makeSquare(0, 0, 10), "a");
    const FeatureId b = m.add(makeSquare(20, 0, 10), "b");
    QCOMPARE(m.colorOf(*m.feature(a)), m.layer(m.feature(a)->layer)->color);  // unclassified: the layer's

    // Setting a class: one undo step; the color comes from the list.
    m.setClassOf({a, b}, "Tumor", "set");
    QCOMPARE(m.feature(a)->className(), QString("Tumor"));
    QCOMPARE(m.colorOf(*m.feature(a)), QColor(200, 0, 0));
    m.undoStack()->undo();
    QVERIFY(m.feature(a)->className().isEmpty());
    m.undoStack()->redo();
    // An own color wins.
    Feature own = *m.feature(b);
    own.properties["color"] = "#010203";
    m.modify(b, own, "own");
    QCOMPARE(m.colorOf(*m.feature(b)), QColor(1, 2, 3));

    // A shape's classification is just the class's name: its color lives in
    // the class list only (spec 1.0), so recoloring the class leaves the
    // shapes alone.
    QCOMPARE(m.feature(a)->properties["classification"].toObject(), QJsonObject({{"name", "Tumor"}}));
    m.setClassColor("Tumor", QColor(0, 0, 255));
    QCOMPARE(m.colorOf(*m.feature(a)), QColor(0, 0, 255));
    QCOMPARE(m.feature(a)->properties["classification"].toObject(), QJsonObject({{"name", "Tumor"}}));
    // A class without a color leaves its shapes to their layer's.
    m.setClassColor("Tumor", QColor());
    QVERIFY(!m.pathClass("Tumor")->color.isValid());
    QCOMPARE(m.colorOf(*m.feature(a)), m.layer(m.feature(a)->layer)->color);
    m.setClassColor("Tumor", QColor(0, 0, 255));

    // Shapes that bring a new class add it, with their color, which then
    // stays in the class list rather than on the shape.
    Feature c = makeSquare(40, 0, 10);
    c.properties["classification"] = QJsonObject{{"name", "Mitosis"}, {"color", QJsonArray{0, 200, 0}}};
    const FeatureId cid = m.add(c, "c");
    QVERIFY(m.pathClass("Mitosis"));
    QCOMPARE(m.pathClass("Mitosis")->color, QColor(0, 200, 0));
    QCOMPARE(m.feature(cid)->properties["classification"].toObject(), QJsonObject({{"name", "Mitosis"}}));
    m.ensureClass("Gland");
    QVERIFY(m.pathClass("Gland") && m.pathClass("Gland")->color.isValid());

    // Hidden classes aren't drawn, picked or selected by Select All.
    m.setClassVisible("Tumor", false);
    QVERIFY(m.visibleIn(QRectF(-5, -5, 100, 100)).size() == 1);
    QCOMPARE(m.hitTest(QPointF(5, 5), 1), FeatureId(0));
    m.selectAll();
    QCOMPARE(m.selection().size(), size_t(1));
    m.setClassVisible("Tumor", true);
    m.setClassVisible("", false);  // unclassified
    QCOMPARE(m.visibleIn(QRectF(-5, -5, 100, 100)).size(), size_t(3));
    m.setClassVisible("", true);

    // Rename carries the shapes along (undoably); remove unclassifies them.
    m.renameClass("Tumor", "Carcinoma");
    QVERIFY(!m.pathClass("Tumor"));
    QCOMPARE(m.feature(a)->className(), QString("Carcinoma"));
    m.undoStack()->undo();
    QCOMPARE(m.feature(a)->className(), QString("Tumor"));
    QVERIFY(m.pathClass("Tumor"));  // back, found on the shapes
    m.removeClass("Tumor");
    QVERIFY(!m.pathClass("Tumor"));
    QVERIFY(m.feature(a)->className().isEmpty());

    // The current class goes to new shapes.
    m.setCurrentClass("Stroma");
    Feature d = makeSquare(60, 0, 10);
    m.applyCurrentClass(d);
    QCOMPARE(d.className(), QString("Stroma"));
}

// Each slide's class list (order, colors, hidden ones) is saved with its
// annotations; a new slide starts with none; remembered colors carry over.
void TestAnnotations::classListPerSlide() {
    AnnotationModel m;
    QVERIFY(m.classes().empty());
    m.setClasses(testClasses());
    m.ensureClass("Gland", QColor(1, 2, 3));  // unused, still kept
    m.moveClass(3, 0);
    m.setClassVisible("Stroma", false);
    const FeatureId a = m.add(makeSquare(0, 0, 10), "a");
    m.setClassOf({a}, "Tumor", "set");

    QTemporaryDir dir;
    const QString path = writeFile(dir, "slide.json", QJsonDocument(m.layersJson()));
    AnnotationModel r;
    QString err;
    QVERIFY2(r.importFile(path, &err), qPrintable(err));
    QCOMPARE(r.classes().size(), size_t(4));
    QCOMPARE(r.classes()[0].name, QString("Gland"));
    QCOMPARE(r.classes()[0].color, QColor(1, 2, 3));
    QVERIFY(!r.classVisible("Stroma"));
    QCOMPARE(r.feature(r.layers()[0].features[0])->className(), QString("Tumor"));

    // A new slide: nothing.
    r.clear();
    QVERIFY(r.classes().empty());
    QVERIFY(r.classVisible("Stroma"));
    // A name seen before keeps its color.
    r.setRememberedColors({{"Gland", QColor(1, 2, 3)}});
    r.ensureClass("Gland");
    QCOMPARE(r.pathClass("Gland")->color, QColor(1, 2, 3));
    Feature b = makeSquare(0, 0, 10);
    b.properties["classification"] = QJsonObject{{"name", "Gland"}};  // no color of its own
    r.clear();
    r.setRememberedColors({{"Gland", QColor(1, 2, 3)}});
    r.add(b, "b");
    QCOMPARE(r.pathClass("Gland")->color, QColor(1, 2, 3));
}

void TestAnnotations::layerEdits() {
    AnnotationModel m;
    Layer la, lb;
    la.name = "A";
    lb.name = "B";
    const LayerId A = m.addLayer(la), B = m.addLayer(lb);
    m.setActiveLayer(A);
    const FeatureId a1 = m.add(makeSquare(0, 0, 10), "a1");
    const FeatureId a2 = m.add(makeSquare(5, 0, 10), "a2");
    m.setActiveLayer(B);
    const FeatureId b1 = m.add(makeSquare(2, 0, 10), "b1");
    m.setLayerLocked(A, true);

    // Order: B on top, so its shape is drawn last; swap them.
    QCOMPARE(m.visibleIn(QRectF(0, 0, 20, 20)).back(), b1);
    m.setLayerOrder({B, A});
    QCOMPARE(m.layers().back().uid, A);
    QCOMPARE(m.visibleIn(QRectF(0, 0, 20, 20)).front(), b1);

    m.setLayerName(A, "Tumor");
    m.setLayerColor(A, QColor(1, 2, 3));
    m.setLayerOpacity(A, 0.5);
    QCOMPARE(m.layer(A)->name, QString("Tumor"));
    QCOMPARE(m.layer(A)->color, QColor(1, 2, 3));
    QCOMPARE(m.layer(A)->opacity, 0.5);

    // Delete a layer with its shapes; undo brings both back as they were.
    const int n0 = m.undoStack()->index();
    m.removeLayer(A, "delete");
    QCOMPARE(m.layers().size(), size_t(1));
    QVERIFY(!m.feature(a1) && !m.feature(a2));
    QCOMPARE(m.undoStack()->index(), n0 + 1);
    m.undoStack()->undo();
    QCOMPARE(m.layers().size(), size_t(2));
    QCOMPARE(m.layers().back().uid, A);
    QCOMPARE(m.layer(A)->features, (std::vector<FeatureId>{a1, a2}));
    QVERIFY(m.layer(A)->locked);
    QCOMPARE(m.layer(A)->name, QString("Tumor"));
    m.undoStack()->redo();
    QVERIFY(!m.feature(a1));
    m.undoStack()->undo();

    // Move shapes to another layer, undoably.
    m.moveToLayer({b1}, A, "move");
    QCOMPARE(m.feature(b1)->layer, A);
    QCOMPARE(m.layer(A)->features.back(), b1);
    m.undoStack()->undo();
    QCOMPARE(m.feature(b1)->layer, B);
}

void TestAnnotations::locking() {
    AnnotationModel m;
    const FeatureId a = m.add(makeSquare(0, 0, 10), "a");
    Feature locked = makeSquare(20, 0, 10);
    locked.properties["isLocked"] = true;  // QuPath's flag
    const FeatureId b = m.add(locked, "b");
    QVERIFY(!m.isLocked(a) && m.isLocked(b));
    m.setSelection({a, b});
    QCOMPARE(m.editableSelection(), std::vector<FeatureId>{a});
    m.setLayerLocked(m.layers()[0].uid, true);
    QVERIFY(m.isLocked(a));
    QVERIFY(m.editableSelection().empty());
    // The layer lock round-trips through the wsi-viewer layer file.
    QTemporaryDir dir;
    QString err;
    QVERIFY(m.exportFile(dir.filePath("l.json"), annio::Format::Json, &err));
    AnnotationModel m2;
    QVERIFY(m2.importFile(dir.filePath("l.json"), &err));
    QVERIFY(m2.layers()[0].locked);
    QVERIFY(m2.isLocked(m2.layers()[0].features[1]));
}

namespace {
// A minimal DICOM Part 10 whole-slide instance, enough for libwsireader to
// list it: file meta (with its group length), the identifying elements, a
// 16x16 single-frame image and encapsulated Pixel Data holding one tiny
// JPEG item. Every file gets its own SOP Instance UID.
QByteArray dicomFile(const QString& series, const QString& container,
                     const char* sopClass = "1.2.840.10008.5.1.4.1.1.77.1.6") {
    static int instance = 0;
    const QByteArray sop = "1.2.99." + QByteArray::number(++instance);
    QByteArray b;
    auto le16 = [&](quint16 v) { b += char(v & 0xFF); b += char(v >> 8); };
    auto le32 = [&](quint32 v) { for (int i = 0; i < 4; ++i) b += char((v >> (8 * i)) & 0xFF); };
    auto elem = [&](quint16 g, quint16 e, const char* vr, QByteArray v) {
        if (v.size() % 2) v += (qstrcmp(vr, "UI") == 0 || qstrcmp(vr, "OB") == 0) ? '\0' : ' ';
        le16(g); le16(e);
        b += vr;
        if (qstrcmp(vr, "OB") == 0) { le16(0); le32(quint32(v.size())); }
        else le16(quint16(v.size()));
        b += v;
    };
    auto us = [](quint16 v) { return QByteArray(1, char(v & 0xFF)) + char(v >> 8); };
    auto ul = [](quint32 v) { QByteArray r; for (int i = 0; i < 4; ++i) r += char((v >> (8 * i)) & 0xFF); return r; };

    elem(0x0002, 0x0001, "OB", QByteArray("\0\1", 2));
    elem(0x0002, 0x0002, "UI", sopClass);
    elem(0x0002, 0x0003, "UI", sop);
    elem(0x0002, 0x0010, "UI", "1.2.840.10008.1.2.4.50");  // JPEG baseline
    const QByteArray meta = b;
    b.clear();
    elem(0x0002, 0x0000, "UL", ul(quint32(meta.size())));
    b = QByteArray(128, '\0') + "DICM" + b + meta;

    elem(0x0008, 0x0008, "CS", QByteArray("ORIGINAL") + char(92) + "PRIMARY" + char(92) + "VOLUME" + char(92) + "NONE");
    elem(0x0008, 0x0016, "UI", sopClass);
    elem(0x0008, 0x0018, "UI", sop);
    elem(0x0008, 0x103E, "LO", "Level");
    elem(0x0020, 0x000D, "UI", "1.2.9");
    elem(0x0020, 0x000E, "UI", series.toLatin1());
    elem(0x0028, 0x0002, "US", us(3));
    elem(0x0028, 0x0004, "CS", "YBR_FULL_422");
    elem(0x0028, 0x0008, "IS", "1");
    elem(0x0028, 0x0010, "US", us(16));
    elem(0x0028, 0x0011, "US", us(16));
    elem(0x0028, 0x0100, "US", us(8));
    elem(0x0028, 0x0101, "US", us(8));
    elem(0x0028, 0x0102, "US", us(7));
    elem(0x0028, 0x0103, "US", us(0));
    elem(0x0040, 0x0512, "LO", container.toLatin1());
    elem(0x0048, 0x0006, "UL", ul(16));
    elem(0x0048, 0x0007, "UL", ul(16));
    // Pixel Data, encapsulated: an empty offset table, one item, the end.
    le16(0x7FE0); le16(0x0010); b += "OB"; le16(0); le32(0xFFFFFFFF);
    le16(0xFFFE); le16(0xE000); le32(0);
    le16(0xFFFE); le16(0xE000); le32(4); b += QByteArray("\xFF\xD8\xFF\xD9", 4);
    le16(0xFFFE); le16(0xE0DD); le32(0);
    return b;
}
}  // namespace

// Open Folder: which folders are one slide, and which slides a folder holds,
// including DICOM files of several slides dumped into one folder.
void TestAnnotations::slideFolderScan() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto put = [&](const QString& rel, const QByteArray& data = {}) {
        QDir().mkpath(QFileInfo(dir.filePath(rel)).absolutePath());
        QFile f(dir.filePath(rel));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    };
    put("case10.svs");
    put("case2.SVS");
    put("notes.txt");
    put("label.png");
    put("a.dzi");
    put("a_files/0/0_0.jpeg");     // the DZI's tiles: not searched
    put("a_associated/label.svs"); // exported associated images: skipped
    put("series/level-0.dcm", dicomFile("1.2.1", "S1"));  // one DICOM slide: the folder
    put("series/level-1.dcm", dicomFile("1.2.1", "S1"));
    put("case/b-level-0.dcm", dicomFile("1.2.2", "S2"));  // two slides' files in one folder
    put("case/a-level-0.dcm", dicomFile("1.2.3", "S3"));
    put("case/a-level-1", dicomFile("1.2.3", "S3"));  // no extension: found by its preamble
    put("case/b-label.dcm", dicomFile("1.2.2", "S2"));
    put("case/other.dcm", dicomFile("1.2.4", "X", "1.2.840.10008.5.1.4.1.1.7"));  // not a slide
    put("m.mrxs");                 // a MIRAX slide: the .mrxs is listed,
    put("m/Slidedat.ini");         // its data folder isn't searched
    put("m/Data0000.dat");
    put("sub/deep.ndpi");
    put("sub/inner/x.tiff");

    const QList<DicomSeries> a = Slide::dicomSeries(dir.filePath("case/a-level-0.dcm"));
    QCOMPARE(a.size(), 1);
    QCOMPARE(a[0].uid, QStringLiteral("1.2.3"));
    QCOMPARE(a[0].containerId, QStringLiteral("S3"));
    QCOMPARE(a[0].description, QStringLiteral("Level"));
    QCOMPARE(Slide::dicomSeries(dir.filePath("case")).size(), 2);  // other.dcm isn't a slide
    QVERIFY(Slide::dicomSeries(dir.filePath("case10.svs")).isEmpty());

    QVERIFY(!slidefolder::isSlideFolder(dir.path()));
    QVERIFY(slidefolder::isSlideFolder(dir.filePath("series")));
    QVERIFY(!slidefolder::isSlideFolder(dir.filePath("case")));

    auto rel = [&](const QStringList& paths) {
        QStringList out;
        for (const QString& p : paths) out << QDir(dir.path()).relativeFilePath(p);
        return out;
    };
    // One slide per series, opened through its first file (by name).
    QCOMPARE(rel(slidefolder::dicomSlides(dir.filePath("case"))), (QStringList{"case/a-level-0.dcm", "case/b-label.dcm"}));
    QCOMPARE(rel(slidefolder::slidesIn(dir.path(), false)),
             (QStringList{"a.dzi", "case/a-level-0.dcm", "case/b-label.dcm", "case2.SVS", "case10.svs", "m.mrxs", "series"}));
    QCOMPARE(rel(slidefolder::slidesIn(dir.path(), true)),
             (QStringList{"a.dzi", "case/a-level-0.dcm", "case/b-label.dcm", "case2.SVS", "case10.svs", "m.mrxs",
                          "series", "sub/deep.ndpi", "sub/inner/x.tiff"}));
    // Opening the mixed folder itself lists its series.
    QCOMPARE(rel(slidefolder::slidesIn(dir.filePath("case"), false)), (QStringList{"case/a-level-0.dcm", "case/b-label.dcm"}));
    QVERIFY(slidefolder::slidesIn(dir.filePath("a_files"), true).isEmpty());
}

// Gallery pictures: the thumbnail rendered from the pyramid (wr_thumbnail),
// with and without color management, and the label.
void TestAnnotations::slideThumbnail() {
    const QString path = qEnvironmentVariable("OPENSCOPE_TEST_SLIDE");
    if (path.isEmpty()) QSKIP("set OPENSCOPE_TEST_SLIDE");
    QString err;
    std::unique_ptr<Slide> s = Slide::open(path, &err);
    QVERIFY2(s, qPrintable(err));
    const QImage plain = s->thumbnailImage(256);
    QVERIFY(!plain.isNull());
    QCOMPARE(std::max(plain.width(), plain.height()), 256);
    const double aspect = s->size().width() / s->size().height();
    QVERIFY(qAbs(double(plain.width()) / plain.height() - aspect) < 0.02 * aspect);
    // A stored thumbnail that fits and has the pyramid's shape is used as is.
    const QImage stored = s->storedThumbnail(256);
    if (!stored.isNull()) QCOMPARE(plain, stored);
    if (s->setColorManagement(true)) {
        // Rendered from the pyramid instead when the stored one has no
        // profile of its own, which rounds the short side its own way.
        const QImage managed = s->thumbnailImage(256);
        QCOMPARE(std::max(managed.width(), managed.height()), 256);
        QVERIFY(qAbs(managed.width() - plain.width()) <= 1 && qAbs(managed.height() - plain.height()) <= 1);
        QVERIFY(managed != plain);  // the slide's profile was applied
    }
    // A label has no profile of its own: the same with color management on.
    const QImage label = s->associatedImage("label", 256);
    if (!label.isNull()) {
        s->setColorManagement(false);
        QCOMPARE(s->associatedImage("label", 256), label);
    }
}

// View rotation: the view turns in quarter turns clockwise, slide
// coordinates stay as stored, and window and slide positions map both ways.
void TestAnnotations::viewRotation() {
    SlideView v;
    v.resize(800, 600);
    v.setViewport({1000, 500, 2});  // slide (1000, 500) at the window's center, 2 px per slide px
    auto near = [](QPointF a, QPointF b) { return QLineF(a, b).length() < 1e-9; };
    const QPointF c(400, 300);
    for (int rot : {0, 90, 180, 270}) {
        v.setRotation(rot);
        QCOMPARE(v.rotation(), rot);
        QVERIFY(near(v.toWindow({1000, 500}), c));  // the center stays put
        for (QPointF w : {QPointF(0, 0), QPointF(800, 600), QPointF(123, 456)})
            QVERIFY2(near(v.toWindow(v.toSlide(w)), w), qPrintable(QStringLiteral("rot %1").arg(rot)));
    }
    // 90° clockwise: the slide's +x points down the screen, its +y left.
    v.setRotation(90);
    QVERIFY(near(v.toWindow({1010, 500}), c + QPointF(0, 20)));
    QVERIFY(near(v.toWindow({1000, 510}), c + QPointF(-20, 0)));
    v.setRotation(-90);  // normalized
    QCOMPARE(v.rotation(), 270);
    QVERIFY(near(v.toWindow({1010, 500}), c + QPointF(0, -20)));
    v.setRotation(450);
    QCOMPARE(v.rotation(), 90);
}

// A MIRAX thumbnail has no white seams (OPENSCOPE_TEST_MRXS: CMU-2.mrxs, whose
// smallest levels had 1-px white columns between cameras before wsireader
// v0.73). A seam: a column brighter than both columns 2 px away in most rows
// where those are tissue (on CMU-2: 90-100% of rows with the seams, at most
// 50% without).
void TestAnnotations::mrxsThumbnailSeams() {
    const QString path = qEnvironmentVariable("OPENSCOPE_TEST_MRXS");
    if (path.isEmpty()) QSKIP("set OPENSCOPE_TEST_MRXS");
    QString err;
    std::unique_ptr<Slide> s = Slide::open(path, &err);
    QVERIFY2(s, qPrintable(err));
    const QImage t = s->thumbnailImage(320).convertToFormat(QImage::Format_Grayscale8);
    QVERIFY(!t.isNull());
    for (int x = 2; x + 2 < t.width(); ++x) {
        int rows = 0, brighter = 0;
        for (int y = 0; y < t.height(); ++y) {
            const uchar* r = t.constScanLine(y);
            const int side = std::max(r[x - 2], r[x + 2]);
            if (side < 215) {
                ++rows;
                brighter += r[x] - side > 12;
            }
        }
        QVERIFY2(rows < 20 || brighter * 10 < rows * 7,
                 qPrintable(QStringLiteral("seam at x = %1 (%2 of %3 rows)").arg(x).arg(brighter).arg(rows)));
    }
}

// Label orientation: a printed label turned each of the four ways is turned
// back upright, confidently, in a few ms.
void TestAnnotations::labelOrientation() {
    QImage label(420, 400, QImage::Format_RGB32);
    label.fill(QColor(236, 236, 230));
    {
        QPainter p(&label);
        p.setRenderHint(QPainter::TextAntialiasing);
        QFont f(QStringLiteral("Arial"));
        f.setPixelSize(34);
        f.setBold(true);
        p.setFont(f);
        p.setPen(QColor(25, 25, 25));
        const char* lines[] = {"S10-39847", "Human Bone", "Marrow, c.s.", "H&E  2/14/2024", "Johns Hopkins"};
        for (int i = 0; i < 5; ++i) p.drawText(28, 70 + i * 68, QString::fromLatin1(lines[i]));
    }
    QElapsedTimer t;
    for (int turn : {0, 90, 180, 270}) {
        const QImage stored = turn ? label.transformed(QTransform().rotate(turn)) : label;
        t.start();
        const labelorientation::Result r = labelorientation::detect(stored);
        const qint64 ms = t.elapsed();
        QVERIFY2(r.confidence > 0, "the model didn't run");
        QVERIFY2(r.rotation == (360 - turn) % 360,
                 qPrintable(QStringLiteral("stored turned %1: got %2 (confidence %3)").arg(turn).arg(r.rotation).arg(r.confidence)));
        QVERIFY2(r.confidence >= labelorientation::kMinConfidence, qPrintable(QString::number(r.confidence)));
        if (turn) QVERIFY2(ms < 100, qPrintable(QStringLiteral("%1 ms").arg(ms)));  // the first call also loads the model
    }
}

// On a folder of real labels (LABEL_SET: NNN.png and gold.json, as the
// gold-standard tool writes it): accuracy, and how many are confident.
// How long each part of a Gallery card's load takes, per slide, and how long
// the whole folder takes with the Gallery's thread pool. Set GALLERY_TIMING to
// a folder; it doesn't check anything. Stages are as SlideGallery::load runs
// them with label orientation set to detect.
void TestAnnotations::galleryTiming() {
    const QString dir = qEnvironmentVariable("GALLERY_TIMING");
    if (dir.isEmpty()) QSKIP("set GALLERY_TIMING to a folder of slides");
    QElapsedTimer t;
    t.start();
    const QStringList slides = slidefolder::slidesIn(dir, false);
    std::printf("folder scan: %d slides in %lld ms\n", int(slides.size()), t.elapsed());
    // Which slides' stored thumbnails are used, for the Gallery (320) and the
    // navigator (512). GALLERY_TIMING_OUT: also save each card's thumbnail.
    std::printf("\n%-44s %-22s %s\n", "slide", "stored thumbnail", "used at 320 / 512");
    for (const QString& p : slides) {
        QString err;
        std::unique_ptr<Slide> s = Slide::open(p, &err);
        if (!s) continue;
        const QImage stored = s->associatedImage("thumbnail", 1 << 20);
        std::printf("%-44s %-22s %s / %s\n", qPrintable(QDir(dir).relativeFilePath(p).right(44)),
                    stored.isNull() ? "none" : qPrintable(QStringLiteral("%1x%2").arg(stored.width()).arg(stored.height())),
                    s->storedThumbnail(320).isNull() ? "no" : "yes", s->storedThumbnail(512).isNull() ? "no" : "yes");
        const QString out = qEnvironmentVariable("GALLERY_TIMING_OUT");
        if (!out.isEmpty()) s->thumbnailImage(320).save(out + "/" + QFileInfo(p).completeBaseName() + ".png");
    }
    std::printf("\n");
    labelorientation::detect(QImage(64, 64, QImage::Format_RGB32));  // load the model first

    struct Times { double open = 0, label = 0, detect = 0, thumb = 0, series = 0, saved = 0, total = 0; };
    // One card's load. "open" includes turning color management on (the
    // Gallery follows the viewer's setting).
    auto loadOne = [](const QString& path, bool cm, Times* tm) {
        QElapsedTimer all, t;
        all.start();
        t.start();
        auto lap = [&t] { const double ms = t.nsecsElapsed() / 1e6; t.restart(); return ms; };
        QString err;
        std::unique_ptr<Slide> s = Slide::open(path, &err);
        if (s) s->setColorManagement(cm);
        tm->open = lap();
        if (s) {
            QImage label = s->associatedImage("label", std::max(192, labelorientation::kDetectSide));
            tm->label = lap();
            if (!label.isNull()) labelorientation::detect(label);
            tm->detect = lap();
            s->thumbnailImage(320);
            tm->thumb = lap();
            if (QFileInfo(path).isFile()) Slide::dicomSeries(path);
            tm->series = lap();
            autosave::savedCount(autosave::slideKey(path));
            tm->saved = lap();
        }
        tm->total = all.nsecsElapsed() / 1e6;
    };

    const int appThreads = std::clamp(QThread::idealThreadCount() / 2, 1, 4);
    for (bool cm : {false, true}) {
        std::printf("\n=== color management %s ===\n", cm ? "on" : "off");
        // The whole folder as the Gallery loads it, at several pool sizes.
        // The first pass may read files the system hasn't cached yet.
        for (int threads : {appThreads, 1, 2, 4, 8}) {
            QThreadPool pool;
            pool.setMaxThreadCount(threads);
            std::mutex mu;
            double worst = 0;
            t.restart();
            for (const QString& p : slides)
                pool.start([&, p] {
                    Times tm;
                    loadOne(p, cm, &tm);
                    std::lock_guard<std::mutex> lock(mu);
                    worst = std::max(worst, tm.total);
                });
            pool.waitForDone();
            std::printf("pool %d thread(s)%s: all %d cards in %lld ms (slowest card %.0f ms)\n", threads,
                        threads == appThreads ? " [app]" : "", int(slides.size()), t.elapsed(), worst);
        }

        // One at a time, warm, each stage.
        std::printf("\n%-44s %7s %7s %7s %7s %7s %7s %8s\n", "slide", "open", "label", "detect", "thumb", "series", "saved", "total");
        Times sum;
        for (const QString& p : slides) {
            Times tm;
            loadOne(p, cm, &tm);
            sum.open += tm.open; sum.label += tm.label; sum.detect += tm.detect; sum.thumb += tm.thumb;
            sum.series += tm.series; sum.saved += tm.saved; sum.total += tm.total;
            QString name = QDir(dir).relativeFilePath(p);
            if (name.size() > 44) name = QStringLiteral("...") + name.right(41);
            std::printf("%-44s %7.0f %7.0f %7.0f %7.0f %7.0f %7.0f %8.0f\n", qPrintable(name), tm.open, tm.label, tm.detect,
                        tm.thumb, tm.series, tm.saved, tm.total);
        }
        std::printf("%-44s %7.0f %7.0f %7.0f %7.0f %7.0f %7.0f %8.0f\n", "SUM", sum.open, sum.label, sum.detect, sum.thumb,
                    sum.series, sum.saved, sum.total);
    }
    std::fflush(stdout);
}

void TestAnnotations::labelOrientationSet() {
    const QString dir = qEnvironmentVariable("LABEL_SET");
    if (dir.isEmpty()) QSKIP("set LABEL_SET");
    QFile f(dir + "/gold.json");
    QVERIFY(f.open(QIODevice::ReadOnly));
    int n = 0, right = 0, confident = 0, confidentWrong = 0;
    qint64 total = 0;
    QElapsedTimer t;
    for (const QJsonValue& v : QJsonDocument::fromJson(f.readAll()).array()) {
        const QJsonObject o = v.toObject();
        if (!o.value("rotation").isDouble()) continue;  // ambiguous or not done
        const int truth = o.value("rotation").toInt();
        QImage img(dir + "/" + o.value("file").toString());
        QVERIFY(!img.isNull());
        // LABEL_SIDE: shrink first, as the gallery reads labels (192 px).
        const int side = qEnvironmentVariableIntValue("LABEL_SIDE");
        if (side > 0 && std::max(img.width(), img.height()) > side)
            img = img.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        for (int turn : {0, 90, 180, 270}) {  // each label in all four stored turns
            const QImage stored = turn ? img.transformed(QTransform().rotate(turn)) : img;
            t.start();
            const labelorientation::Result r = labelorientation::detect(stored);
            total += t.nsecsElapsed();
            const bool ok = r.rotation == ((truth - turn) % 360 + 360) % 360;
            ++n;
            right += ok;
            if (r.confidence >= labelorientation::kMinConfidence) {
                ++confident;
                confidentWrong += !ok;
            }
            if (!ok || (turn == 0 && qEnvironmentVariableIsSet("LABEL_VERBOSE")))
                qInfo("%s stored +%d: truth %d, got %d (confidence %.2f)%s", qPrintable(o.value("file").toString()), turn,
                      ((truth - turn) % 360 + 360) % 360, r.rotation, r.confidence, ok ? "" : " WRONG");
        }
    }
    qInfo("labels: %d/%d right; %d confident, %d of those wrong; %.1f ms each", right, n, confident, confidentWrong,
          total / 1e6 / std::max(n, 1));
    QVERIFY(n > 0);
}

// Tissue finder on a made-up slide: pale glass with a little noise, a pink
// disk of tissue with one big and one small hole, a speck of dust, an
// unscanned (pure white) margin and a band of brighter glass.
void TestAnnotations::tissueCore() {
    const int w = 400, h = 300;
    QImage img(w, h, QImage::Format_RGBA8888);
    quint32 rng = 12345;
    auto noise = [&rng] { rng = rng * 1664525u + 1013904223u; return int(rng >> 29) - 4; };  // -4..3
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            QColor c(232 + noise(), 230 + noise(), 236 + noise());  // glass
            const double d = std::hypot(x - 200.0, y - 150.0);
            const bool bigHole = std::hypot(x - 170.0, y - 150.0) < 15;
            const bool smallHole = std::hypot(x - 240.0, y - 150.0) < 2;
            if (d < 100 && !bigHole && !smallHole) c = QColor(200 + noise(), 120 + noise(), 170 + noise());  // H&E pink
            if (std::hypot(x - 30.0, y - 30.0) < 2) c = QColor(90, 60, 90);  // dust
            if (x >= w - 20) c = Qt::white;  // unscanned
            if (y < 15) c = QColor(246 + noise() / 2, 245 + noise() / 2, 249 + noise() / 2);  // brighter glass
            img.setPixelColor(x, y, c);
        }
    const tissue::Scores sc = tissue::score(img);
    QCOMPARE(sc.w, w);
    QVERIFY2(qAbs(sc.glassL - 92) < 3, qPrintable(QString::number(sc.glassL)));  // the glass, not the white margin
    QVERIFY2(sc.autoThreshold >= 3 && sc.autoThreshold < 40, qPrintable(QString::number(sc.autoThreshold)));

    tissue::Params p;
    p.minPiece = 50;  // drops the dust (about 13 px)
    p.minHole = 50;   // fills the small hole, keeps the big one (about 700 px)
    const std::vector<uint8_t> m = tissue::mask(sc, p);
    QVERIFY(!m[size_t(30) * w + 30]);    // dust gone
    QVERIFY(m[size_t(150) * w + 240]);   // small hole filled
    QVERIFY(!m[size_t(150) * w + 170]);  // big hole kept
    QVERIFY(!m[size_t(150) * w + 390]);  // the white margin isn't tissue
    QVERIFY(!m[size_t(5) * w + 100]);    // nor is glass brighter than the rest
    QVERIFY(m[size_t(150) * w + 250]);

    // Outlines in level-0 px of a slide 10x the picture's size.
    const geom::MultiPolygon t = tissue::outline(m, w, h, QSizeF(4000, 3000), false);
    QCOMPARE(int(t.size()), 1);
    QCOMPARE(int(t[0].size()), 2);  // the disk and its big hole
    const double expected = 3.14159265358979 * (100 * 100 - 15 * 15) * 100;
    QVERIFY2(qAbs(geom::area(geom::normalized(t)) / expected - 1) < 0.03, qPrintable(QString::number(geom::area(t) / expected)));
    const geom::MultiPolygon g = tissue::outline(m, w, h, QSizeF(4000, 3000), true);
    // Glass: the slide less the disk, plus the big hole as its own piece.
    QCOMPARE(int(g.size()), 2);
    QVERIFY(qAbs(geom::area(geom::normalized(g)) - (4000.0 * 3000 - expected)) < 0.03 * expected);
}

// Tissue finder's border refinement: a pink disk with a faint haze around it
// (as JPEG ringing and stray stain leave), on a picture 4x bigger than the
// one the mask is found on. The refined border is the disk's, to within an
// edge px or so, and leaves the haze out.
void TestAnnotations::tissueRefine() {
    const int W = 1600, H = 1200, f = 4;
    QImage edge(W, H, QImage::Format_RGBA8888);
    quint32 rng = 777;
    auto noise = [&rng] { rng = rng * 1664525u + 1013904223u; return int(rng >> 29) - 4; };
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const double d = std::hypot(x - 800.0, y - 600.0);
            QColor c(232 + noise(), 230 + noise(), 236 + noise());  // glass
            if (d >= 400 && d < 430 && ((x / 8 + y / 8) % 2)) c = QColor(226, 224, 230);  // haze, ~2.5 ΔE, blocky
            if (d < 400) c = QColor(200 + noise(), 120 + noise(), 170 + noise());
            edge.setPixelColor(x, y, c);
        }
    const QImage pic = tissue::shrink(edge, f);
    QCOMPARE(pic.size(), QSize(W / f, H / f));
    const tissue::Scores sc = tissue::score(pic, edge, f);
    QCOMPARE(sc.ew, W);
    tissue::Params p;
    p.closeRadius = 2;  // closing rounds outward a little on the coarse mask
    const std::vector<uint8_t> coarse = tissue::mask(sc, p);
    const std::vector<uint8_t> fine = tissue::refine(sc, coarse, p);
    QCOMPARE(fine.size(), size_t(W) * H);
    size_t n = 0;
    for (uint8_t v : fine) n += v;
    const double disk = 3.14159265358979 * 400 * 400;
    QVERIFY2(qAbs(n / disk - 1) < 0.01, qPrintable(QString::number(n / disk)));
    QVERIFY(!fine[size_t(600) * W + 800 + 410]);  // in the haze
    QVERIFY(fine[size_t(600) * W + 800 + 395]);   // just inside the disk
    // Without edge scores, refine hands the mask back.
    tissue::Scores plain = tissue::score(pic);
    QCOMPARE(tissue::refine(plain, coarse, p), coarse);
}

// Tissue finder on the test slide: fast enough to run from a menu, and the
// result is plausible (CMU-2 is mostly glass, with a few tissue pieces).
void TestAnnotations::tissueSlide() {
    const QString path = qEnvironmentVariable("OPENSCOPE_TEST_SLIDE");
    if (path.isEmpty()) QSKIP("set OPENSCOPE_TEST_SLIDE");
    QString err;
    std::unique_ptr<Slide> s = Slide::open(path, &err);
    QVERIFY2(s, qPrintable(err));
    QElapsedTimer clock;
    clock.start();
    const QImage edge = tissue::slideImage(*s, tissue::kEdgeLongSide);
    const qint64 readMs = clock.restart();
    QVERIFY(!edge.isNull());
    QCOMPARE(std::max(edge.width(), edge.height()), tissue::kEdgeLongSide);
    const int scale = tissue::kEdgeLongSide / tissue::kLongSide;
    const QImage img = tissue::shrink(edge, scale);
    QCOMPARE(std::max(img.width(), img.height()), tissue::kLongSide);
    const tissue::Scores sc = tissue::score(img, edge, scale);
    // The dialog's defaults: bridge 20 µm, pieces from 0.01 mm², holes from 0.02 mm².
    tissue::Params p;
    const double um = std::sqrt(s->mppX() * s->mppY()) * s->size().width() / sc.w;
    if (um > 0) {
        p.closeRadius = int(std::lround(20 / um / 2));
        p.minPiece = int(std::lround(0.01e6 / (um * um)));
        p.minHole = int(std::lround(0.02e6 / (um * um)));
    }
    const std::vector<uint8_t> m = tissue::refine(sc, tissue::mask(sc, p), p);
    QCOMPARE(m.size(), size_t(sc.ew) * sc.eh);
    const qint64 maskMs = clock.restart();
    const geom::MultiPolygon t = tissue::outline(m, sc.ew, sc.eh, s->size(), false);
    const geom::MultiPolygon n = geom::normalized(t);
    const qint64 outlineMs = clock.elapsed();
    const double frac = geom::area(n) / (s->size().width() * s->size().height());
    qInfo("tissue: read %lld ms, score+mask %lld ms, outline+normalize %lld ms; glass L %.1f, auto %.1f, tissue %.1f%%, %d vertices",
          readMs, maskMs, outlineMs, sc.glassL, sc.autoThreshold, frac * 100, geom::vertexCount(n));
    QVERIFY(frac > 0.02 && frac < 0.6);
    QVERIFY(readMs + maskMs + outlineMs < 8000);
}

// Find Tissue's dialog: reads the slide off the UI thread, previews, and
// hands back the shapes for what was chosen.
void TestAnnotations::tissueDialog() {
    const QString path = qEnvironmentVariable("OPENSCOPE_TEST_SLIDE");
    if (path.isEmpty()) QSKIP("set OPENSCOPE_TEST_SLIDE");
    QString err;
    std::unique_ptr<Slide> s = Slide::open(path, &err);
    QVERIFY2(s, qPrintable(err));
    TissueDialog d(s.get());
    d.show();
    auto* buttons = d.findChild<QDialogButtonBox*>();
    QVERIFY(buttons);
    QTRY_VERIFY_WITH_TIMEOUT(buttons->button(QDialogButtonBox::Ok)->isEnabled(), 10000);
    auto* output = d.findChildren<QComboBox*>().first();
    output->setCurrentIndex(output->findData(TissueDialog::Both));
    const std::vector<TissueDialog::Result> r = d.results();
    QCOMPARE(int(r.size()), 2);
    QCOMPARE(r[0].name, QStringLiteral("Tissue"));
    QCOMPARE(r[1].name, QStringLiteral("Background"));
    // Together they cover the slide.
    const double total = geom::area(geom::normalized(r[0].shape)) + geom::area(geom::normalized(r[1].shape));
    QVERIFY(qAbs(total / (s->size().width() * s->size().height()) - 1) < 0.01);
}

// Magic wand: color matching in CIELAB, and outlines on pixel edges.
void TestAnnotations::wandCore() {
    float L, a, b;
    wand::toLab(255, 255, 255, &L, &a, &b);
    QVERIFY(qAbs(L - 100) < 0.05 && qAbs(a) < 0.05 && qAbs(b) < 0.05);
    wand::toLab(255, 0, 0, &L, &a, &b);  // sRGB red: 53.24, 80.09, 67.20
    QVERIFY2(qAbs(L - 53.24) < 0.1 && qAbs(a - 80.09) < 0.1 && qAbs(b - 67.20) < 0.1, qPrintable(QStringLiteral("%1 %2 %3").arg(L).arg(a).arg(b)));

    // White, with a red 8x8 square (a 2x2 white hole in it) and a red 3x3
    // square apart from it.
    QImage img(20, 20, QImage::Format_RGBA8888);
    img.fill(Qt::white);
    for (int y = 4; y < 12; ++y)
        for (int x = 4; x < 12; ++x) img.setPixelColor(x, y, QColor(200, 30, 40));
    for (int y = 7; y < 9; ++y)
        for (int x = 7; x < 9; ++x) img.setPixelColor(x, y, Qt::white);
    for (int y = 15; y < 18; ++y)
        for (int x = 15; x < 18; ++x) img.setPixelColor(x, y, QColor(205, 35, 40));  // ΔE ~ 2 from the big one
    wand::Params p;
    p.tolerance = 10;
    p.sample = 1;
    int n = 0;
    std::vector<uint8_t> mask = wand::select(img, QPoint(5, 5), p, &n);
    QCOMPARE(n, 60);  // contiguous: the big square less its hole
    geom::MultiPolygon mp = wand::outline(mask, 20, 20);
    QCOMPARE(mp.size(), size_t(1));
    QCOMPARE(mp[0].size(), size_t(2));  // exterior and the hole
    QCOMPARE(geom::area(mp), 60.0);
    QCOMPARE(geom::area(wand::outline(mask, 20, 20, 5)), 64.0);  // the 4-px hole filled
    p.contiguous = false;
    mask = wand::select(img, QPoint(5, 5), p, &n);
    QCOMPARE(n, 69);
    mp = wand::outline(mask, 20, 20);
    QCOMPARE(mp.size(), size_t(2));
    QCOMPARE(geom::area(mp), 69.0);
    QCOMPARE(geom::area(wand::outline(mask, 20, 20, 10)), 64.0);  // 9-px piece and 4-px hole dropped
    QVERIFY(wand::select(img, QPoint(-1, 3), p).empty());

    // Pixels touching only at a corner stay separate (4-connectivity),
    // including a checkerboard's saddles.
    QCOMPARE(wand::outline({1, 0, 0, 1}, 2, 2).size(), size_t(2));
    QCOMPARE(wand::outline({1, 0, 1, 0, 1, 0, 1, 0, 1}, 3, 3).size(), size_t(5));
    QCOMPARE(geom::area(wand::outline({1, 0, 1, 0, 1, 0, 1, 0, 1}, 3, 3)), 5.0);
    // An island in a hole.
    std::vector<uint8_t> ring(49, 1);
    for (int y = 1; y < 6; ++y)
        for (int x = 1; x < 6; ++x) ring[size_t(y) * 7 + x] = 0;
    ring[3 * 7 + 3] = 1;
    mp = wand::outline(ring, 7, 7);
    QCOMPARE(mp.size(), size_t(2));
    QCOMPARE(geom::area(mp), 25.0);
}

// The wand on a real slide: a click picks a region around it; the subtract
// version cuts the same region away again.
void TestAnnotations::wandTool() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    tool.setMode(AnnotationTool::Wand);
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(400, 300));
    QCOMPARE(m.featureCount(), size_t(1));
    const Feature* f = m.feature(m.layers()[0].features[0]);
    QCOMPARE(f->name(), QString("Wand"));
    QVERIFY(f->id.startsWith("wand_"));
    QVERIFY(geom::isArea(*f));
    QVERIFY(f->bounds.contains(QPointF(10000, 10000)));
    QVERIFY(geom::area(geom::fromFeature(*f)) > 0);
    QVERIFY(m.isSelected(m.layers()[0].features[0]));
    tool.setSubtract(true);
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(400, 300));
    QCOMPARE(m.featureCount(), size_t(0));
    m.undoStack()->undo();
    m.undoStack()->undo();
    QCOMPARE(m.featureCount(), size_t(0));
}

// Smart outline without the model: masks from the 256 grid, and the order
// candidates are offered in.
void TestAnnotations::samCore() {
    using sam::kLow;
    sam::Candidates c;
    c.logits.assign(size_t(4) * kLow * kLow, -5.f);
    auto fill = [&](int k, QRect cells) {
        for (int y = cells.top(); y <= cells.bottom(); ++y)
            for (int x = cells.left(); x <= cells.right(); ++x) c.logits[(size_t(k) * kLow + y) * kLow + x] = 5.f;
    };
    // A 1024 x 512 image covers 256 x 128 grid cells. 1: a small object;
    // 2: nearly the same; 3: almost the whole image, SAM's favorite.
    fill(1, QRect(100, 50, 40, 40));
    fill(2, QRect(100, 50, 40, 41));
    fill(3, QRect(0, 0, 250, 128));
    c.iou[1] = 0.90f;
    c.iou[2] = 0.95f;
    c.iou[3] = 0.99f;
    QCOMPARE(sam::rank(c, 1024, 512), (std::vector<int>{2, 3}));  // 1 is 2's twin; 3 goes last
    // Big by area alone (not touching three sides), and an empty candidate.
    std::fill(c.logits.begin() + size_t(1) * kLow * kLow, c.logits.end(), -5.f);
    fill(1, QRect(5, 5, 200, 100));
    fill(2, QRect(60, 60, 10, 10));
    QCOMPARE(sam::rank(c, 1024, 512), (std::vector<int>{2, 1}));
    // The mask: cell (x, y) covers image px 4x..4x+3.
    const std::vector<uint8_t> m = sam::mask(c, 2, 1024, 512);
    QCOMPARE(m.size(), size_t(1024 * 512));
    QCOMPARE(int(m[size_t(260) * 1024 + 260]), 1);
    QCOMPARE(int(m[size_t(100) * 1024 + 100]), 0);
    size_t n = 0;
    for (uint8_t v : m) n += v;
    QVERIFY(qAbs(double(n) - 40 * 40) < 200);
    QVERIFY(sam::rank(sam::Candidates{}, 1024, 512).empty());
}

// Smart outline on a real slide (needs the models next to the test).
void TestAnnotations::samTool() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    if (!sam::available()) QSKIP("no MobileSAM models in build/models");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    tool.setMode(AnnotationTool::SmartOutline);
    // Clicked before the view settled: it's encoded first, then outlined.
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(400, 300));
    QTRY_COMPARE_WITH_TIMEOUT(m.featureCount(), size_t(1), 30000);
    const FeatureId id = m.layers()[0].features[0];
    const Feature* f = m.feature(id);
    QCOMPARE(f->name(), QString("Smart outline"));
    QVERIFY(f->id.startsWith("sam_"));
    QVERIFY(geom::isArea(*f));
    QVERIFY(geom::area(geom::fromFeature(*f)) > 0);
    const double first = geom::area(geom::fromFeature(*f));
    const int steps = m.undoStack()->count();
    // Again on the same spot: the next outline replaces it (when there is one).
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(400, 300));
    QTRY_VERIFY_WITH_TIMEOUT(m.featureCount() == 2 || geom::area(geom::fromFeature(*m.feature(m.layers()[0].features[0]))) != first, 10000);
    if (m.featureCount() == 1) QCOMPARE(m.undoStack()->count(), steps);
    while (m.undoStack()->canUndo()) m.undoStack()->undo();
    QCOMPARE(m.featureCount(), size_t(0));
    ToolOptions o = tool.options();
    o.samSizePx = 90;  // the nearest preset: 96
    tool.setOptions(o);
    QCOMPARE(tool.options().samSizePx, 96.0);
    // The circle: one outline for its seven points; Alt+wheel steps the size.
    o = tool.options();
    o.samPrompt = ToolOptions::SamPrompt::Circle;
    tool.setOptions(o);
    QWheelEvent wheel(QPointF(400, 300), view->mapToGlobal(QPointF(400, 300)), QPoint(), QPoint(0, 120), Qt::NoButton, Qt::AltModifier,
                      Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(view.get(), &wheel);
    QCOMPARE(tool.options().samSizePx, 128.0);
    m.setSelected(0);
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(400, 300));
    QTRY_COMPARE_WITH_TIMEOUT(m.featureCount(), size_t(1), 10000);
    QVERIFY(geom::area(geom::fromFeature(*m.feature(m.layers()[0].features[0]))) > 0);
    m.undoStack()->undo();
    // Closing the slide while a field is being read or encoded.
    view->setViewport({12000, 12000, 0.5});
    QTest::qWait(350);
    view->setSlide(nullptr);
}

// Shapes with many holes (the wand makes them): holes go to the right
// exterior, and it stays fast (Clipper's PolyTree took seconds here).
void TestAnnotations::manyHoles() {
    // A 50,000-vertex circle of radius 10,000 with 2,000 square holes.
    QPolygonF outer;
    constexpr int kN = 50000;
    for (int i = 0; i < kN; ++i) {
        const double t = 2 * 3.14159265358979 * i / kN;
        outer.append(QPointF(10000 * std::cos(t), 10000 * std::sin(t)));
    }
    outer.append(outer.first());
    geom::Polygon poly{outer};
    for (int i = 0; i < 2000; ++i) {
        const double x = -5000 + (i % 50) * 200, y = -5000 + (i / 50) * 200;
        poly.push_back(geom::rectRing(QRectF(x, y, 50, 50)));
    }
    QElapsedTimer t;
    t.start();
    const geom::MultiPolygon mp = geom::normalized({poly});
    QVERIFY2(t.elapsed() < 2000, qPrintable(QStringLiteral("%1 ms").arg(t.elapsed())));
    QCOMPARE(mp.size(), size_t(1));
    QCOMPARE(geom::holeCount(mp), 2000);
    QVERIFY(qAbs(geom::area(mp) - (3.14159265358979 * 1e8 - 2000 * 2500.0)) < 1e5);

    // An island in a hole of another shape, with a hole of its own.
    const geom::MultiPolygon nested = geom::normalized({{geom::rectRing(QRectF(0, 0, 100, 100)), geom::rectRing(QRectF(10, 10, 80, 80))},
                                                         {geom::rectRing(QRectF(30, 30, 40, 40)), geom::rectRing(QRectF(45, 45, 10, 10))}});
    QCOMPARE(nested.size(), size_t(2));
    QCOMPARE(geom::holeCount(nested), 2);
    for (const geom::Polygon& p : nested) {
        QCOMPARE(p.size(), size_t(2));  // each keeps its own hole
        QVERIFY(p[1].boundingRect().width() < p[0].boundingRect().width());
    }
    QCOMPARE(geom::area(nested), 100.0 * 100 - 80 * 80 + 40 * 40 - 10 * 10);
}

// Big areas are drawn from a simplified copy cut into blocks: the same
// picture as drawing them whole, much faster, and redrawn after an edit.
void TestAnnotations::displayCache() {
    // A 60,000-vertex circle of radius 20,000 with 1,600 square holes.
    QPolygonF outer;
    constexpr int kN = 60000;
    for (int i = 0; i < kN; ++i) {
        const double t = 2 * 3.14159265358979 * i / kN;
        outer.append(QPointF(30000 + 20000 * std::cos(t), 30000 + 20000 * std::sin(t)));
    }
    outer.append(outer.first());
    geom::Polygon poly{outer};
    for (int i = 0; i < 1600; ++i) poly.push_back(geom::rectRing(QRectF(15000 + (i % 40) * 750, 15000 + (i / 40) * 750, 300, 300)));
    AnnotationModel m;
    Feature f;
    QVERIFY(geom::setGeometry(f, {poly}));
    const FeatureId id = m.add(std::move(f), "big");
    QVERIFY(DisplayCache::wants(*m.feature(id)));

    auto render = [&](const QRectF& r, double scale) {
        QImage im(256, 256, QImage::Format_ARGB32_Premultiplied);
        im.fill(Qt::transparent);
        QPainter p(&im);
        paintAnnotations(p, m, r, scale);
        p.end();
        return im;
    };
    // Pixels that differ by more than a little, of 256 x 256.
    auto differing = [](const QImage& a, const QImage& b) {
        int n = 0;
        for (int y = 0; y < a.height(); ++y)
            for (int x = 0; x < a.width(); ++x) {
                const QRgb pa = a.pixel(x, y), pb = b.pixel(x, y);
                if (std::abs(qRed(pa) - qRed(pb)) > 40 || std::abs(qAlpha(pa) - qAlpha(pb)) > 40) ++n;
            }
        return n;
    };
    struct View {
        double scale;
        QPointF at;  // a tile's top-left, level-0 px
    };
    // Whole shape in view, the border, a hole grid, a block corner.
    const View views[] = {{0.004, {0, 0}}, {0.05, {48000, 29000}}, {0.3, {20000, 20000}}, {0.3, {30000 - 256 / 0.3 / 2, 15000}}, {1, {1024, 1024}}};
    for (const View& v : views) {
        const QRectF r(v.at, QSizeF(256 / v.scale, 256 / v.scale));
        DisplayCache::enabled = false;
        const QImage whole = render(r, v.scale);
        DisplayCache::enabled = true;
        const QImage cached = render(r, v.scale);
        const int diff = differing(whole, cached);
        QVERIFY2(diff < 256 * 256 / 100, qPrintable(QStringLiteral("scale %1: %2 px differ").arg(v.scale).arg(diff)));
    }

    // A screen of tiles at the whole-slide zoom: fast.
    QElapsedTimer t;
    t.start();
    for (int ty = 0; ty < 4; ++ty)
        for (int tx = 0; tx < 6; ++tx) render(QRectF(tx * 256 / 0.004, ty * 256 / 0.004, 256 / 0.004, 256 / 0.004), 0.004);
    QVERIFY2(t.elapsed() < 1500, qPrintable(QStringLiteral("%1 ms").arg(t.elapsed())));

    // An edit drops the copy: the moved shape is drawn where it now is.
    const QRectF r(48000, 29000, 256 / 0.05, 256 / 0.05);  // on the right-hand border
    const QImage before = render(r, 0.05);
    Feature moved = *m.feature(id);
    geom::transform(moved, QTransform::fromTranslate(-5000, 0));
    m.modify(id, std::move(moved), "move");
    DisplayCache::enabled = false;
    const QImage whole = render(r, 0.05);
    DisplayCache::enabled = true;
    const QImage after = render(r, 0.05);
    QVERIFY(differing(before, after) > 1000);
    QVERIFY(differing(whole, after) < 256 * 256 / 100);
}

void TestAnnotations::autosaveRoundTrip() {
    QStandardPaths::setTestModeEnabled(true);  // keep out of the real app data
    QTemporaryDir dir;
    // Any file will do as the "slide": the key is its content.
    const QString slide = dir.filePath("slide.svs");
    {
        QFile f(slide);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QByteArray data(3 << 20, '\0');
        for (int i = 0; i < data.size(); ++i) data[i] = char(i * 7);
        f.write(data);
    }
    const QString key = autosave::slideKey(slide);
    QCOMPARE(key.size(), 24);
    QVERIFY(autosave::slideKey(dir.filePath("missing.svs")).isEmpty());
    // Moved or renamed: same key.
    QVERIFY(QDir().mkpath(dir.filePath("moved")));
    QVERIFY(QFile::copy(slide, dir.filePath("moved/renamed.svs")));
    QCOMPARE(autosave::slideKey(dir.filePath("moved/renamed.svs")), key);

    AnnotationModel m;
    Layer l;
    l.name = "Tumor";
    l.color = QColor(0, 0x80, 0);
    l.locked = true;
    const LayerId uid = m.addLayer(l);
    Feature f = makeSquare(0, 0, 100);
    f.layer = uid;
    f.parts = geom::subtract(squareMp(0, 0, 100), squareMp(40, 40, 20));  // with a hole
    m.add(f, "a");
    m.add(makeSquare(500, 500, 10), "b");
    QString err;
    QVERIFY2(autosave::save(m, key, slide, &err), qPrintable(err));
    QVERIFY(QFileInfo::exists(autosave::fileFor(key)));

    AnnotationModel r;
    QVERIFY2(autosave::restore(r, key, &err), qPrintable(err));
    QCOMPARE(r.featureCount(), size_t(2));
    QCOMPARE(r.layers()[0].name, QString("Tumor"));
    QCOMPARE(r.layers()[0].color, QColor(0, 0x80, 0));
    QVERIFY(r.layers()[0].locked);
    QCOMPARE(geom::holeCount(geom::fromFeature(*r.feature(r.layers()[0].features[0]))), 1);
    QVERIFY(r.undoStack()->count() == 0);

    // Nothing left: the file goes.
    AnnotationModel empty;
    QVERIFY(autosave::save(empty, key, slide, &err));
    QVERIFY(!QFileInfo::exists(autosave::fileFor(key)));
    AnnotationModel none;
    QVERIFY(!autosave::restore(none, key, &err));
}

void TestAnnotations::portableMode() {
    QStandardPaths::setTestModeEnabled(true);  // keep out of the real app data
    const QString org = QCoreApplication::organizationName();
    QCoreApplication::setOrganizationName("WSILabsPortableTest");
    QSettings(QSettings::NativeFormat, QSettings::UserScope, "WSILabsPortableTest", QCoreApplication::applicationName()).clear();
    QTemporaryDir app;
    const auto done = qScopeGuard([&] {
        QSettings::setDefaultFormat(QSettings::NativeFormat);
        apppaths::init(app.filePath("nowhere"));
#ifdef Q_OS_WIN
        QSettings("HKEY_CURRENT_USER\\Software", QSettings::NativeFormat).remove("WSILabsPortableTest");
#else
        QSettings(QSettings::NativeFormat, QSettings::UserScope, "WSILabsPortableTest", QCoreApplication::applicationName()).clear();
#endif
        QCoreApplication::setOrganizationName(org);
    });

    // Before: no data folder, so the usual places. A setting and an autosave
    // there, to be found after.
    apppaths::init(app.path());
    QVERIFY(!apppaths::portable());
    QSettings(QSettings::NativeFormat, QSettings::UserScope, "WSILabsPortableTest", QCoreApplication::applicationName())
        .setValue("view/gpuCacheMB", 768);
    AnnotationModel m;
    m.add(makeSquare(0, 0, 10), "a");
    const QString key = QStringLiteral("0123456789abcdef01234567");
    QString err;
    QVERIFY2(autosave::save(m, key, app.filePath("slide.svs"), &err), qPrintable(err));
    const QString userFile = autosave::fileFor(key);
    const auto removeUserFile = qScopeGuard([&] { QFile::remove(userFile); });

    QVERIFY(QDir(app.path()).mkdir("data"));
    apppaths::init(app.path());
    QVERIFY(apppaths::portable());
    const QString data = QDir::cleanPath(app.filePath("data"));
    QCOMPARE(apppaths::dataDir(), data);
    // Settings: an ini file in data, with the registry's settings copied in.
    QSettings st;
    QVERIFY2(st.fileName().startsWith(data + "/"), qPrintable(st.fileName()));
    QCOMPARE(st.value("view/gpuCacheMB").toInt(), 768);
    // Autosaves: written to data\annotations, and found in the user folder
    // until then.
    QCOMPARE(autosave::folder(), data + "/annotations");
    QCOMPARE(autosave::savedFile(key), userFile);
    AnnotationModel r;
    QVERIFY2(autosave::restore(r, key, &err), qPrintable(err));
    QCOMPARE(r.featureCount(), size_t(1));
    QVERIFY2(autosave::save(r, key, app.filePath("slide.svs"), &err), qPrintable(err));
    QCOMPARE(autosave::savedFile(key), data + "/annotations/" + key + ".json");
    QVERIFY(QFileInfo::exists(userFile));  // left as it was
}

void TestAnnotations::vertexEdits() {
    using geom::VertexRef;
    Feature f;
    f.geomType = "Polygon";
    f.parts = {{QPolygonF{{0, 0}, {10, 0}, {10, 10}, {0, 10}, {0, 0}}, QPolygonF{{2, 2}, {4, 2}, {4, 4}, {2, 2}}}};
    geom::moveVertex(f, {0, 0, 0}, {-1, -1});
    QCOMPARE(f.parts[0][0].first(), QPointF(-1, -1));
    QCOMPARE(f.parts[0][0].last(), QPointF(-1, -1));  // closing point follows
    const VertexRef v = geom::insertVertex(f, {0, 0, 1}, {12, 5});
    QCOMPARE(v.index, 2);
    QCOMPARE(f.parts[0][0][2], QPointF(12, 5));
    QCOMPARE(geom::distinctCount(f.parts[0][0]), 5);
    QVERIFY(geom::deleteVertex(f, {0, 0, 0}));
    QCOMPARE(f.parts[0][0].first(), f.parts[0][0].last());
    QCOMPARE(geom::distinctCount(f.parts[0][0]), 4);
    QVERIFY(geom::deleteVertex(f, {0, 0, 0}));
    QVERIFY(!geom::deleteVertex(f, {0, 0, 0}));  // an exterior keeps 3
    // A triangular hole goes entirely.
    QVERIFY(geom::deleteVertex(f, {0, 1, 1}));
    QCOMPARE(f.parts[0].size(), size_t(1));
    QVERIFY(!geom::deleteVertex(f, {0, 5, 0}));  // no such ring
    Feature line;
    line.geomType = "LineString";
    line.parts = {{QPolygonF{{0, 0}, {5, 5}, {10, 0}}}};
    QVERIFY(geom::deleteVertex(line, {0, 0, 1}));
    QVERIFY(!geom::deleteVertex(line, {0, 0, 0}));  // a line keeps 2
    geom::transform(line, QTransform::fromTranslate(1, 2));
    QCOMPARE(line.parts[0][0][1], QPointF(11, 2));
}

void TestAnnotations::canceledEditLeavesNoUndo() {
    AnnotationModel m;
    const FeatureId id = m.add(makeSquare(0, 0, 10), "a");
    const Feature orig = *m.feature(id);
    const int n = m.undoStack()->count();
    Feature g = orig;
    g.parts = squareMp(5, 5, 10);
    m.modify(id, g, "drag", 99);
    QCOMPARE(m.undoStack()->count(), n + 1);
    m.modify(id, orig, "drag", 99);  // back where it started
    QCOMPARE(m.undoStack()->count(), n);
    QCOMPARE(m.feature(id)->bounds, QRectF(0, 0, 10, 10));
    // addMany: one step.
    const std::vector<FeatureId> ids = m.addMany({makeSquare(20, 0, 5), makeSquare(30, 0, 5)}, "two");
    QCOMPARE(ids.size(), size_t(2));
    QCOMPARE(m.undoStack()->count(), n + 1);
    m.undoStack()->undo();
    QCOMPARE(m.featureCount(), size_t(1));
}

// ---- tools ----------------------------------------------------------------

std::unique_ptr<SlideView> TestAnnotations::makeView() {
    const QString path = qEnvironmentVariable("OPENSCOPE_TEST_SLIDE");
    if (path.isEmpty()) return nullptr;
    QString err;
    auto slide = Slide::open(path, &err);
    if (!slide) return nullptr;
    auto v = std::make_unique<SlideView>();
    v->resize(800, 600);
    v->setSlide(std::move(slide));
    // 1 logical px = 2 level-0 px, window center at (10000, 10000).
    v->setViewport({10000, 10000, 0.5});
    return v;
}

void TestAnnotations::tools_data() {
    QTest::addColumn<int>("mode");
    QTest::addColumn<QString>("geomType");
    QTest::addColumn<QString>("name");
    QTest::addColumn<QRectF>("bounds");
    // Drag from window (400,300) to (500,350): level-0 (10000,10000) -> (10200,10100).
    QTest::newRow("line") << int(AnnotationTool::Line) << "LineString" << "Line" << QRectF(10000, 10000, 200, 100);
    QTest::newRow("arrow") << int(AnnotationTool::Arrow) << "LineString" << "Arrow" << QRectF(10000, 10000, 200, 100);
    QTest::newRow("measure") << int(AnnotationTool::Measure) << "LineString" << "Measurement" << QRectF(10000, 10000, 200, 100);
    QTest::newRow("rectangle") << int(AnnotationTool::Rectangle) << "Polygon" << "Rectangle" << QRectF(10000, 10000, 200, 100);
    // The longer side, toward the cursor.
    QTest::newRow("square") << int(AnnotationTool::Square) << "Polygon" << "Square" << QRectF(10000, 10000, 200, 200);
    QTest::newRow("ellipse") << int(AnnotationTool::Ellipse) << "Polygon" << "Ellipse" << QRectF(10000, 10000, 200, 100);
    const double r = std::hypot(200.0, 100.0);
    QTest::newRow("circle") << int(AnnotationTool::Circle) << "Polygon" << "Circle" << QRectF(10000 - r, 10000 - r, 2 * r, 2 * r);
    QTest::newRow("freehand") << int(AnnotationTool::Freehand) << "LineString" << "Freehand Line" << QRectF(10000, 10000, 200, 100);
    QTest::newRow("point") << int(AnnotationTool::Point) << "Point" << "Point" << QRectF(10000, 10000, 0, 0);
}

void TestAnnotations::tools() {
    QFETCH(int, mode);
    QFETCH(QString, geomType);
    QFETCH(QString, name);
    QFETCH(QRectF, bounds);
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    tool.setMode(AnnotationTool::Mode(mode));
    QTest::mousePress(view.get(), Qt::LeftButton, {}, QPoint(400, 300));
    for (int i = 1; i <= 10; ++i) QTest::mouseMove(view.get(), QPoint(400 + 10 * i, 300 + 5 * i));
    QTest::mouseRelease(view.get(), Qt::LeftButton, {}, QPoint(500, 350));
    QCOMPARE(m.featureCount(), size_t(1));
    const Feature* f = m.feature(m.layers()[0].features[0]);
    QCOMPARE(f->geomType, geomType);
    QCOMPARE(f->name(), name);
    QVERIFY(qAbs(f->bounds.left() - bounds.left()) < 0.5 && qAbs(f->bounds.top() - bounds.top()) < 0.5);
    QVERIFY(qAbs(f->bounds.width() - bounds.width()) < 0.5 && qAbs(f->bounds.height() - bounds.height()) < 0.5);
    QVERIFY(f->id.startsWith(name.section(' ', 0, 0).toLower() + "_"));
    if (mode == AnnotationTool::Arrow) QVERIFY(f->isArrow());
    if (mode == AnnotationTool::Measure) QVERIFY(f->isMeasure() && !f->isArrow());
    if (mode == AnnotationTool::Circle || mode == AnnotationTool::Ellipse) {
        QCOMPARE(f->parts[0][0].size(), geom::kEllipseSegments + 1);  // closed
        // Exactly the area of the true circle or ellipse.
        const QRectF box = geom::ellipseBox(f->parts[0][0]);
        const double want = 3.14159265358979 * box.width() * box.height() / 4;
        QVERIFY2(qAbs(std::abs(geom::ringArea(f->parts[0][0])) / want - 1) < 1e-9, qPrintable(QString::number(geom::ringArea(f->parts[0][0]))));
    }
    if (mode == AnnotationTool::Circle) {
        QVERIFY(qAbs(f->properties["radius"].toDouble() - std::hypot(200.0, 100.0)) < 1e-6);
        QVERIFY(qAbs(geom::ellipseBox(f->parts[0][0]).width() - 2 * std::hypot(200.0, 100.0)) < 1e-6);
    }
    if (mode == AnnotationTool::Square) QCOMPARE(f->properties["shape"].toString(), QString("square"));
    if (mode == AnnotationTool::Ellipse) {
        QCOMPARE(f->properties["shape"].toString(), QString("ellipse"));
        QVERIFY(qAbs(geom::ellipseBox(f->parts[0][0]).width() - 200) < 1e-6);
    }
    if (mode == AnnotationTool::Freehand) QCOMPARE(f->parts[0][0].size(), 2);  // a straight drag simplifies to 2 points
    m.undoStack()->undo();
    QCOMPARE(m.featureCount(), size_t(0));
}

void TestAnnotations::polygonTool() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    tool.setMode(AnnotationTool::Polygon);
    // Closing by clicking the first vertex.
    for (QPoint p : {QPoint(400, 300), QPoint(500, 300), QPoint(500, 400), QPoint(403, 302)}) QTest::mouseClick(view.get(), Qt::LeftButton, {}, p);
    QCOMPARE(m.featureCount(), size_t(1));
    const Feature* f = m.feature(m.layers()[0].features[0]);
    QCOMPARE(f->geomType, QString("Polygon"));
    QCOMPARE(f->parts[0][0].size(), 4);  // 3 vertices + closing point
    QCOMPARE(f->parts[0][0].first(), f->parts[0][0].last());
    // Finishing with Enter; Backspace removes a vertex; Esc cancels.
    for (QPoint p : {QPoint(100, 100), QPoint(200, 100), QPoint(200, 200), QPoint(150, 250)}) QTest::mouseClick(view.get(), Qt::LeftButton, {}, p);
    QTest::keyClick(view.get(), Qt::Key_Backspace);
    QTest::keyClick(view.get(), Qt::Key_Return);
    QCOMPARE(m.featureCount(), size_t(2));
    QCOMPARE(m.feature(m.layers()[0].features[1])->parts[0][0].size(), 4);
    for (QPoint p : {QPoint(100, 100), QPoint(200, 100)}) QTest::mouseClick(view.get(), Qt::LeftButton, {}, p);
    QTest::keyClick(view.get(), Qt::Key_Escape);
    QTest::keyClick(view.get(), Qt::Key_Return);
    QCOMPARE(m.featureCount(), size_t(2));
}

void TestAnnotations::selectAndDelete() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    m.add(makeSquare(10000, 10000, 200), "sq");  // window (400,300)-(500,400)
    tool.setMode(AnnotationTool::Select);
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(450, 350));
    QVERIFY(m.selected() != 0);
    // A drag pans instead of selecting.
    const Viewport before = view->viewport();
    QTest::mousePress(view.get(), Qt::LeftButton, {}, QPoint(100, 100));
    QTest::mouseMove(view.get(), QPoint(150, 120));
    QTest::mouseRelease(view.get(), Qt::LeftButton, {}, QPoint(150, 120));
    QVERIFY(view->viewport().cx < before.cx);
    QVERIFY(m.selected() != 0);
    QTest::keyClick(view.get(), Qt::Key_Delete);
    QCOMPARE(m.featureCount(), size_t(0));
    m.undoStack()->undo();
    QCOMPARE(m.featureCount(), size_t(1));
}

void TestAnnotations::multiSelectTool() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    // Window px = (level-0 - 10000) / 2 + (400, 300).
    const FeatureId a = m.add(makeSquare(10000, 10000, 100), "a");  // window (400,300)-(450,350)
    const FeatureId b = m.add(makeSquare(10200, 10000, 100), "b");  // (500,300)-(550,350)
    Feature lockedSq = makeSquare(10400, 10000, 100);                 // (600,300)-(650,350)
    lockedSq.properties["isLocked"] = true;
    const FeatureId c = m.add(lockedSq, "c");
    tool.setMode(AnnotationTool::Select);
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(425, 325));
    QCOMPARE(m.selection(), std::vector<FeatureId>{a});
    QTest::mouseClick(view.get(), Qt::LeftButton, Qt::ControlModifier, QPoint(525, 325));
    QCOMPARE(m.selection(), (std::vector<FeatureId>{a, b}));
    QTest::mouseClick(view.get(), Qt::LeftButton, Qt::ControlModifier, QPoint(425, 325));
    QCOMPARE(m.selection(), std::vector<FeatureId>{b});
    // Shift+drag: features entirely inside the box; the view doesn't pan.
    const Viewport before = view->viewport();
    QTest::mousePress(view.get(), Qt::LeftButton, Qt::ShiftModifier, QPoint(390, 290));
    QTest::mouseMove(view.get(), QPoint(500, 340));
    QTest::mouseMove(view.get(), QPoint(660, 360));
    QTest::mouseRelease(view.get(), Qt::LeftButton, Qt::ShiftModifier, QPoint(660, 360));
    QCOMPARE(view->viewport().cx, before.cx);
    QCOMPARE(m.selection(), (std::vector<FeatureId>{a, b, c}));
    // Delete leaves the locked one, still selected.
    QTest::keyClick(view.get(), Qt::Key_Delete);
    QCOMPARE(m.featureCount(), size_t(1));
    QCOMPARE(m.selection(), std::vector<FeatureId>{c});
    m.undoStack()->undo();
    QCOMPARE(m.featureCount(), size_t(3));
    // A new shape becomes the selection.
    tool.setMode(AnnotationTool::Rectangle);
    QTest::mousePress(view.get(), Qt::LeftButton, {}, QPoint(100, 100));
    QTest::mouseMove(view.get(), QPoint(150, 150));
    QTest::mouseRelease(view.get(), Qt::LeftButton, {}, QPoint(150, 150));
    QCOMPARE(m.selection().size(), size_t(1));
    QCOMPARE(m.feature(m.selected())->name(), QString("Rectangle"));
}

// Window px = (level-0 - 10000) / 2 + (400, 300) in makeView().
static QPointF lv(QPointF win) { return (win - QPointF(400, 300)) * 2 + QPointF(10000, 10000); }

static Feature triangle() {  // window (400,300) (500,300) (450,380)
    Feature f;
    f.geomType = "Polygon";
    f.parts = {{QPolygonF{lv({400, 300}), lv({500, 300}), lv({450, 380}), lv({400, 300})}}};
    return f;
}

static void drag(SlideView* v, QPoint from, QPoint to, Qt::KeyboardModifiers mods = {}) {
    QTest::mousePress(v, Qt::LeftButton, mods, from);
    for (int i = 1; i <= 4; ++i) QTest::mouseMove(v, from + (to - from) * i / 4);
    QTest::mouseRelease(v, Qt::LeftButton, mods, to);
}

void TestAnnotations::vertexHandles() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    SelectEditor* ed = tool.editor();
    const FeatureId id = m.add(triangle(), "tri");
    m.setSelected(id);
    QVERIFY(ed->handlesShown());
    QCOMPARE(ed->hitAt({500, 300}), SelectEditor::Hit::Vertex);
    QCOMPARE(ed->hitAt({450, 300}), SelectEditor::Hit::Edge);
    QCOMPARE(ed->hitAt({450, 330}), SelectEditor::Hit::Inside);
    QCOMPARE(ed->hitAt({100, 100}), SelectEditor::Hit::None);

    // Drag a vertex: one undo step, and the view doesn't pan.
    const Viewport before = view->viewport();
    const int n0 = m.undoStack()->count();
    drag(view.get(), {500, 300}, {520, 310});
    QCOMPARE(view->viewport().cx, before.cx);
    QCOMPARE(m.feature(id)->parts[0][0][1], lv({520, 310}));
    QCOMPARE(m.undoStack()->count(), n0 + 1);
    m.undoStack()->undo();
    QCOMPARE(m.feature(id)->parts[0][0][1], lv({500, 300}));

    // Shift+drag from an edge inserts a vertex there and drags it.
    drag(view.get(), {450, 300}, {450, 280}, Qt::ShiftModifier);
    QCOMPARE(geom::distinctCount(m.feature(id)->parts[0][0]), 4);
    QCOMPARE(m.feature(id)->parts[0][0][1], lv({450, 280}));
    QCOMPARE(m.undoStack()->count(), n0 + 1);
    // Alt+click removes it again.
    QTest::mouseClick(view.get(), Qt::LeftButton, Qt::AltModifier, QPoint(450, 280));
    QCOMPARE(geom::distinctCount(m.feature(id)->parts[0][0]), 3);
    // Double-click an edge inserts one; hover + Delete removes it.
    QTest::mouseDClick(view.get(), Qt::LeftButton, {}, QPoint(425, 340));
    QCOMPARE(geom::distinctCount(m.feature(id)->parts[0][0]), 4);
    QCOMPARE(m.featureCount(), size_t(1));
    QTest::mouseMove(view.get(), QPoint(425, 340));
    QCOMPARE(ed->hitAt({425, 340}), SelectEditor::Hit::Vertex);
    QTest::keyClick(view.get(), Qt::Key_Delete);
    QVERIFY(m.feature(id));
    QCOMPARE(geom::distinctCount(m.feature(id)->parts[0][0]), 3);


    QCOMPARE(m.featureCount(), size_t(1));  // the shape stays

    // Esc mid-drag puts the vertex back and leaves no undo step.
    const int n1 = m.undoStack()->count();
    QTest::mousePress(view.get(), Qt::LeftButton, {}, QPoint(500, 300));
    QTest::mouseMove(view.get(), QPoint(540, 330));
    QTest::keyClick(view.get(), Qt::Key_Escape);
    QTest::mouseRelease(view.get(), Qt::LeftButton, {}, QPoint(540, 330));
    QCOMPARE(m.feature(id)->parts[0][0][1], lv({500, 300}));
    QCOMPARE(m.undoStack()->count(), n1);

    // Zoomed far out the handles hide; locked shapes have none.
    view->setViewport({10000, 10000, 0.02});
    QVERIFY(!ed->handlesShown());
    view->setViewport({10000, 10000, 0.5});
    Feature locked = *m.feature(id);
    locked.properties["isLocked"] = true;
    m.modify(id, locked, "lock");
    QVERIFY(!ed->handlesShown());
    QCOMPARE(ed->hitAt({450, 330}), SelectEditor::Hit::None);
}

static void lasso(SlideView* v, const std::vector<QPoint>& pts, Qt::KeyboardModifiers mods = {}) {
    QTest::mousePress(v, Qt::LeftButton, mods, pts[0]);
    for (size_t i = 1; i < pts.size(); ++i) {
        const QPoint a = pts[i - 1], b = pts[i];
        for (int k = 1; k <= 4; ++k) QTest::mouseMove(v, a + (b - a) * k / 4);
    }
    QTest::mouseRelease(v, Qt::LeftButton, mods, pts.back());
}

void TestAnnotations::boxAndLassoSelect() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    const FeatureId a = m.add(triangle(), "a");
    Feature bf = triangle();
    geom::transform(bf, QTransform::fromTranslate(400, 0));  // window x 600-700
    const FeatureId b = m.add(bf, "b");
    const Viewport before = view->viewport();

    tool.setMode(AnnotationTool::BoxSelect);
    drag(view.get(), {390, 290}, {510, 390});
    QCOMPARE(m.selection(), std::vector<FeatureId>{a});
    QCOMPARE(view->viewport().cx, before.cx);  // no pan
    drag(view.get(), {590, 290}, {650, 390});  // only part of b
    QVERIFY(m.selection().empty());
    drag(view.get(), {390, 290}, {510, 390});
    drag(view.get(), {590, 290}, {710, 390}, Qt::ShiftModifier);  // Shift adds
    QCOMPARE(m.selection(), (std::vector<FeatureId>{a, b}));
    drag(view.get(), {390, 290}, {510, 390}, Qt::AltModifier);  // Alt takes away
    QCOMPARE(m.selection(), std::vector<FeatureId>{b});
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(450, 330));  // a click selects
    QCOMPARE(m.selection(), std::vector<FeatureId>{a});

    tool.setMode(AnnotationTool::LassoSelect);
    lasso(view.get(), {{380, 290}, {520, 290}, {520, 400}, {380, 400}, {380, 300}});
    QCOMPARE(m.selection(), std::vector<FeatureId>{a});
    // A lasso round b's top edge only misses it.
    lasso(view.get(), {{590, 290}, {710, 290}, {710, 320}, {590, 320}, {590, 295}});
    QVERIFY(m.selection().empty());
    // Esc drops a lasso in progress.
    QTest::mousePress(view.get(), Qt::LeftButton, {}, QPoint(380, 290));
    QTest::mouseMove(view.get(), QPoint(520, 290));
    QTest::mouseMove(view.get(), QPoint(520, 400));
    QTest::keyClick(view.get(), Qt::Key_Escape);
    QTest::mouseRelease(view.get(), Qt::LeftButton, {}, QPoint(380, 400));
    QVERIFY(m.selection().empty());
}

void TestAnnotations::vertexSelection() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    SelectEditor* ed = tool.editor();
    const FeatureId a = m.add(triangle(), "a");
    Feature bf = triangle();
    geom::transform(bf, QTransform::fromTranslate(400, 0));  // window (600,300) (700,300) (650,380)
    const FeatureId b = m.add(bf, "b");

    tool.setMode(AnnotationTool::BoxSelect);
    tool.setVertexMode(true);
    drag(view.get(), {480, 290}, {620, 310});  // a's (500,300) and b's (600,300)
    QCOMPARE(ed->selectedVertexCount(), 2);
    QCOMPARE(m.selection(), (std::vector<FeatureId>{a, b}));
    QCOMPARE(ed->hitAt({500, 300}), SelectEditor::Hit::SelectedVertex);

    // Dragging one moves them all, in one undo step; they stay selected.
    const int n0 = m.undoStack()->index();
    drag(view.get(), {500, 300}, {510, 320});
    QCOMPARE(m.feature(a)->parts[0][0][1], lv({510, 320}));
    QCOMPARE(m.feature(b)->parts[0][0][0], lv({610, 320}));
    QCOMPARE(m.feature(b)->parts[0][0].last(), lv({610, 320}));  // the closing point follows
    QCOMPARE(m.undoStack()->index(), n0 + 1);
    QCOMPARE(ed->selectedVertexCount(), 2);
    // Arrow keys nudge them.
    QTest::keyClick(view.get(), Qt::Key_Right);
    QCOMPARE(m.feature(a)->parts[0][0][1], lv({511, 320}));
    QCOMPARE(m.feature(b)->parts[0][0][0], lv({611, 320}));
    QCOMPARE(m.feature(a)->parts[0][0][0], lv({400, 300}));  // the rest stay
    // Shift adds, Alt takes away.
    drag(view.get(), {440, 370}, {460, 390}, Qt::ShiftModifier);
    QCOMPARE(ed->selectedVertexCount(), 3);
    drag(view.get(), {440, 370}, {460, 390}, Qt::AltModifier);
    QCOMPARE(ed->selectedVertexCount(), 2);
    // Esc clears them; so does an undo.
    QTest::keyClick(view.get(), Qt::Key_Escape);
    QCOMPARE(ed->selectedVertexCount(), 0);
    drag(view.get(), {480, 290}, {520, 330});
    QCOMPARE(ed->selectedVertexCount(), 1);
    m.undoStack()->undo();
    QCOMPARE(ed->selectedVertexCount(), 0);

    // Delete removes them in one step; a lasso round a whole shape deletes it.
    Feature cf;
    cf.geomType = "Polygon";
    cf.parts = {{QPolygonF{lv({400, 500}), lv({450, 480}), lv({500, 500}), lv({500, 560}), lv({400, 560}), lv({400, 500})}}};
    const FeatureId c = m.add(cf, "c");
    drag(view.get(), {440, 470}, {510, 510});
    QCOMPARE(ed->selectedVertexCount(), 2);
    QCOMPARE(m.selection(), std::vector<FeatureId>{c});
    const int n1 = m.undoStack()->index();
    QTest::keyClick(view.get(), Qt::Key_Delete);
    QCOMPARE(geom::distinctCount(m.feature(c)->parts[0][0]), 3);
    QCOMPARE(m.undoStack()->index(), n1 + 1);
    m.undoStack()->undo();
    QCOMPARE(geom::distinctCount(m.feature(c)->parts[0][0]), 5);
    tool.setMode(AnnotationTool::LassoSelect);
    lasso(view.get(), {{390, 470}, {510, 470}, {510, 570}, {390, 570}, {390, 480}});
    QCOMPARE(ed->selectedVertexCount(), 5);
    const size_t count = m.featureCount();
    QTest::keyClick(view.get(), Qt::Key_Delete);
    QCOMPARE(m.featureCount(), count - 1);
    QCOMPARE(m.undoStack()->index(), n1 + 1);
    m.undoStack()->undo();
    QCOMPARE(m.featureCount(), count);

    // In the Select tool, Shift+click a handle adds that vertex.
    tool.setMode(AnnotationTool::Select);
    m.setSelected(a);
    QTest::mouseClick(view.get(), Qt::LeftButton, Qt::ShiftModifier, QPoint(400, 300));
    QCOMPARE(ed->selectedVertexCount(), 1);
    QCOMPARE(ed->hitAt({400, 300}), SelectEditor::Hit::SelectedVertex);
}

static Feature winSquare(QPointF tl, double side) {
    Feature f;
    f.geomType = "Polygon";
    f.parts = {{QPolygonF{lv(tl), lv(tl + QPointF(side, 0)), lv(tl + QPointF(side, side)), lv(tl + QPointF(0, side)), lv(tl)}}};
    return f;
}

static double areaOf(const AnnotationModel& m, FeatureId id) { return geom::area(geom::fromFeature(*m.feature(id))); }

void TestAnnotations::addSubtractClip() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    tool.setMode(AnnotationTool::Rectangle);
    // Window px are 2 level-0 px: a 100 px square is 200 x 200.
    drag(view.get(), {400, 300}, {500, 400});
    QCOMPARE(m.featureCount(), size_t(1));
    const FeatureId a = m.selected();
    QCOMPARE(areaOf(m, a), 40000.0);

    // Alt: a hole in the selected shape, one undo step.
    const int n0 = m.undoStack()->index();
    drag(view.get(), {430, 330}, {470, 370}, Qt::AltModifier);
    QCOMPARE(m.featureCount(), size_t(1));
    QCOMPARE(geom::holeCount(geom::fromFeature(*m.feature(a))), 1);
    QCOMPARE(areaOf(m, a), 40000.0 - 6400.0);
    QCOMPARE(m.undoStack()->index(), n0 + 1);
    QCOMPARE(m.selection(), std::vector<FeatureId>{a});
    // Shift: added to it.
    drag(view.get(), {480, 320}, {560, 380}, Qt::ShiftModifier);
    QCOMPARE(m.featureCount(), size_t(1));
    QCOMPARE(areaOf(m, a), 40000.0 - 6400.0 + 120.0 * 120.0);
    QVERIFY(!m.feature(a)->properties.contains("radius"));

    // The subtract version, nothing selected: cuts what's under it.
    tool.setSubtract(true);
    m.setSelected(0);
    const double before = areaOf(m, a);
    drag(view.get(), {380, 280}, {420, 420});
    QCOMPARE(m.featureCount(), size_t(1));
    QCOMPARE(areaOf(m, a), before - 40.0 * 200.0);
    // ...and Alt there makes a new shape; a cut that empties a shape removes it.
    drag(view.get(), {600, 300}, {620, 320}, Qt::AltModifier);
    QCOMPARE(m.featureCount(), size_t(2));
    const FeatureId small = m.selected();
    m.setSelected(0);
    drag(view.get(), {590, 290}, {630, 330});
    QCOMPARE(m.featureCount(), size_t(1));
    QVERIFY(!m.feature(small));
    m.undoStack()->undo();
    QCOMPARE(m.featureCount(), size_t(2));

    // Ctrl+Shift clips the new shape to the selection.
    tool.setSubtract(false);
    m.setSelected(small);  // window (600,300)-(620,320)
    drag(view.get(), {610, 310}, {640, 340}, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(m.featureCount(), size_t(3));
    QCOMPARE(areaOf(m, m.selected()), 20.0 * 20.0);
}

void TestAnnotations::brushAndEraser() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    tool.setMode(AnnotationTool::Brush);
    setBrush(tool, 20);  // screen px: radius 20 level-0 px at this zoom

    // A stroke with nothing selected starts a shape: one undo step.
    const int n0 = m.undoStack()->index();
    drag(view.get(), {300, 500}, {360, 500});
    QCOMPARE(m.featureCount(), size_t(1));
    const FeatureId id = m.selected();
    QVERIFY(id);
    QCOMPARE(m.undoStack()->index(), n0 + 1);
    const double capsule = 120.0 * 40.0 + 3.14159265 * 20.0 * 20.0;
    QVERIFY(std::abs(areaOf(m, id) - capsule) < capsule * 0.03);
    // Another stroke adds to the selected shape.
    drag(view.get(), {360, 500}, {360, 540});
    QCOMPARE(m.featureCount(), size_t(1));
    QVERIFY(areaOf(m, id) > capsule * 1.4);
    QCOMPARE(m.undoStack()->index(), n0 + 2);

    // The eraser across the band cuts it in two.
    tool.setMode(AnnotationTool::Eraser);
    drag(view.get(), {330, 470}, {330, 530});
    QCOMPARE(m.featureCount(), size_t(1));
    QCOMPARE(m.feature(id)->parts.size(), size_t(2));
    m.undoStack()->undo();
    QCOMPARE(m.feature(id)->parts.size(), size_t(1));
    // Alt swaps brush and eraser.
    tool.setMode(AnnotationTool::Brush);
    drag(view.get(), {330, 470}, {330, 530}, Qt::AltModifier);
    QCOMPARE(m.feature(id)->parts.size(), size_t(2));

    // The size is in screen px: at twice the zoom, a dab covers a quarter
    // of the level-0 area.
    m.setSelected(0);
    view->setViewport({10000, 10000, 1.0});
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(100, 100));
    const double dab = 3.14159265 * 10.0 * 10.0;
    QVERIFY2(std::abs(areaOf(m, m.selected()) - dab) < dab * 0.05, qPrintable(QString::number(areaOf(m, m.selected()))));  // simplified by 0.5 px
    view->setViewport({10000, 10000, 0.5});

    // Alt+wheel sizes it (and doesn't zoom).
    const double z = view->viewport().scale;
    QWheelEvent wheel(QPointF(400, 300), view->mapToGlobal(QPointF(400, 300)), QPoint(), QPoint(0, 120), Qt::NoButton, Qt::AltModifier,
                      Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(view.get(), &wheel);
    QCOMPARE(view->viewport().scale, z);
    QVERIFY(tool.brushPx() > 22 && tool.brushPx() < 24);

    // Esc mid-stroke puts things back.
    const size_t count = m.featureCount();
    QTest::mousePress(view.get(), Qt::LeftButton, {}, QPoint(600, 200));
    QTest::mouseMove(view.get(), QPoint(650, 200));
    QTest::keyClick(view.get(), Qt::Key_Escape);
    QTest::mouseRelease(view.get(), Qt::LeftButton, {}, QPoint(650, 200));
    QCOMPARE(m.featureCount(), count);
}

void TestAnnotations::nudgeBorder() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    tool.setMode(AnnotationTool::Nudge);
    setBrush(tool, 20);
    const FeatureId a = m.add(winSquare({400, 300}, 100), "square");

    // Nothing selected: nothing happens.
    const int n0 = m.undoStack()->index();
    drag(view.get(), {450, 350}, {520, 350});
    QCOMPARE(m.undoStack()->index(), n0);
    QCOMPARE(m.featureCount(), size_t(1));

    m.setSelected(a);
    // From inside: the border moves out with the circle.
    drag(view.get(), {450, 350}, {520, 350});
    QVERIFY(areaOf(m, a) > 40000 + 1500);
    QVERIFY(m.feature(a)->bounds.right() >= lv({528, 0}).x());
    QCOMPARE(m.undoStack()->index(), n0 + 1);
    QCOMPARE(m.feature(a)->parts.size(), size_t(1));
    m.undoStack()->undo();
    // From outside: it moves in.
    drag(view.get(), {550, 350}, {470, 350});
    QVERIFY(areaOf(m, a) < 40000 - 1500);
    QCOMPARE(m.featureCount(), size_t(1));
    m.undoStack()->undo();
    QCOMPARE(areaOf(m, a), 40000.0);
    // Not reaching the border: left alone, no undo step.
    const int n1 = m.undoStack()->index();
    drag(view.get(), {440, 350}, {460, 350});
    QCOMPARE(m.undoStack()->index(), n1);
    QCOMPARE(m.feature(a)->parts[0][0].size(), qsizetype(5));
}

void TestAnnotations::penRedraw() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    const FeatureId a = m.add(winSquare({400, 300}, 100), "square");
    m.setSelected(a);
    tool.setMode(AnnotationTool::Freehand);
    // From the top edge, up and over, back to it: a bump.
    const std::vector<QPoint> pts{{420, 300}, {425, 280}, {440, 265}, {460, 262}, {475, 280}, {480, 300}};
    QTest::mousePress(view.get(), Qt::LeftButton, {}, pts[0]);
    for (size_t i = 1; i < pts.size(); ++i) QTest::mouseMove(view.get(), pts[i]);
    QTest::mouseRelease(view.get(), Qt::LeftButton, {}, pts.back());
    QCOMPARE(m.featureCount(), size_t(1));
    QVERIFY(areaOf(m, a) > 40000 + 3000);
    QVERIFY(m.feature(a)->bounds.top() < lv({0, 270}).y());
    QCOMPARE(m.feature(a)->bounds.bottom(), lv({0, 400}).y());  // the rest stays
    // Inward: a notch.
    m.undoStack()->undo();
    const std::vector<QPoint> in{{420, 300}, {430, 320}, {450, 335}, {470, 320}, {480, 300}};
    QTest::mousePress(view.get(), Qt::LeftButton, {}, in[0]);
    for (size_t i = 1; i < in.size(); ++i) QTest::mouseMove(view.get(), in[i]);
    QTest::mouseRelease(view.get(), Qt::LeftButton, {}, in.back());
    QCOMPARE(m.featureCount(), size_t(1));
    QVERIFY(areaOf(m, a) < 40000 - 2000);
    QVERIFY(areaOf(m, a) > 30000);
}

void TestAnnotations::currentClassOnNewShapes() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    m.setClasses(testClasses());
    m.setCurrentClass("Necrosis");
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    tool.setMode(AnnotationTool::Rectangle);
    drag(view.get(), {400, 300}, {450, 350});
    QCOMPARE(m.feature(m.selected())->className(), QString("Necrosis"));
    tool.setMode(AnnotationTool::Brush);
    setBrush(tool, 20);
    m.setSelected(0);
    drag(view.get(), {600, 300}, {620, 300});
    QCOMPARE(m.feature(m.selected())->className(), QString("Necrosis"));
}

void TestAnnotations::moveAndNudge() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    const FeatureId a = m.add(triangle(), "a");
    Feature bf = triangle();
    geom::transform(bf, QTransform::fromTranslate(400, 0));  // window +200 px
    const FeatureId b = m.add(bf, "b");
    m.setSelection({a, b});
    const QRectF a0 = m.feature(a)->bounds, b0 = m.feature(b)->bounds;
    const Viewport before = view->viewport();
    const int n0 = m.undoStack()->count();
    drag(view.get(), {450, 330}, {470, 340});  // inside a: moves both
    QCOMPARE(view->viewport().cx, before.cx);
    QCOMPARE(m.feature(a)->bounds, a0.translated(40, 20));
    QCOMPARE(m.feature(b)->bounds, b0.translated(40, 20));
    QCOMPARE(m.undoStack()->count(), n0 + 1);
    m.undoStack()->undo();
    QCOMPARE(m.feature(a)->bounds, a0);
    // A click inside (no drag) selects just that one.
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(450, 330));
    QCOMPARE(m.selection(), std::vector<FeatureId>{a});
    // Arrow keys nudge 1 screen px (Shift: 10); consecutive nudges are one step.
    const int n1 = m.undoStack()->index();
    QTest::keyClick(view.get(), Qt::Key_Right);
    QTest::keyClick(view.get(), Qt::Key_Down, Qt::ShiftModifier);
    QCOMPARE(m.feature(a)->bounds, a0.translated(2, 20));
    QCOMPARE(m.undoStack()->index(), n1 + 1);

    // Without a selection the arrows pan the view as before.
    m.setSelected(0);
    QTest::keyClick(view.get(), Qt::Key_Right);
    QVERIFY(view->viewport().cx > before.cx);
}

void TestAnnotations::resizeRectAndCircle() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    SelectEditor* ed = tool.editor();
    const FeatureId r = m.add(makeSquare(10000, 10000, 200), "rect");  // window (400,300)-(500,400)
    m.setSelected(r);
    QCOMPARE(ed->hitAt({500, 400}), SelectEditor::Hit::RectCorner);
    QCOMPARE(ed->hitAt({450, 300}), SelectEditor::Hit::RectEdge);
    drag(view.get(), {500, 400}, {520, 430});
    QCOMPARE(m.feature(r)->bounds, QRectF(10000, 10000, 240, 260));
    QCOMPARE(m.feature(r)->parts[0][0].size(), 5);  // still a rectangle
    drag(view.get(), {400, 365}, {380, 365});  // left edge
    QCOMPARE(m.feature(r)->bounds, QRectF(9960, 10000, 280, 260));
    // Ctrl+drag a corner: a free vertex; no longer axis-aligned.
    drag(view.get(), {380, 300}, {390, 290}, Qt::ControlModifier);
    QCOMPARE(m.feature(r)->parts[0][0][0], lv({390, 290}));
    QCOMPARE(ed->hitAt({520, 430}), SelectEditor::Hit::Vertex);

    // Circle: the four handles change the radius.
    Feature c;
    c.geomType = "Polygon";
    QPolygonF ring;
    for (int i = 0; i <= 32; ++i) ring.append(QPointF(10000, 10000) + QPointF(std::cos(2 * 3.14159265358979 * (i % 32) / 32), std::sin(2 * 3.14159265358979 * (i % 32) / 32)) * 100);
    c.parts = {{ring}};
    c.properties["radius"] = 100;
    const FeatureId ci = m.add(c, "circle");
    m.setSelected(ci);
    QCOMPARE(ed->hitAt({450, 300}), SelectEditor::Hit::CircleRadius);  // east, 50 px out
    drag(view.get(), {450, 300}, {470, 300});
    QVERIFY(qAbs(m.feature(ci)->properties["radius"].toDouble() - 140) < 1e-6);
    QCOMPARE(m.feature(ci)->parts[0][0].size(), geom::kEllipseSegments + 1);
    QVERIFY(qAbs(geom::ellipseBox(m.feature(ci)->parts[0][0]).width() - 280) < 1e-6);
    QCOMPARE(ed->hitAt({470, 300}), SelectEditor::Hit::CircleRadius);  // its handles follow
}

void TestAnnotations::squareAndEllipse() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    SelectEditor* ed = tool.editor();

    // A square resizes from its corners only, and stays square.
    Feature sq = makeSquare(10000, 10000, 200);  // window (400,300)-(500,400)
    sq.properties["shape"] = "square";
    const FeatureId s = m.add(sq, "square");
    m.setSelected(s);
    QCOMPARE(ed->hitAt({500, 400}), SelectEditor::Hit::RectCorner);
    QVERIFY(ed->hitAt({450, 300}) != SelectEditor::Hit::RectEdge);
    drag(view.get(), {500, 400}, {520, 450});  // (240, 300) from the opposite corner
    QCOMPARE(m.feature(s)->bounds, QRectF(10000, 10000, 300, 300));
    QCOMPARE(m.feature(s)->properties["shape"].toString(), QString("square"));
    // Without the hint it's a rectangle, with edge handles.
    Feature plain = *m.feature(s);
    geom::dropShapeHints(plain.properties);
    m.modify(s, plain, "plain");
    QCOMPARE(ed->hitAt({475, 300}), SelectEditor::Hit::RectEdge);

    // An ellipse resizes by its box, and stays an ellipse with an exact area.
    Feature el;
    el.geomType = "Polygon";
    el.parts = {{geom::ellipseRing({10000, 10000}, 100, 50)}};  // box window (350,275)-(450,325)
    el.properties["shape"] = "ellipse";
    el.properties["name"] = "Ellipse";
    const FeatureId e = m.add(el, "ellipse");
    m.setSelected(e);
    QVERIFY(qAbs(geom::ellipseBox(m.feature(e)->parts[0][0]).width() - 200) < 1e-6);
    QCOMPARE(ed->hitAt({450, 300}), SelectEditor::Hit::RectEdge);    // east
    QCOMPARE(ed->hitAt({450, 325}), SelectEditor::Hit::RectCorner);  // its box's corner
    drag(view.get(), {450, 300}, {470, 300});
    const QRectF box = geom::ellipseBox(m.feature(e)->parts[0][0]);
    QVERIFY2(qAbs(box.left() - 9900) < 1e-6 && qAbs(box.width() - 240) < 1e-6 && qAbs(box.height() - 100) < 1e-6,
             qPrintable(QString("%1 %2 %3").arg(box.left()).arg(box.width()).arg(box.height())));
    QCOMPARE(m.feature(e)->properties["shape"].toString(), QString("ellipse"));
    QVERIFY(qAbs(std::abs(geom::ringArea(m.feature(e)->parts[0][0])) - 3.14159265358979 * 120 * 50) < 1e-6);
    // Ctrl+drag its edge handle edits that vertex freely: a polygon now.
    drag(view.get(), {470, 300}, {480, 290}, Qt::ControlModifier);
    QVERIFY(!m.feature(e)->properties.contains("shape"));
    QCOMPARE(m.feature(e)->parts[0][0][0], lv({480, 290}));
}

void TestAnnotations::transformBox() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    SelectEditor* ed = tool.editor();
    const FeatureId a = m.add(makeSquare(10000, 10000, 200), "sq");  // window (400,300)-(500,400)
    m.setSelected(a);
    const int n0 = m.undoStack()->count();
    ed->startTransform();
    QVERIFY(ed->transforming());
    QCOMPARE(ed->hitAt({500, 400}), SelectEditor::Hit::XScale);
    QCOMPARE(ed->hitAt({450, 272}), SelectEditor::Hit::XRotate);
    QCOMPARE(ed->hitAt({450, 350}), SelectEditor::Hit::XMove);
    // Scale from the bottom-right corner (top-left stays).
    drag(view.get(), {500, 400}, {550, 450});
    QCOMPARE(m.feature(a)->bounds, QRectF(10000, 10000, 300, 300));
    // Rotate by a quarter turn about the center: the square's bounds stay.
    const QPointF c = m.feature(a)->bounds.center();
    const QPointF top((c.x() - 10000) / 2 + 400, (10000 - 10000) / 2 + 300 - 28);
    drag(view.get(), top.toPoint(), QPoint(int(top.x() + ((c.y() - 10000) / 2 + 300 - top.y()) + 0.5), int((c.y() - 10000) / 2 + 300)));
    QRectF rb = m.feature(a)->bounds;
    QVERIFY(qAbs(rb.width() - 300) < 0.5 && qAbs(rb.center().x() - c.x()) < 0.5);
    // The whole session is one undo step; Esc puts everything back.
    QCOMPARE(m.undoStack()->count(), n0 + 1);
    QTest::keyClick(view.get(), Qt::Key_Escape);
    QVERIFY(!ed->transforming());
    QCOMPARE(m.feature(a)->bounds, QRectF(10000, 10000, 200, 200));
    QCOMPARE(m.undoStack()->count(), n0);
    // Enter keeps it.
    ed->startTransform();
    drag(view.get(), {500, 400}, {450, 350});
    QTest::keyClick(view.get(), Qt::Key_Return);
    QVERIFY(!ed->transforming());
    QCOMPARE(m.feature(a)->bounds, QRectF(10000, 10000, 100, 100));
    QCOMPARE(m.undoStack()->count(), n0 + 1);
}

void TestAnnotations::clipboard() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    SelectEditor* ed = tool.editor();
    ed->slideKey = "slideA";
    Feature f = makeSquare(10000, 10000, 200);
    f.id = "rectangle_1700000000000";
    f.properties["name"] = "Box";
    const FeatureId a = m.add(f, "sq");
    m.setSelected(a);
    ed->copy();
    // Same slide: the copy goes under the cursor.
    ed->noteCursor({200, 200});  // level-0 (9600, 9800)
    QCOMPARE(ed->paste(), 1);
    QCOMPARE(m.featureCount(), size_t(2));
    const Feature* p = m.feature(m.selected());
    QVERIFY(m.selected() != a);
    QCOMPARE(p->bounds.center(), QPointF(9600, 9800));
    QCOMPARE(p->name(), QString("Box"));
    QVERIFY(p->id.startsWith("rectangle_") && p->id != f.id);
    // Another slide: the same place.
    ed->slideKey = "slideB";
    QCOMPARE(ed->paste(), 1);
    QCOMPARE(m.feature(m.selected())->bounds, QRectF(10000, 10000, 200, 200));
    // Duplicate: offset by 16 screen px; cut removes.
    m.setSelected(a);
    ed->duplicate();
    QCOMPARE(m.featureCount(), size_t(4));
    QCOMPARE(m.feature(m.selected())->bounds.topLeft(), QPointF(10032, 10032));
    m.setSelected(a);
    ed->cut();
    QCOMPARE(m.featureCount(), size_t(3));
    // Pasting plain GeoJSON text from elsewhere works too.
    QGuiApplication::clipboard()->setText(QJsonDocument(square(5, 5, 10)).toJson());
    QCOMPARE(ed->paste(), 1);
    QCOMPARE(m.feature(m.selected())->bounds, QRectF(5, 5, 10, 10));
}



// ---- view navigation --------------------------------------------------------
// (The view isn't exposed here, so zooms apply at once instead of animating.)

static void wheel(SlideView* v, QPointF at, int delta) {
    QWheelEvent e(at, v->mapToGlobal(at), QPoint(), QPoint(0, delta), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(v, &e);
}

void TestAnnotations::wheelZoom() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    const QPointF at(100, 100);
    const QPointF under = view->toSlide(at);
    const double s0 = view->viewport().scale;
    wheel(view.get(), at, 120);
    QVERIFY(qAbs(view->viewport().scale - s0 * 1.2) < 1e-9);  // wheel up zooms in
    QVERIFY(QLineF(view->toSlide(at), under).length() < 1e-6);  // about the cursor
    view->invertWheel = true;
    wheel(view.get(), at, 120);  // now wheel up zooms out
    QVERIFY(qAbs(view->viewport().scale - s0) < 1e-9);
    QVERIFY(QLineF(view->toSlide(at), under).length() < 1e-6);
}

void TestAnnotations::zoomLimits() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    const QPointF c(400, 300);
    view->zoomTo(100, c);
    QCOMPARE(view->viewport().scale, SlideView::kMaxScale);
    view->zoomTo(1e-9, c);
    QCOMPARE(view->viewport().scale, view->minScale());
    // Half the fit scale.
    const QSizeF s = view->slide()->size();
    QVERIFY(qAbs(view->minScale() - 0.5 * std::min(800 / s.width(), 600 / s.height())) < 1e-12);
    // Fit leaves a 5% margin.
    view->fitToWindow();
    QVERIFY(qAbs(view->viewport().scale - 0.95 * std::min(800 / s.width(), 600 / s.height())) < 1e-12);
}

void TestAnnotations::escapeReachesWindow() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    QSignalSpy esc(view.get(), &SlideView::escapePressed);
    // Esc cancels a shape in progress first...
    tool.setMode(AnnotationTool::Polygon);
    for (QPoint p : {QPoint(100, 100), QPoint(200, 100)}) QTest::mouseClick(view.get(), Qt::LeftButton, {}, p);
    QTest::keyClick(view.get(), Qt::Key_Escape);
    QCOMPARE(esc.count(), 0);
    // ...then a selection; only a spare Esc goes on (to leave full screen).
    m.add(makeSquare(10000, 10000, 200), "sq");
    tool.setMode(AnnotationTool::Select);
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(450, 350));
    QVERIFY(m.selected() != 0);
    QTest::keyClick(view.get(), Qt::Key_Escape);
    QCOMPARE(m.selected(), FeatureId(0));
    QCOMPARE(esc.count(), 0);
    QTest::keyClick(view.get(), Qt::Key_Escape);
    QCOMPARE(esc.count(), 1);
}

// ---- picking what's under a click -----------------------------------------

void TestAnnotations::hitPriority() {
    AnnotationModel m;
    // Added first, so under everything in the old drawing order.
    Feature pt;
    pt.geomType = "Point";
    pt.parts = {{QPolygonF{QPointF(500, 500)}}};
    const FeatureId p = m.add(pt, "pt");
    Feature ln;
    ln.geomType = "LineString";
    ln.parts = {{QPolygonF{QPointF(100, 300), QPointF(900, 300)}}};
    const FeatureId l = m.add(ln, "line");
    const FeatureId small = m.add(makeSquare(400, 400, 200), "small");
    const FeatureId big = m.add(makeSquare(0, 0, 1000), "big");
    const FeatureId edge = m.add(makeSquare(-50, 700, 100), "edge");  // across big's left side

    // Drawing order: areas, then lines, then points.
    const std::vector<FeatureId> vis = m.visibleIn(QRectF(0, 0, 1000, 1000));
    QCOMPARE(vis.size(), size_t(5));
    QCOMPARE(vis[3], l);
    QCOMPARE(vis[4], p);

    // A point and a line beat the areas they sit on.
    QCOMPARE(m.hitTest({500, 500}, 2, 1), p);
    QCOMPARE(m.hitStack({500, 500}, 2, 1), (std::vector<FeatureId>{p, small, big}));
    QCOMPARE(m.hitTest({200, 301}, 2), l);
    // Inside two areas: the smaller first.
    QCOMPARE(m.hitStack({450, 450}, 2), (std::vector<FeatureId>{small, big}));
    QCOMPARE(m.hitTest({100, 100}, 2), big);
    // On big's border, inside `edge`: the border.
    QCOMPARE(m.hitStack({1, 750}, 2), (std::vector<FeatureId>{big, edge}));
    QCOMPARE(m.hitTest({2000, 2000}, 2), FeatureId(0));
}

void TestAnnotations::clickSteppingDown() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    // Window (400,300)-(500,400) and (300,200)-(600,500).
    const FeatureId small = m.add(makeSquare(10000, 10000, 200), "small");
    const FeatureId big = m.add(makeSquare(9800, 9800, 600), "big");
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(450, 350));
    QCOMPARE(m.selected(), small);
    // Again in the same spot: the next one down, then round again.
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(451, 350));
    QCOMPARE(m.selected(), big);
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(450, 350));
    QCOMPARE(m.selected(), small);
    // Elsewhere on the small one: it stays (no stepping).
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(420, 320));
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(480, 380));
    QCOMPARE(m.selected(), small);
    // Ctrl+click doesn't step: it adds.
    QTest::mouseClick(view.get(), Qt::LeftButton, Qt::ControlModifier, QPoint(350, 250));
    QCOMPARE(m.selection().size(), size_t(2));
    // Box select's click steps too.
    tool.setMode(AnnotationTool::BoxSelect);
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(450, 350));
    QCOMPARE(m.selected(), small);
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(450, 350));
    QCOMPARE(m.selected(), big);
}

void TestAnnotations::escapeToSelect() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    QSignalSpy esc(view.get(), &SlideView::escapePressed);
    tool.setSubtract(true);
    tool.setMode(AnnotationTool::Rectangle);
    // A rectangle in progress, then the selection it leaves, then the tool.
    QTest::mousePress(view.get(), Qt::LeftButton, {}, QPoint(100, 100));
    QTest::mouseMove(view.get(), QPoint(200, 200));
    QTest::keyClick(view.get(), Qt::Key_Escape);
    QCOMPARE(m.featureCount(), size_t(0));
    QTest::mouseRelease(view.get(), Qt::LeftButton, {}, QPoint(200, 200));
    QCOMPARE(tool.mode(), AnnotationTool::Rectangle);
    m.setSelected(m.add(makeSquare(10000, 10000, 200), "sq"));
    QTest::keyClick(view.get(), Qt::Key_Escape);
    QCOMPARE(m.selected(), FeatureId(0));
    QCOMPARE(tool.mode(), AnnotationTool::Rectangle);
    QTest::keyClick(view.get(), Qt::Key_Escape);
    QCOMPARE(tool.mode(), AnnotationTool::Select);
    QVERIFY(!tool.subtract());
    QCOMPARE(esc.count(), 0);
    // In Select with nothing to do, Esc goes on to the window.
    QTest::keyClick(view.get(), Qt::Key_Escape);
    QCOMPARE(esc.count(), 1);
}

void TestAnnotations::measurePaint() {
    AnnotationModel m;
    m.setUmPerPx(0.5);
    auto measure = [&](double x0, double x1) {
        Feature f;
        f.geomType = "LineString";
        f.parts = {{QPolygonF{QPointF(x0, 50), QPointF(x1, 50)}}};
        f.properties["type"] = "measure";
        return m.add(f, "measure");
    };
    measure(50, 350);    // 300 px: 150.0 µm, room for its label
    measure(400, 420);   // too short for one
    QImage img(500, 100, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        paintAnnotations(p, m, QRectF(0, 0, 500, 100), 1);
    }
    // The label's dark box around the middle of the long one only.
    auto darkIn = [&](int x0, int x1) {
        int n = 0;
        for (int y = 40; y <= 60; ++y)
            for (int x = x0; x <= x1; ++x) {
                const QRgb c = img.pixel(x, y);
                n += qAlpha(c) > 150 && qRed(c) < 60 && qGreen(c) < 60 && qBlue(c) < 60;
            }
        return n;
    };
    QVERIFY(darkIn(180, 220) > 100);
    QCOMPARE(darkIn(400, 420), 0);
    // End ticks, across the line, 5 px out; nothing beside them.
    QVERIFY(qAlpha(img.pixel(50, 45)) > 100 && qAlpha(img.pixel(350, 55)) > 100);
    QVERIFY(qAlpha(img.pixel(400, 45)) > 100);
    QCOMPARE(qAlpha(img.pixel(70, 45)), 0);
    // A plain line has no ticks.
    Feature line;
    line.geomType = "LineString";
    line.parts = {{QPolygonF{QPointF(50, 90), QPointF(350, 90)}}};
    m.add(line, "line");
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        paintAnnotations(p, m, QRectF(0, 0, 500, 100), 1);
    }
    QCOMPARE(qAlpha(img.pixel(50, 84)), 0);
}

// A shape's own fill (properties.fillOpacity, the spec's per-feature
// override): 0 draws an outline only; Properties turns it off and on.
void TestAnnotations::shapeFill() {
    Feature sq;
    sq.geomType = "Polygon";
    sq.parts = {{QPolygonF{QPointF(20, 20), QPointF(80, 20), QPointF(80, 80), QPointF(20, 80), QPointF(20, 20)}}};
    QCOMPARE(sq.fillOpacity(0.3), 0.3);  // the layer's
    sq.properties["fillOpacity"] = 2;
    QCOMPARE(sq.fillOpacity(0.3), 1.0);  // clamped
    sq.properties["fillOpacity"] = "x";
    QCOMPARE(sq.fillOpacity(0.3), 0.3);  // not a number: the layer's
    sq.properties.remove("fillOpacity");

    AnnotationModel m;
    const FeatureId id = m.add(sq, "add");
    auto paint = [&] {
        QImage img(100, 100, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        paintAnnotations(p, m, QRectF(0, 0, 100, 100), 1);
        p.end();
        return img;
    };
    QVERIFY(qAlpha(paint().pixel(50, 50)) > 0);  // filled, as its layer says
    PropertiesPanel panel(&m);
    m.setSelection({id});
    auto* fill = panel.findChild<QCheckBox*>("fill");
    QVERIFY(fill && !fill->isHidden());
    QCOMPARE(fill->checkState(), Qt::Checked);
    fill->click();  // off
    QCOMPARE(m.feature(id)->properties.value("fillOpacity").toDouble(-1), 0.0);
    const QImage outline = paint();
    QCOMPARE(qAlpha(outline.pixel(50, 50)), 0);  // inside: nothing
    QVERIFY(qAlpha(outline.pixel(20, 50)) > 0);  // the border is still drawn
    QCOMPARE(m.hitTest({50, 50}, 2), id);         // still picked from inside
    fill->click();  // on: back to the layer's fill, no override left
    QVERIFY(!m.feature(id)->properties.contains("fillOpacity"));
    QVERIFY(qAlpha(paint().pixel(50, 50)) > 0);
    m.undoStack()->undo();
    QCOMPARE(m.feature(id)->properties.value("fillOpacity").toDouble(-1), 0.0);

    // A layer without fill (a vendor file's): turning it on gives the usual 0.3.
    Layer bare;
    bare.name = "Imported";
    bare.fillOpacity = 0;
    const LayerId bareId = m.addLayer(bare);
    Feature other = sq;
    other.layer = bareId;
    const FeatureId oid = m.add(other, "add");
    m.setSelection({oid});
    QCOMPARE(fill->checkState(), Qt::Unchecked);
    fill->click();
    QCOMPARE(m.feature(oid)->properties.value("fillOpacity").toDouble(-1), 0.3);
    // Mixed (the first is an outline again after the undo): both ways.
    m.setSelection({id, oid});
    QCOMPARE(fill->checkState(), Qt::PartiallyChecked);
    // Not shown for lines or points.
    Feature ln;
    ln.geomType = "LineString";
    ln.parts = {{QPolygonF{QPointF(0, 0), QPointF(10, 10)}}};
    m.setSelection({m.add(ln, "add")});
    QVERIFY(fill->isHidden());
}

// ---- tool options (issue #10) ----------------------------------------------

void TestAnnotations::pointAndArrowStyle() {
    Feature pt;
    pt.geomType = "Point";
    pt.parts = {{QPolygonF{QPointF(100, 100)}}};
    // Defaults: today's look (10 px circle, 15 px arrowhead).
    QCOMPARE(pt.markerShape(), Feature::Marker::Circle);
    QCOMPARE(pt.markerSize(), 10.0);
    QCOMPARE(pt.arrowSize(), 15.0);
    for (Feature::Marker mk : {Feature::Marker::Circle, Feature::Marker::Square, Feature::Marker::Diamond, Feature::Marker::Cross})
        QCOMPARE(Feature::markerFromName(Feature::markerName(mk)), mk);
    QCOMPARE(Feature::markerFromName("bogus"), Feature::Marker::Circle);
    // Out-of-range sizes are clamped (they must stay inside the repaint margin).
    pt.properties["markerSize"] = 500;
    QCOMPARE(pt.markerSize(), Feature::kMaxMarkerSize);
    pt.properties["markerSize"] = 20;
    pt.properties["markerShape"] = "diamond";
    QCOMPARE(pt.markerShape(), Feature::Marker::Diamond);

    // A big marker is hit anywhere on it, given the screen px size.
    AnnotationModel m;
    const FeatureId id = m.add(pt, "add");
    QCOMPARE(m.hitTest({109, 100}, 6), FeatureId(0));  // beyond the 6 px tolerance
    QCOMPARE(m.hitTest({109, 100}, 6, 1), id);         // within its 10 px radius
    QCOMPARE(m.hitTest({112, 100}, 6, 1), FeatureId(0));
}

namespace {

// Settings under a test organization, cleared before and after.
struct TestSettings {
    TestSettings() {
        QCoreApplication::setOrganizationName("WSILabsTest");
        clear();
    }
    ~TestSettings() { clear(); }
    static void clear() {
        QSettings st;
        st.remove("toolOptions");
        st.remove("annotations/brushSize");
    }
};

template <class T>
T* child(QWidget& w, const char* name) {
    T* c = w.findChild<T*>(QLatin1String(name));
    if (!c) qFatal("no child %s", name);
    return c;
}

}  // namespace

// Help > About: the versions and places, and Copy Details; Quick Reference.
void TestAnnotations::aboutDialog() {
    AboutDialog d(QStringLiteral("D3D11 / Test GPU"));
    QStringList names;
    for (const auto& [name, value] : d.details()) {
        names << name;
        QVERIFY2(!value.isEmpty(), qPrintable(name));
    }
    for (const char* n : {"Version", "Qt", "libwsireader", "ONNX Runtime", "wsiannotations", "Graphics", "Settings", "Annotations"})
        QVERIFY2(names.contains(QLatin1String(n)), n);
    const QString text = d.detailsText();
    QVERIFY(text.contains(QStringLiteral("Graphics: D3D11 / Test GPU")));
    QVERIFY(text.contains(QStringLiteral("Qt: ") + QLatin1String(qVersion())));
    QVERIFY(text.contains(QStringLiteral("libwsireader: v")));
    child<QPushButton>(d, "copyDetails")->click();
    QCOMPARE(QGuiApplication::clipboard()->text(), text);
    // The notices, filled in by CMake beside the exe (here, the tests').
    QVERIFY(child<QPushButton>(d, "notices")->isEnabled());
    QFile nf(AboutDialog::noticesFile());
    QVERIFY(nf.open(QIODevice::ReadOnly));
    const QString notices = QString::fromUtf8(nf.readAll());
    QVERIFY(notices.startsWith(QStringLiteral("OpenScope ")));
    QVERIFY(notices.contains(QStringLiteral("Qt ") + QLatin1String(qVersion())));
    QVERIFY(notices.contains(QStringLiteral("Statically linked C libraries:")));
    QVERIFY2(!QRegularExpression(QStringLiteral("@[A-Z_]+@")).match(notices).hasMatch(), "a placeholder left unfilled");
    // The LICENSES folder beside it (CMake assembles it, as a release has it):
    // every file the notices name is there, and every file there is named.
    const QDir appDir(QCoreApplication::applicationDirPath());
    QSet<QString> named;
    for (auto it = QRegularExpression(QStringLiteral(R"re(LICENSES\\[\w.\-\\]*[\w])re")).globalMatch(notices); it.hasNext();) {
        const QString ref = it.next().captured().replace(QLatin1Char('\\'), QLatin1Char('/'));  // on any OS
        named.insert(ref);
        QVERIFY2(QFileInfo::exists(appDir.filePath(ref)), qPrintable(ref));
    }
    QDirIterator files(appDir.filePath(QStringLiteral("LICENSES")), QDir::Files, QDirIterator::Subdirectories);
    int count = 0;
    while (files.hasNext()) {
        const QString rel = appDir.relativeFilePath(files.next());
        QVERIFY2(named.contains(rel), qPrintable(rel + QStringLiteral(" isn't in the notices")));
        ++count;
    }
    QVERIFY(count > 20);
    // Shown with working links: web addresses always, license files where they are.
    QTemporaryDir app;
    QDir(app.path()).mkpath("LICENSES/onnxruntime");
    QFile lf(app.filePath("LICENSES/onnxruntime/LICENSE.txt"));
    QVERIFY(lf.open(QIODevice::WriteOnly));
    lf.close();
    const QString html = AboutDialog::linkify(QStringLiteral(R"(see (https://fontawesome.com), and LICENSES\onnxruntime\LICENSE.txt; not LICENSES\none.txt. <b>)"),
                                              app.path());
    QVERIFY(html.contains(QStringLiteral("(<a href=\"https://fontawesome.com\">https://fontawesome.com</a>)")));
    QVERIFY(html.contains(QStringLiteral(R"(>LICENSES\onnxruntime\LICENSE.txt</a>;)")));
    QVERIFY(html.contains(QStringLiteral(R"(not LICENSES\none.txt.)")));  // missing: no link
    QVERIFY(html.contains(QStringLiteral("&lt;b&gt;")));
    QVERIFY(AboutDialog::linkify(notices, app.path()).contains(QStringLiteral("<a href=\"https://doc.qt.io/qt-6/licenses-used-in-qt.html\">")));
    QuickReferenceDialog q;
    QVERIFY(child<QTextBrowser>(q, "reference")->toPlainText().contains(QStringLiteral("Smart outline")));
    // OPENSCOPE_SHOT_DIR: save pictures of both, to look at.
    if (const QString dir = qEnvironmentVariable("OPENSCOPE_SHOT_DIR"); !dir.isEmpty()) {
        d.show();
        q.show();
        QCoreApplication::processEvents();
        d.grab().save(QDir(dir).filePath("about.png"));
        q.grab().save(QDir(dir).filePath("reference.png"));
        AboutDialog::showNotices(&d);
        QCoreApplication::processEvents();
        for (QWidget* w : QApplication::topLevelWidgets())
            if (w->isVisible() && w->windowTitle() == QLatin1String("Third-Party Notices")) w->grab().save(QDir(dir).filePath("notices.png"));
    }
}

void TestAnnotations::toolOptionsPages() {
    using T = AnnotationTool;
    // Settings only for the tools that have them.
    for (T::Mode mode : {T::Brush, T::Eraser, T::Nudge, T::Point, T::Arrow, T::Freehand, T::Rectangle, T::Square, T::Ellipse, T::Circle})
        QVERIFY2(ToolOptionsBar::hasOptions(mode), qPrintable(QString::number(int(mode))));
    for (T::Mode mode : {T::Select, T::BoxSelect, T::LassoSelect, T::Line, T::Measure, T::Polygon})
        QVERIFY2(!ToolOptionsBar::hasOptions(mode), qPrintable(QString::number(int(mode))));

    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    TestSettings settings;
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    ToolOptionsBar bar(&tool, view.get());
    bar.resize(1600, 40);  // room for every page (a narrow toolbar hides what doesn't fit)
    bar.show();
    // Each tool shows its own controls and no others.
    const std::pair<T::Mode, const char*> pages[] = {{T::Brush, "brushSize"},       {T::Eraser, "brushSize"},
                                                     {T::Nudge, "brushSize"},       {T::Point, "marker"},
                                                     {T::Arrow, "arrowSize"},       {T::Freehand, "freehandTolerance"},
                                                     {T::Rectangle, "rectFixed"},   {T::Square, "squareFixed"},
                                                     {T::Ellipse, "ellipseFixed"},  {T::Circle, "circleFixed"}};
    const char* all[] = {"brushSize", "marker", "arrowSize", "freehandTolerance", "rectFixed", "squareFixed", "ellipseFixed", "circleFixed"};
    for (const auto& [mode, name] : pages) {
        tool.setMode(mode);
        QCoreApplication::processEvents();  // the toolbar lays out (and shows) widgets on its next pass
        QVERIFY(bar.hasOptions());
        for (const char* other : all)
            QVERIFY2(child<QWidget>(bar, other)->isVisibleTo(&bar) == (qstrcmp(other, name) == 0), qPrintable(QStringLiteral("%1 / %2").arg(name, other)));
    }
    tool.setMode(T::Polygon);
    QVERIFY(!bar.hasOptions());
}

// A number typed into the options bar applies with Enter, or when the field
// loses the focus (MainWindow takes it for the slide on a click), even with
// the numbered tool keys (1-9) in the window.
void TestAnnotations::toolOptionsTyping() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    TestSettings settings;
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    QMainWindow win;
    auto* bar = new ToolOptionsBar(&tool, view.get());
    win.addToolBar(bar);
    int fired = 0;
    for (int k = 1; k <= 9; ++k) {
        auto* a = new QAction(&win);
        a->setShortcut(QKeySequence(Qt::Key(Qt::Key_0 + k)));
        QObject::connect(a, &QAction::triggered, [&] { ++fired; });
        win.addAction(a);
    }
    auto* canvas = new QWidget;
    canvas->setFocusPolicy(Qt::StrongFocus);
    win.setCentralWidget(canvas);
    win.resize(1600, 300);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));
    tool.setMode(AnnotationTool::Brush);
    QCoreApplication::processEvents();
    auto* square = child<QDoubleSpinBox>(*bar, "brushSize");
    square->setFocus();
    square->selectAll();
    QTest::keyClicks(square, "250");
    QTest::keyClick(square, Qt::Key_Return);
    QCOMPARE(fired, 0);
    QCOMPARE(tool.options().brushPx, 250.0);
    square->setFocus();
    square->selectAll();
    QTest::keyClicks(square, "77");
    canvas->setFocus();
    QCOMPARE(tool.options().brushPx, 77.0);
}

void TestAnnotations::toolOptionsApply() {
    auto view = makeView();
    if (!view) QSKIP("set OPENSCOPE_TEST_SLIDE to run tool tests");
    TestSettings settings;
    using T = AnnotationTool;
    AnnotationModel m;
    AnnotationTool tool(view.get(), &m);
    view->setTool(&tool);
    auto bar = std::make_unique<ToolOptionsBar>(&tool, view.get());
    const double um = tool.umPerPx();
    QVERIFY(um > 0);  // the test slide knows its resolution

    // Brush size: the field sets it, and it's saved.
    tool.setMode(T::Brush);
    auto* size = child<QDoubleSpinBox>(*bar, "brushSize");
    size->setValue(30);
    QCOMPARE(tool.brushPx(), 30.0);
    QCOMPARE(ToolOptionsBar::load().brushPx, 30.0);
    // ... and Alt+wheel shows in the field.
    QWheelEvent wheel(QPointF(400, 300), view->mapToGlobal(QPointF(400, 300)), QPoint(), QPoint(0, 120), Qt::NoButton, Qt::AltModifier,
                      Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(view.get(), &wheel);
    QVERIFY(tool.brushPx() > 34 && tool.brushPx() < 35);
    QCOMPARE(size->value(), std::round(tool.brushPx()));
    QCOMPARE(ToolOptionsBar::load().brushPx, tool.brushPx());

    // Fixed in µm: the same physical size at any zoom.
    // (A new bar loads the saved settings into the tool.)
    setBrush(tool, 12);
    bar = std::make_unique<ToolOptionsBar>(&tool, view.get());
    QCOMPARE(tool.options().brushPx, ToolOptionsBar::load().brushPx);
    size = child<QDoubleSpinBox>(*bar, "brushSize");
    size->setValue(30);
    child<QCheckBox>(*bar, "brushFixed")->setChecked(true);
    QVERIFY(tool.options().brushFixedUm);
    QCOMPARE(tool.brushPx(), 30.0);  // unchanged at this zoom
    const double brushUm = tool.options().brushUm;
    QVERIFY(std::abs(brushUm - 30 / 0.5 * um) < 1e-6);  // 30 screen px at 0.5 screen px per level-0 px
    QVERIFY(size->suffix().contains(QStringLiteral("µm")));
    view->setViewport({10000, 10000, 1.0});  // twice the zoom
    QVERIFY(std::abs(tool.brushPx() - 60) < 1e-6);
    QCOMPARE(tool.options().brushUm, brushUm);
    QVERIFY(child<QLabel>(*bar, "brushEquiv")->text().contains(QStringLiteral("60")));
    // Its paint stroke is that size too: radius 30 screen px = 30 level-0 px at scale 1.
    drag(view.get(), {300, 500}, {360, 500});
    QCOMPARE(m.featureCount(), size_t(1));
    const QRectF stroke = m.feature(m.selected())->bounds;
    QVERIFY2(std::abs(stroke.height() - 60) < 2, qPrintable(QString::number(stroke.height())));
    QVERIFY(ToolOptionsBar::load().brushFixedUm);
    view->setViewport({10000, 10000, 0.5});

    // Rectangle of a fixed size: a click places it, centered.
    tool.setMode(T::Rectangle);
    child<QCheckBox>(*bar, "rectFixed")->setChecked(true);
    child<QDoubleSpinBox>(*bar, "rectWidth")->setValue(1000);
    child<QDoubleSpinBox>(*bar, "rectHeight")->setValue(500);
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(400, 300));  // level-0 (10000, 10000)
    QCOMPARE(m.featureCount(), size_t(2));
    const QRectF r = m.feature(m.selected())->bounds;
    QVERIFY(std::abs(r.width() - 1000 / um) < 1e-6);
    QVERIFY(std::abs(r.height() - 500 / um) < 1e-6);
    QVERIFY(std::abs(r.center().x() - 10000) < 1e-6 && std::abs(r.center().y() - 10000) < 1e-6);
    // Off again: dragging works as before.
    child<QCheckBox>(*bar, "rectFixed")->setChecked(false);
    drag(view.get(), {100, 100}, {150, 120});
    QCOMPARE(m.feature(m.selected())->bounds.size(), QSizeF(100, 40));
    // Circle: the diameter, centered on the click.
    tool.setMode(T::Circle);
    child<QCheckBox>(*bar, "circleFixed")->setChecked(true);
    child<QDoubleSpinBox>(*bar, "circleSize")->setValue(200);
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(200, 200));  // level-0 (9600, 9800)
    {
        const Feature& c = *m.feature(m.selected());
        QVERIFY(std::abs(c.properties["radius"].toDouble() - 100 / um) < 1e-6);
        const QRectF box = geom::ellipseBox(c.parts[0][0]);
        QVERIFY(std::abs(box.width() - 200 / um) < 1e-6);
        QVERIFY(std::abs(box.center().x() - 9600) < 1e-6 && std::abs(box.center().y() - 9800) < 1e-6);
    }
    // Square by area: 1 mm².
    tool.setMode(T::Square);
    child<QCheckBox>(*bar, "squareFixed")->setChecked(true);
    auto* by = child<QComboBox>(*bar, "squareBy");
    by->setCurrentIndex(1);
    emit by->activated(1);
    auto* squareSize = child<QDoubleSpinBox>(*bar, "squareSize");
    QVERIFY(squareSize->suffix().contains(QStringLiteral("mm²")));
    squareSize->setValue(1);
    QCOMPARE(tool.options().square.w, 1000.0);  // side, µm
    QVERIFY(child<QLabel>(*bar, "squareInfo")->text().contains(QStringLiteral("1.00 mm")));
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(600, 300));
    {
        const Feature& sq = *m.feature(m.selected());
        QCOMPARE(sq.name(), QString("Square"));
        QVERIFY(std::abs(sq.bounds.width() - 1000 / um) < 1e-6 && std::abs(sq.bounds.height() - 1000 / um) < 1e-6);
    }
    // Ellipse: width x height.
    tool.setMode(T::Ellipse);
    child<QCheckBox>(*bar, "ellipseFixed")->setChecked(true);
    child<QDoubleSpinBox>(*bar, "ellipseWidth")->setValue(300);
    child<QDoubleSpinBox>(*bar, "ellipseHeight")->setValue(100);
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(300, 400));
    {
        const QRectF box = geom::ellipseBox(m.feature(m.selected())->parts[0][0]);
        QVERIFY(std::abs(box.width() - 300 / um) < 1e-6 && std::abs(box.height() - 100 / um) < 1e-6);
    }
    // px: the sizes carry over in the new unit; a circle by area in px².
    tool.setMode(T::Circle);
    auto* unit = child<QComboBox>(*bar, "circleUnit");
    unit->setCurrentIndex(unit->findData(int(ToolOptions::Unit::Px)));
    emit unit->activated(unit->currentIndex());
    QCOMPARE(tool.options().shapeUnit, ToolOptions::Unit::Px);
    QVERIFY(std::abs(tool.options().circle.w - 200 / um) < 1e-6);
    QVERIFY(std::abs(tool.options().square.w - 1000 / um) < 1e-6);
    by = child<QComboBox>(*bar, "circleBy");
    by->setCurrentIndex(1);
    emit by->activated(1);
    auto* circleSize = child<QDoubleSpinBox>(*bar, "circleSize");
    QVERIFY(circleSize->suffix().contains(QStringLiteral("px²")));
    circleSize->setValue(31416);
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(250, 450));
    {
        const Feature& c = *m.feature(m.selected());
        QVERIFY(std::abs(std::abs(geom::ringArea(c.parts[0][0])) - 31416) < 1e-3);
        QVERIFY(std::abs(c.properties["radius"].toDouble() - std::sqrt(31416 / 3.14159265358979)) < 1e-6);
    }

    // Points and arrows carry the style they were drawn with.
    tool.setMode(T::Point);
    auto* marker = child<QComboBox>(*bar, "marker");
    marker->setCurrentIndex(marker->findData(int(Feature::Marker::Square)));
    emit marker->activated(marker->currentIndex());
    child<QSpinBox>(*bar, "markerSize")->setValue(16);
    QTest::mouseClick(view.get(), Qt::LeftButton, {}, QPoint(700, 500));
    const Feature& pt = *m.feature(m.selected());
    QCOMPARE(pt.kind(), Feature::Kind::Point);
    QCOMPARE(pt.markerShape(), Feature::Marker::Square);
    QCOMPARE(pt.markerSize(), 16.0);
    tool.setMode(T::Arrow);
    child<QSpinBox>(*bar, "arrowSize")->setValue(22);
    drag(view.get(), {100, 500}, {200, 550});
    QVERIFY(m.feature(m.selected())->isArrow());
    QCOMPARE(m.feature(m.selected())->arrowSize(), 22.0);

    // Freehand settings reach the tool and are saved.
    tool.setMode(T::Freehand);
    child<QDoubleSpinBox>(*bar, "freehandTolerance")->setValue(4);
    child<QCheckBox>(*bar, "penRedraw")->setChecked(false);
    QCOMPARE(tool.options().freehandTolerance, 4.0);
    QVERIFY(!tool.options().penRedraw);
    QVERIFY(!child<QSpinBox>(*bar, "penSnap")->isEnabled());
    const ToolOptions saved = ToolOptionsBar::load();
    QCOMPARE(saved.freehandTolerance, 4.0);
    QVERIFY(!saved.penRedraw);
    QCOMPARE(saved.marker, Feature::Marker::Square);
    QCOMPARE(saved.arrowSize, 22.0);
    QVERIFY(!saved.rect.on && saved.circle.on && saved.square.on && saved.ellipse.on);
    QVERIFY(saved.square.byArea && saved.circle.byArea);
    QCOMPARE(saved.shapeUnit, ToolOptions::Unit::Px);
    QVERIFY(std::abs(saved.ellipse.h - 100 / um) < 1e-6);  // in px now
}

// ---- fluorescence channels --------------------------------------------------
// OPENSCOPE_TEST_FLUOR: fluorescence slides separated by ';' (e.g. wsireader's
// LuCa-7color_crop.ome.tiff, 8-bit, and XT375_crop.ome.tif, 16-bit).
static QStringList fluorSlides() {
    QStringList out;
    for (const QString& p : qEnvironmentVariable("OPENSCOPE_TEST_FLUOR").split(';', Qt::SkipEmptyParts))
        if (QFileInfo::exists(p)) out << p;
    return out;
}

// A fluorescence slide opens as channels with wsireader's defaults; channel
// tiles are gray at the channel's depth; tiles and regions for the tools are
// the composite as shown.
void TestAnnotations::fluorescenceSlide() {
    const QStringList paths = fluorSlides();
    if (paths.isEmpty()) QSKIP("set OPENSCOPE_TEST_FLUOR");
    for (const QString& path : paths) {
        QString err;
        auto s = Slide::open(path, &err);
        QVERIFY2(s, qPrintable(err));
        QVERIFY(s->isFluorescence());
        const auto& ch = s->channels();
        QVERIFY(ch.size() >= 2);
        QCOMPARE(s->displayDefaults().size(), ch.size());
        QCOMPARE(s->display(), s->displayDefaults());
        QCOMPARE(s->combine(), ch.size() <= 7 ? ChannelCombine::Add : ChannelCombine::Max);
        const QImage t = s->decodeChannelTile(0, s->overviewLevel(), 0, 0, &err);
        QVERIFY2(!t.isNull(), qPrintable(err));
        QCOMPARE(t.format(), ch[0].bits == 16 ? QImage::Format_Grayscale16 : QImage::Format_Grayscale8);
        // The RGBA tile is the composite: what wsireader renders there.
        const LevelInfo& l = s->levels()[s->overviewLevel()];
        const QImage rgba = s->decodeTile(s->overviewLevel(), 0, 0, &err);
        QVERIFY2(!rgba.isNull(), qPrintable(err));
        const QImage ref = s->compositeRegion(QRectF(0, 0, rgba.width() * l.downsample, rgba.height() * l.downsample), rgba.size());
        QCOMPARE(rgba, ref);
        // All channels hidden: black.
        std::vector<ChannelDisplay> off = s->display();
        for (auto& d : off) d.visible = false;
        s->setDisplay(off, ChannelCombine::Add);
        const QImage black = s->readRegion(s->overviewLevel(), QRect(0, 0, 64, 64));
        QCOMPARE(black.pixel(10, 10), qRgb(0, 0, 0));
        // Values under a point: the stored samples there, from the level asked
        // for; NaN outside the image.
        {
            std::vector<ChannelDisplay> on = s->displayDefaults();
            s->setDisplay(on, s->defaultCombine());
            const int lvl = s->overviewLevel();
            const LevelInfo& L = s->levels()[lvl];
            const int px = std::min(L.width, L.tileW) / 2, py = std::min(L.height, L.tileH) / 2;
            const QPointF at((px + 0.5) * L.downsample, (py + 0.5) * L.downsample);
            ChannelProbe probe;
            probe.setSlide(s.get());
            const QVector<double> v = probe.valuesAt(at, lvl);
            QCOMPARE(v.size(), int(ch.size()));
            for (int c = 0; c < int(ch.size()); ++c) {
                const QImage ct = s->decodeChannelTile(c, lvl, 0, 0);
                const uchar* row = ct.constScanLine(py);
                const double want = ct.format() == QImage::Format_Grayscale16 ? reinterpret_cast<const quint16*>(row)[px] : row[px];
                QCOMPARE(v[c], want);
            }
            for (double x : probe.valuesAt({-10, -10}, lvl)) QVERIFY(std::isnan(x));
            QSignalSpy got(&probe, &ChannelProbe::values);
            probe.request(at, lvl);
            QTRY_COMPARE(got.count(), 1);
            QCOMPARE(got.first().at(2).value<QVector<double>>(), v);
            probe.setSlide(nullptr);
        }
        // Histogram of the overview level: every sample in the data range.
        {
            const ChannelDisplay& d = s->displayDefaults()[0];
            const std::vector<quint32> h = s->channelHistogram(d.channel, d.min, d.max + 1, 64);
            QCOMPARE(int(h.size()), 64);
            const LevelInfo& L = s->levels()[s->overviewLevel()];
            const quint64 n = std::accumulate(h.begin(), h.end(), quint64(0));
            QVERIFY(n > 0 && n <= quint64(L.width) * L.height);
            if (ch[0].bits == 8) QCOMPARE(n, quint64(L.width) * L.height);  // 0-255 covers everything
        }
        // What the file says of each channel (Leica SCN: its filters).
        for (const ChannelInfo& c : ch) {
            QStringList props;
            for (const auto& [k, v] : c.properties) props << k + "=" + v;
            qInfo("%s: %s, %d of %d bits, color %s; %s", qPrintable(QFileInfo(path).fileName()), qPrintable(c.name), c.bitsStored, c.bits,
                  c.fileColor.isValid() ? qPrintable(c.fileColor.name()) : "none", qPrintable(props.join(", ")));
        }
        if (path.endsWith(".scn", Qt::CaseInsensitive)) QVERIFY(!ch[0].properties.empty());
        // A brightfield slide has no channels.
        if (const QString bf = qEnvironmentVariable("OPENSCOPE_TEST_SLIDE"); !bf.isEmpty()) {
            auto b = Slide::open(bf, &err);
            QVERIFY(b && !b->isFluorescence() && b->channels().empty());
        }
    }
}

// The view combines the channels on the GPU as wsireader does: its frame
// matches the library's composite of the same area (up to resampling), for
// the defaults, for Add with a few channels, and black with none shown.
void TestAnnotations::fluorescenceView() {
    const QStringList paths = fluorSlides();
    if (paths.isEmpty()) QSKIP("set OPENSCOPE_TEST_FLUOR");
    for (const QString& path : paths) {
        QString err;
        auto slide = Slide::open(path, &err);
        QVERIFY2(slide, qPrintable(err));
        Slide* s = slide.get();
        SlideView v;
        v.resize(640, 480);
        v.show();
        QVERIFY(QTest::qWaitForWindowExposed(&v));
        v.setSlide(std::move(slide));
        v.fitToWindow();
        // No closer than 1:1: magnified, the two resample too differently
        // (the GPU smoothly, the library's Lanczos in blocks) to compare.
        if (v.viewport().scale > 1) v.setViewport({v.viewport().cx, v.viewport().cy, 1.0});
        QCOMPARE(v.shownChannels(), int(s->channels().size()));

        // Mean difference per component over the slide's part of the window.
        // {difference, brightness}; {-1, -1} if it couldn't be measured.
        auto compare = [&](const char* what) -> std::pair<double, double> {
            for (int i = 0; i < 600 && !v.settled(); ++i) QTest::qWait(50);
            const QImage frame = v.grabFrame();
            if (frame.isNull() || !v.settled()) return {-1, -1};
            const double dpr = double(frame.width()) / v.width();
            const QRectF win = QRectF(v.toWindow({0, 0}), v.toWindow({s->size().width(), s->size().height()})).normalized();
            const QRect px = QRectF(win.topLeft() * dpr, win.bottomRight() * dpr).toAlignedRect().adjusted(3, 3, -3, -3).intersected(frame.rect());
            if (px.width() < 64 || px.height() < 64) return {-2, -2};  // too small at 1:1
            const QRectF src(v.toSlide(QPointF(px.left(), px.top()) / dpr), v.toSlide(QPointF(px.right() + 1, px.bottom() + 1) / dpr));
            const QImage ref = s->compositeRegion(src.normalized(), px.size());
            if (ref.isNull()) return {-1, -1};
            if (const QString dir = qEnvironmentVariable("OPENSCOPE_SHOT_DIR"); !dir.isEmpty()) {
                const QString base = QDir(dir).filePath(QFileInfo(path).completeBaseName() + "_" + QString(what).replace(' ', '_').replace(',', ""));
                frame.copy(px).save(base + "_gpu.png");
                ref.save(base + "_lib.png");
            }
            // Compared at 1/8 scale: the colors and windows, not how finely
            // each resamples (the view draws its own level, filtered on the
            // GPU; the library resamples with Lanczos from the finest).
            const QSize small = px.size() / 8;
            const QImage ga = frame.copy(px).scaled(small, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            const QImage gb = ref.scaled(small, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            double diff = 0, bright = 0;
            for (int y = 0; y < small.height(); ++y)
                for (int x = 0; x < small.width(); ++x) {
                    const QRgb a = ga.pixel(x, y), b = gb.pixel(x, y);
                    diff += std::abs(qRed(a) - qRed(b)) + std::abs(qGreen(a) - qGreen(b)) + std::abs(qBlue(a) - qBlue(b));
                    bright += qRed(b) + qGreen(b) + qBlue(b);
                }
            const double n = 3.0 * small.width() * small.height();
            qInfo("%s, %s: mean difference %.2f of mean %.1f", qPrintable(QFileInfo(path).fileName()), what, diff / n, bright / n);
            return std::pair<double, double>(diff / n, bright / n);
        };

        auto [d0, b0] = compare("defaults");
        if (d0 == -2) {
            qInfo("%s: under 64 px at 1:1, not compared", qPrintable(QFileInfo(path).fileName()));
            continue;
        }
        QVERIFY(d0 >= 0);
        QVERIFY(b0 > 5);   // something shows
        QVERIFY(d0 < 6);   // ... as the library renders it

        // Add, three channels, one recolored.
        std::vector<ChannelDisplay> d = s->display();
        for (size_t i = 0; i < d.size(); ++i) d[i].visible = i < 3;
        d[0].color = QColor(255, 128, 0);
        s->setDisplay(d, ChannelCombine::Add);
        v.channelsChanged();
        QCOMPARE(v.shownChannels(), 3);
        auto [d1, b1] = compare("three, added");
        QVERIFY(d1 >= 0 && b1 > 1);
        QVERIFY(d1 < 6);

        // None: black.
        for (auto& e : d) e.visible = false;
        s->setDisplay(d, ChannelCombine::Add);
        v.channelsChanged();
        auto [d2, b2] = compare("none");
        QVERIFY(d2 >= 0);
        QCOMPARE(b2, 0.0);
        QVERIFY(d2 < 0.5);
    }
}

// The Channels panel: rows per channel, All / None / Reset, the warning past
// kWarnChannels, and settings remembered per slide when not the defaults.
// A fluorescence slide's Gallery card shows its channels as last shown (the
// saved settings), not wsireader's defaults; the open slide's card takes the
// navigator's picture as channels change.
void TestAnnotations::galleryChannelThumbnails() {
    const QStringList paths = fluorSlides();
    if (paths.isEmpty()) QSKIP("set OPENSCOPE_TEST_FLUOR");
    TestSettings settings;
    QSettings().remove("channels/displays");
    auto cleanup = qScopeGuard([] { QSettings().remove("channels/displays"); });
    const QString path = paths.first();
    QString err;
    auto s = Slide::open(path, &err);
    QVERIFY2(s, qPrintable(err));
    // Saved: only the first channel, in pure red.
    std::vector<ChannelDisplay> d = s->displayDefaults();
    for (ChannelDisplay& c : d) c.visible = c.channel == d[0].channel;
    d[0].color = Qt::red;
    s->setDisplay(d, ChannelCombine::Add);
    channelsettings::save(autosave::slideKey(path), *s);

    SlideGallery gallery;
    gallery.addSlides({path});
    auto* list = gallery.findChild<QAbstractItemView*>();
    QVERIFY(list);
    const int thumbRole = Qt::UserRole + 2;  // SlideGallery's ThumbRole
    auto thumb = [&] { return list->model()->rowCount() ? list->model()->index(0, 0).data(thumbRole).value<QImage>() : QImage(); };
    QTRY_VERIFY_WITH_TIMEOUT(!thumb().isNull(), 30000);
    // Red only: no green or blue anywhere, and some red.
    const QImage card = thumb().convertToFormat(QImage::Format_RGB32);
    int red = 0;
    bool other = false;
    for (int y = 0; y < card.height(); ++y)
        for (int x = 0; x < card.width(); ++x) {
            const QRgb px = card.pixel(x, y);
            other |= qGreen(px) > 0 || qBlue(px) > 0;
            red += qRed(px) > 32;
        }
    QVERIFY(!other);
    QVERIFY(red > 0);
    // The same as the composite under those settings.
    QCOMPARE(card.size(), s->compositeImage(card.width() > card.height() ? card.width() : card.height()).size());

    // The open slide's card follows its channels as they're shown.
    QImage blue(card.size(), QImage::Format_RGB32);
    blue.fill(Qt::blue);
    gallery.setThumbnail(path, blue);
    QCOMPARE(thumb(), blue);
    gallery.setThumbnail(QStringLiteral("C:/not/in/the/gallery.svs"), blue);  // ignored
}

// The slide on screen gives its Gallery card without being opened again;
// any other slide is opened for its card.
void TestAnnotations::galleryUsesOpenSlide() {
    const QString path = qEnvironmentVariable("OPENSCOPE_TEST_SLIDE");
    if (path.isEmpty()) QSKIP("set OPENSCOPE_TEST_SLIDE");
    QString err;
    std::shared_ptr<Slide> shown = Slide::open(path, &err);
    QVERIFY2(shown, qPrintable(err));
    const int thumbRole = Qt::UserRole + 2;  // SlideGallery's ThumbRole
    auto cardOf = [&](SlideGallery& g) {
        auto* list = g.findChild<QAbstractItemView*>();
        return list && list->model()->rowCount() ? list->model()->index(0, 0).data(thumbRole).value<QImage>() : QImage();
    };

    const int before = Slide::openCount();
    SlideGallery gallery;
    QCOMPARE(gallery.addSlides({path}, shown), 1);
    QTRY_VERIFY_WITH_TIMEOUT(!cardOf(gallery).isNull(), 30000);
    QCOMPARE(Slide::openCount(), before);

    // Without one, the card's slide is opened for it, once.
    SlideGallery other;
    QCOMPARE(other.addSlides({path}, std::shared_ptr<const Slide>()), 1);
    QTRY_VERIFY_WITH_TIMEOUT(!cardOf(other).isNull(), 30000);
    QCOMPARE(Slide::openCount(), before + 1);
    QCOMPARE(cardOf(other).size(), cardOf(gallery).size());
}

// File > Open, the recent slides, a drop: the slide opens off the GUI
// thread, and only the latest open is shown.
// A shown slide's levels are indexed in the background: on a DICOM slide
// without offset tables (OPENSCOPE_TEST_DICOM), a full-resolution tile then
// reads without the walk. Any other slide is done at once.
void TestAnnotations::indexInBackground() {
    const QString path = qEnvironmentVariable("OPENSCOPE_TEST_SLIDE");
    if (path.isEmpty()) QSKIP("set OPENSCOPE_TEST_SLIDE");
    TestSettings settings;
    MainWindow w;
    w.setAutosave(false);
    QVERIFY(w.openSlideNow(path));
    QTRY_VERIFY_WITH_TIMEOUT(w.view()->slide()->levelsIndexed(), 30000);

    QVERIFY(!w.view()->slide()->needsIndexing());  // not DICOM: nothing to do
    QVERIFY(!w.view()->slide()->indexFailed());

    const QString dicom = qEnvironmentVariable("OPENSCOPE_TEST_DICOM");
    if (dicom.isEmpty()) QSKIP("set OPENSCOPE_TEST_DICOM for a DICOM slide");
    // Only this process's memory cache, which starts empty: not the user's
    // disk cache, which may have this slide already.
    QCOMPARE(wr_dicom_index_cache_dir_set(""), WR_OK);
    {
        QString err;
        const std::unique_ptr<Slide> d = Slide::open(dicom, &err);
        QVERIFY2(d, qPrintable(err));
        QVERIFY(d->needsIndexing());
        // A flag already set stops it before it reads anything.
        std::atomic<int32_t> stop{1};
        QVERIFY(!d->indexLevels(&stop));
        QVERIFY(d->needsIndexing());
        // Set while it runs: it stops within milliseconds.
        stop = 0;
        bool finished = true;
        QElapsedTimer since;
        std::thread walk([&] { finished = d->indexLevels(&stop); });
        QTest::qWait(20);
        since.start();
        stop = 1;
        walk.join();
        QVERIFY2(!finished, "indexed the whole slide in 20 ms: not a slide without offset tables?");
        QVERIFY2(since.elapsed() < 100, qPrintable(QStringLiteral("stopped after %1 ms").arg(since.elapsed())));
        QVERIFY(d->needsIndexing());
        QVERIFY(!d->levelsIndexed());
    }
    QVERIFY(w.openSlideNow(dicom));
    const Slide* s = w.view()->slide();
    QTRY_VERIFY_WITH_TIMEOUT(s->levelsIndexed(), 60000);
    QVERIFY(!s->needsIndexing());
    QVERIFY(!s->indexFailed());
    QElapsedTimer t;
    t.start();
    QString err;
    QVERIFY2(!s->decodeTile(0, 0, 0, &err).isNull(), qPrintable(err));
    QVERIFY2(t.elapsed() < 100, qPrintable(QStringLiteral("%1 ms").arg(t.elapsed())));
}

// The disk cache of DICOM frame indexes, in a per-user folder moved to a
// temporary one here so the user's cache is never touched.
void TestAnnotations::indexCacheOnDisk() {
#ifdef Q_OS_WIN
    const char* home = "LOCALAPPDATA";
#elif defined(Q_OS_MACOS)
    const char* home = "HOME";
#else
    const char* home = "XDG_CACHE_HOME";
#endif
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QByteArray saved = qgetenv(home);
    const bool had = qEnvironmentVariableIsSet(home);
    qputenv(home, QDir::toNativeSeparators(tmp.path()).toUtf8());
    const auto restore = qScopeGuard([&] {
        Slide::setIndexCacheOnDisk(false);
        if (had) qputenv(home, saved);
        else qunsetenv(home);
    });
    const QString folder = Slide::indexCacheFolder();
    QVERIFY2(folder.startsWith(QDir::cleanPath(tmp.path()), Qt::CaseInsensitive), qPrintable(folder));
    QVERIFY(folder.endsWith(QStringLiteral("wsireader/dicom-index")));

    QVERIFY(Slide::setIndexCacheOnDisk(true));
    QVERIFY(QFileInfo(folder).isDir());
    Slide::clearIndexCache();  // this process's memory cache too, so the slide is walked
    QCOMPARE(Slide::indexCacheBytes(), 0);

    const QString dicom = qEnvironmentVariable("OPENSCOPE_TEST_DICOM");
    if (dicom.isEmpty()) QSKIP("set OPENSCOPE_TEST_DICOM for a DICOM slide");
    {
        QString err;
        const std::unique_ptr<Slide> d = Slide::open(dicom, &err);
        QVERIFY2(d, qPrintable(err));
        QVERIFY(d->needsIndexing());
        QVERIFY(d->indexLevels());
    }
    QVERIFY(Slide::indexCacheBytes() > 0);
    Slide::clearIndexCache();
    QCOMPARE(Slide::indexCacheBytes(), 0);

    // Clear also empties the folder with the disk cache off, and leaves it off.
    QVERIFY(Slide::setIndexCacheOnDisk(true));
    {
        QString err;
        const std::unique_ptr<Slide> d = Slide::open(dicom, &err);
        QVERIFY2(d, qPrintable(err));
        QVERIFY(d->needsIndexing());  // cleared from memory too
        QVERIFY(d->indexLevels());
    }
    QVERIFY(Slide::setIndexCacheOnDisk(false));
    QVERIFY(Slide::indexCacheBytes() > 0);
    Slide::clearIndexCache();
    QCOMPARE(Slide::indexCacheBytes(), 0);
    {
        QString err;
        const std::unique_ptr<Slide> d = Slide::open(dicom, &err);
        QVERIFY2(d, qPrintable(err));
        QVERIFY(d->indexLevels());
    }
    QCOMPARE(Slide::indexCacheBytes(), 0);  // still off: nothing written
}

// A Gallery slide that needs indexing is indexed in the background while
// another is shown, and opens ready afterward (from wsireader's memory
// cache here: the disk cache stays off in tests).
void TestAnnotations::galleryPreIndex() {
    const QString path = qEnvironmentVariable("OPENSCOPE_TEST_SLIDE");
    const QString dicom = qEnvironmentVariable("OPENSCOPE_TEST_DICOM");
    if (path.isEmpty() || dicom.isEmpty()) QSKIP("set OPENSCOPE_TEST_SLIDE and OPENSCOPE_TEST_DICOM");
    QCOMPARE(wr_dicom_index_cache_dir_set(""), WR_OK);
    // Empty this process's memory cache, so the slide needs indexing again.
    QCOMPARE(wr_dicom_index_cache_memory_set(0), WR_OK);
    QCOMPARE(wr_dicom_index_cache_memory_set(-1), WR_OK);
    TestSettings settings;
    MainWindow w;
    w.setAutosave(false);
    QVERIFY(w.openSlideNow(path));
    SlideGallery* g = w.gallery();
    g->addSlides({dicom});
    // Its card finds it needs indexing; the job then indexes it.
    QTRY_VERIFY_WITH_TIMEOUT(g->indexState(dicom) == SlideGallery::IndexDone, 60000);
    QVERIFY(g->slidesToIndex().isEmpty());
    QString err;
    const std::unique_ptr<Slide> again = Slide::open(dicom, &err);
    QVERIFY2(again, qPrintable(err));
    QVERIFY(!again->needsIndexing());  // kept after the job closed it

    // Shown, it needs nothing more, and closing its card is clean.
    QVERIFY(w.openSlideNow(dicom));
    QVERIFY(QThreadPool::globalInstance()->waitForDone(30000));
    QTest::qWait(50);
    QCOMPARE(g->indexState(dicom), SlideGallery::IndexDone);
    emit g->closeRequested(dicom);
    QTest::qWait(50);
    QVERIFY(!g->contains(dicom));
}

void TestAnnotations::openInBackground() {
    const QString path = qEnvironmentVariable("OPENSCOPE_TEST_SLIDE");
    if (path.isEmpty()) QSKIP("set OPENSCOPE_TEST_SLIDE");
    TestSettings settings;
    MainWindow w;
    w.setAutosave(false);

    // Returns at once; the slide comes with the event loop.
    w.openSlide(path);
    QVERIFY(!w.view()->slide());
    QTRY_VERIFY_WITH_TIMEOUT(w.view()->slide(), 30000);
    QCOMPARE(QFileInfo(w.view()->slide()->path()), QFileInfo(path));

    // An open that's overtaken isn't shown: here, by an immediate one.
    const int opens = Slide::openCount();
    w.openSlide(path);
    QVERIFY(w.openSlideNow(path));
    const Slide* shown = w.view()->slide();
    QVERIFY(QThreadPool::globalInstance()->waitForDone(30000));  // the background one has finished
    QTest::qWait(50);                                             // and its result been delivered
    QCOMPARE(Slide::openCount(), opens + 2);
    QCOMPARE(w.view()->slide(), shown);
}

// File > Convert Slide: the Extract Region dialog for the whole slide, with
// no region to set and no flat images. The toolbar's tool then replaces it
// with the region one.
void TestAnnotations::convertSlide() {
    const QString path = qEnvironmentVariable("OPENSCOPE_TEST_SLIDE");
    if (path.isEmpty()) QSKIP("set OPENSCOPE_TEST_SLIDE");
    if (extract::toolPath().isEmpty()) QSKIP("no wsitools.exe beside the tests");
    TestSettings settings;
    QSettings().remove("extract");
    MainWindow w;
    w.setAutosave(false);
    QVERIFY(w.openSlideNow(path));
    QAction* convert = nullptr;
    for (QAction* a : w.findChildren<QAction*>()) {
        QVERIFY(a->text() != QStringLiteral("&Extract Region"));  // not in the File menu any more
        if (a->text() == QStringLiteral("Con&vert Slide…")) convert = a;
    }
    QVERIFY(convert);

    convert->trigger();
    QPointer<ExtractDialog> d = w.findChild<ExtractDialog*>();
    QVERIFY(d);
    QCOMPARE(d->mode(), ExtractDialog::Mode::WholeSlide);
    QVERIFY(d->windowTitle().startsWith("Convert Slide"));
    for (QGroupBox* g : d->findChildren<QGroupBox*>())
        if (g->title().startsWith("Region")) QVERIFY(!g->isVisibleTo(d));
    QPushButton* extractBtn = nullptr;
    for (QPushButton* b : d->findChildren<QPushButton*>())
        if (b->text() == "Convert") extractBtn = b;
    QVERIFY(extractBtn);
    QTRY_VERIFY_WITH_TIMEOUT(extractBtn->isEnabled(), 30000);
    for (QComboBox* c : d->findChildren<QComboBox*>()) QCOMPARE(c->findData("flat-jpeg"), -1);
    {
        // Lossless is every level copied: estimated by the plain convert's
        // dry run (about the slide's own size, not a re-encoded pyramid's).
        QCheckBox* lossless = nullptr;
        for (QCheckBox* b : d->findChildren<QCheckBox*>())
            if (b->text().contains("lossless")) lossless = b;
        QVERIFY(lossless && lossless->isEnabled() && lossless->isChecked());
        QVERIFY(lossless->toolTip().contains("every level"));
        QLabel* estimate = nullptr;
        for (QLabel* l : d->findChildren<QLabel*>())
            if (l->toolTip().contains("dry run")) estimate = l;
        QVERIFY(estimate);
        QTRY_VERIFY_WITH_TIMEOUT(estimate->text().contains("MiB") || estimate->text().contains("GiB"), 30000);
        const double mib = QLocale().toDouble(estimate->text().section(' ', 0, 0));
        const double own = QFileInfo(path).size() / 1048576.0;
        if (estimate->text().contains("MiB")) QVERIFY2(mib < own * 1.2, qPrintable(estimate->text()));
    }
    // A region it's asked for is ignored: all of it, always.
    d->setRegion(QRect(100, 100, 10, 10));
    QLabel* out = nullptr;
    const QSize size = w.view()->slide()->size().toSize();
    for (QLabel* l : d->findChildren<QLabel*>())
        if (l->text().startsWith(QLocale().toString(size.width()) + " × ")) out = l;
    QVERIFY2(out, "the output size is the whole slide's");
    if (qEnvironmentVariableIsSet("EXTRACT_DIALOG_SNAP")) {
        QTest::qWait(3000);  // the estimate
        QVERIFY(d->grab().save(QString(qEnvironmentVariable("EXTRACT_DIALOG_SNAP")).replace(".png", "-convert.png")));
    }

    // The Extract Region tool: the region dialog replaces the waiting one.
    emit w.tool()->extractRegionDrawn(QRectF(1000, 1000, 500, 400));
    QTRY_VERIFY(d.isNull());
    auto* r = w.findChild<ExtractDialog*>();
    QVERIFY(r);
    QCOMPARE(r->mode(), ExtractDialog::Mode::Region);

    // Written, with the time it took and the steps in Details; Open When
    // Done off: the slide on screen stays, and Open shows the new one (the
    // dialog goes with the slide it was for).
    QTemporaryDir dir;
    const auto runIn = [&](ExtractDialog* dlg, const QString& file, bool open) -> bool {
        auto* output = dlg->findChild<QLineEdit*>("output");
        auto* openWhenDone = dlg->findChild<QCheckBox*>("openWhenDone");
        QPushButton* go = nullptr;
        for (QPushButton* b : dlg->findChildren<QPushButton*>())
            if (b->text() == "Extract") go = b;
        if (!output || !openWhenDone || !go) return false;
        if (!QTest::qWaitFor([&] { return go->isEnabled(); }, 30000)) return false;
        openWhenDone->setChecked(open);
        output->setText(QDir::toNativeSeparators(file));
        go->click();
        return true;
    };
    QVERIFY(r->findChild<QCheckBox*>("openWhenDone")->isChecked());  // the default
    const QString first = dir.filePath("first.svs");
    QVERIFY(runIn(r, first, false));
    auto* openBtn = r->findChild<QPushButton*>("open");
    QTRY_VERIFY_WITH_TIMEOUT(openBtn->isVisible(), 60000);
    const QString status = r->findChild<QLabel*>("status")->text();
    QVERIFY2(status.startsWith("Wrote ") && status.contains(") in "), qPrintable(status));
    const QString log = r->findChild<QPlainTextEdit*>("log")->toPlainText();
    QVERIFY2(log.contains("wsitools convert") && log.contains("Done in "), qPrintable(log));
    QCOMPARE(w.view()->slide()->path(), path);
    QVERIFY(!w.gallery()->contains(first));
    QVERIFY(!QSettings().value("extract/openWhenDone").toBool());
    if (qEnvironmentVariableIsSet("EXTRACT_DIALOG_SNAP")) {
        for (QToolButton* b : r->findChildren<QToolButton*>())
            if (b->text() == "Details") b->setChecked(true);
        QTest::qWait(300);
        QVERIFY(r->grab().save(QString(qEnvironmentVariable("EXTRACT_DIALOG_SNAP")).replace(".png", "-done.png")));
    }
    QVERIFY(openBtn->isEnabled());
    QPointer<ExtractDialog> rp = r;
    openBtn->click();
    QTRY_COMPARE_WITH_TIMEOUT(QFileInfo(w.view()->slide()->path()).absoluteFilePath(), QFileInfo(first).absoluteFilePath(), 30000);
    // The dialog stays, until it's closed: without its outline on this
    // slide, or its annotations; both come back with its slide.
    QTest::qWait(200);
    QVERIFY(!rp.isNull());
    QVERIFY(w.tool()->extractOutline().isEmpty());
    QCheckBox* withShapes = nullptr;
    for (QCheckBox* b : r->findChildren<QCheckBox*>())
        if (b->text().startsWith("Annotations")) withShapes = b;
    QVERIFY(withShapes && withShapes->text().contains("only while"));
    QVERIFY(w.openSlideNow(path));
    QVERIFY(!rp.isNull());
    QCOMPARE(w.tool()->extractOutline(), QRectF(1000, 1000, 500, 400));
    QVERIFY(!withShapes->text().contains("only while"));

    // On: shown once it's written. The tool on another slide replaces the
    // dialog waiting for this one.
    QVERIFY(w.openSlideNow(first));
    emit w.tool()->extractRegionDrawn(QRectF(10, 10, 200, 100));
    QTRY_VERIFY(rp.isNull());
    QPointer<ExtractDialog> r2 = w.findChild<ExtractDialog*>();
    QVERIFY(r2);
    QVERIFY(!r2->findChild<QCheckBox*>("openWhenDone")->isChecked());  // as it was left
    const QString second = dir.filePath("second.svs");
    QVERIFY(runIn(r2, second, true));
    QTRY_COMPARE_WITH_TIMEOUT(QFileInfo(w.view()->slide()->path()).absoluteFilePath(), QFileInfo(second).absoluteFilePath(), 60000);
    QVERIFY(w.gallery()->contains(second));
    QVERIFY(QSettings().value("extract/openWhenDone").toBool());
    QVERIFY(!r2.isNull());
    // A flat PNG opens too, as a one-level slide.
    QComboBox* fmt = nullptr;
    for (QComboBox* c : r2->findChildren<QComboBox*>())
        if (c->findData("flat-png") >= 0) fmt = c;
    QVERIFY(fmt);
    fmt->setCurrentIndex(fmt->findData("flat-png"));
    QVERIFY(r2->findChild<QCheckBox*>("openWhenDone")->isEnabled());
    const QString picture = dir.filePath("picture.png");
    QVERIFY(runIn(r2, picture, true));
    QTRY_COMPARE_WITH_TIMEOUT(QFileInfo(w.view()->slide()->path()).absoluteFilePath(), QFileInfo(picture).absoluteFilePath(), 60000);
    QVERIFY(w.view()->slide()->isPlainImage());
    QCOMPARE(w.view()->slide()->size(), QSizeF(200, 100));
    QVERIFY(!r2.isNull());
    r2->close();

    // Closed while its wsitools queries run: no crash, no stray process.
    QTRY_VERIFY(!w.findChild<ExtractDialog*>());
    convert->trigger();
    auto* c = w.findChild<ExtractDialog*>();
    QVERIFY(c);
    if (qEnvironmentVariableIsSet("EXTRACT_DIALOG_SNAP")) {
        // Under way: how far, the time so far and what's left. Canceled.
        QPointer<ExtractDialog> small = c;
        QVERIFY(w.openSlideNow(path));  // the big one again
        convert->trigger();             // replaces the small one's dialog
        QTRY_VERIFY(small.isNull());
        c = w.findChild<ExtractDialog*>();
        QPushButton *go = nullptr, *cancel = nullptr;
        for (QPushButton* b : c->findChildren<QPushButton*>()) {
            if (b->text() == "Convert") go = b;
            if (b->text() == "Cancel") cancel = b;
        }
        QTRY_VERIFY_WITH_TIMEOUT(go->isEnabled(), 30000);
        QComboBox* format = nullptr;
        for (QComboBox* cb : c->findChildren<QComboBox*>())
            if (cb->findData("tiff") >= 0) format = cb;
        format->setCurrentIndex(format->findData("tiff"));
        c->findChild<QLineEdit*>("output")->setText(QDir::toNativeSeparators(dir.filePath("whole.tif")));
        go->click();
        auto* st = c->findChild<QLabel*>("status");
        QTRY_VERIFY_WITH_TIMEOUT(st->text().contains("left"), 60000);
        QVERIFY(c->grab().save(QString(qEnvironmentVariable("EXTRACT_DIALOG_SNAP")).replace(".png", "-running.png")));
        cancel->click();
        QTRY_VERIFY_WITH_TIMEOUT(st->text().startsWith("Canceled"), 60000);
    }
    c->close();
}

void TestAnnotations::channelsPanel() {
    const QStringList paths = fluorSlides();
    if (paths.isEmpty()) QSKIP("set OPENSCOPE_TEST_FLUOR");
    TestSettings settings;
    QSettings().remove("channels/displays");
    auto cleanup = qScopeGuard([] { QSettings().remove("channels/displays"); });
    for (const QString& path : paths) {
        QString err;
        auto s = Slide::open(path, &err);
        QVERIFY2(s, qPrintable(err));
        const int n = int(s->channels().size());
        ChannelsPanel panel;
        QSignalSpy changed(&panel, &ChannelsPanel::displayChanged);
        panel.setSlide(s.get());
        panel.show();
        for (int i = 0; i < n; ++i) QVERIFY(panel.findChild<QWidget*>(QStringLiteral("channel%1").arg(i)));
        auto* warning = panel.findChild<QLabel*>("warning");
        QCOMPARE(warning->isVisible(), n > ChannelsPanel::kWarnChannels);

        child<QPushButton>(panel, "allOff")->click();
        QCOMPARE(changed.count(), 1);
        for (const auto& d : s->display()) QVERIFY(!d.visible);
        QVERIFY(!warning->isVisible());
        // One channel back on, from its own eye.
        auto* first = panel.findChild<QWidget*>("channel0")->findChild<QToolButton*>("visible");
        QVERIFY(first);
        QVERIFY(!first->property("shown").toBool());
        first->click();
        QVERIFY(first->property("shown").toBool());
        QVERIFY(s->display()[0].visible);
        QVERIFY(!s->display()[1].visible);

        // Remembered for the slide, and restored onto a fresh open.
        const QString key = QStringLiteral("test-%1").arg(QFileInfo(path).fileName());
        channelsettings::save(key, *s);
        auto again = Slide::open(path, &err);
        QVERIFY(again);
        channelsettings::restore(key, *again);
        QCOMPARE(again->display(), s->display());

        child<QPushButton>(panel, "allOn")->click();
        for (const auto& d : s->display()) QVERIFY(d.visible);
        child<QPushButton>(panel, "reset")->click();
        QCOMPARE(s->display(), s->displayDefaults());
        // The defaults aren't stored.
        channelsettings::save(key, *s);
        QVERIFY(!QSettings().value("channels/displays").toMap().contains(key));

        // Histograms arrive for every row; start and end can be typed.
        QSignalSpy hist(&panel, &ChannelsPanel::histogramsReady);
        panel.setSlide(s.get());
        QTRY_COMPARE_WITH_TIMEOUT(hist.count(), 1, 20000);
        auto* row0 = panel.findChild<QWidget*>("channel0");
        auto* startBox = row0->findChild<QSpinBox*>("start");
        auto* endBox = row0->findChild<QSpinBox*>("end");
        QVERIFY(startBox && endBox);
        startBox->setValue(3);
        QCOMPARE(s->display()[0].start, 3.0);
        endBox->setValue(2);  // below the start: the start follows
        QCOMPARE(s->display()[0].end, 2.0);
        QCOMPARE(s->display()[0].start, 2.0);
        QCOMPARE(startBox->value(), 2);
        // Values under the pointer, per row.
        QVector<double> vals(n, std::numeric_limits<double>::quiet_NaN());
        vals[0] = 1234;
        panel.setPointerValues(vals);
        QCOMPARE(row0->findChild<QLabel*>("pointerValue")->text(), QStringLiteral("1234"));

        // A brightfield slide: nothing to show.
        panel.setSlide(nullptr);
        QVERIFY(panel.findChild<QLabel*>("noChannels")->isVisible());
    }
}

// Visibility is an eye in front of a layer's name: clicking it hides and
// shows the layer, and a double-click there doesn't start a rename.
// The memory a GPU works from: an integrated GPU's carve-out, not the
// shared memory the OS adds to its budget; the budget otherwise.
void TestAnnotations::gpuMemoryCap() {
    constexpr quint64 GB = 1ull << 30, MB = 1ull << 20;
    GpuMemoryInfo ryzen{17 * GB, 0, 3 * GB, true};  // a Ryzen 5700U's: 3 GB carve-out
    QCOMPARE(ryzen.working(), 3 * GB);
    GpuMemoryInfo intel{16 * GB, 0, 128 * MB, true};  // no real carve-out
    QCOMPARE(intel.working(), 16 * GB);
    GpuMemoryInfo discrete{7 * GB, 0, 8 * GB, false};  // the OS's budget of its VRAM
    QCOMPARE(discrete.working(), 7 * GB);
    // The view holds the preference under it (D3D only; 0 elsewhere).
    SlideView view;
    view.resize(320, 240);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.setGpuBudget(64 * GB);
    QCOMPARE(view.gpuPreference(), 64 * GB);
#ifdef Q_OS_WIN
    if (view.adapterInfo().startsWith(QLatin1String("D3D"))) QVERIFY(view.gpuCap() > 0);
#endif
    if (view.gpuCap()) {
        QVERIFY(view.gpuCap() < 64 * GB);
        QCOMPARE(view.gpuBudget(), view.gpuCap());
    }
    view.setGpuBudget(256 * MB);  // under the cap: as set
    QCOMPARE(view.gpuBudget(), 256 * MB);
}

void TestAnnotations::visibilityEyes() {
    AnnotationModel m;
    Layer l;
    l.name = "Tumor";
    const LayerId uid = m.addLayer(l);
    LayersPanel panel(&m);
    panel.resize(300, 200);
    panel.show();
    QVERIFY(QTest::qWaitForWindowExposed(&panel));
    auto* tree = panel.findChild<QTreeWidget*>();
    QVERIFY(tree);
    QTreeWidgetItem* row = nullptr;
    for (int i = 0; i < tree->topLevelItemCount(); ++i)
        if (tree->topLevelItem(i)->text(0) == QLatin1String("Tumor")) row = tree->topLevelItem(i);
    QVERIFY(row);
    const QRect cell = tree->visualItemRect(row);
    // The eye sits where the checkbox was: the cell's first icon.
    const QPoint eye(cell.left() + 4 + tree->iconSize().height() / 2 + 2, cell.center().y());
    QVERIFY(m.layer(uid)->visible);
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, eye);
    QTRY_VERIFY(!m.layer(uid)->visible);
    QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 200);
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, eye);
    QTRY_VERIFY(m.layer(uid)->visible);
    // A real double-click: press, release, double-click, release.
    auto doubleClick = [tree](QPoint at) {
        QTest::mousePress(tree->viewport(), Qt::LeftButton, {}, at);
        QTest::mouseRelease(tree->viewport(), Qt::LeftButton, {}, at);
        QTest::mouseDClick(tree->viewport(), Qt::LeftButton, {}, at);
        QTest::mouseRelease(tree->viewport(), Qt::LeftButton, {}, at);
    };
    // A rename would open a line edit over the row.
    auto editing = [tree] {
        for (QLineEdit* e : tree->viewport()->findChildren<QLineEdit*>())
            if (e->isVisible()) return true;
        return false;
    };
    QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 200);
    doubleClick(eye);  // toggles twice, as a checkbox does
    QTest::qWait(100);
    QVERIFY(m.layer(uid)->visible);
    QVERIFY(!editing());
    // On the name, a double-click still renames.
    QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 200);
    doubleClick(QPoint(cell.left() + 80, cell.center().y()));
    QTRY_VERIFY(editing());
}

// ---- Extract Region (issue #9) ------------------------------------------------

void TestAnnotations::extractArguments() {
    extract::Job j;
    j.input = "C:/s/a.svs";
    j.output = "C:/s/a_001.tif";
    j.rect = QRect(10000, 10000, 5000, 4000);
    j.container = "tiff";
    j.codec = "jpeg";
    j.quality = 70;
    j.factor = 2;
    j.tileSize = 512;
    QStringList a = extract::arguments(j);
    QCOMPARE(a.mid(0, 5), (QStringList{"--progress", "json", "--error-format", "json", "--cancel-on-stdin"}));
    QVERIFY(a.join(' ').contains("convert --to tiff --rect 10000,10000,5000,4000 --factor 2 --codec jpeg --quality 70 --tile-size 512"));
    QCOMPARE(a.mid(a.size() - 3), (QStringList{"-o", QDir::toNativeSeparators("C:/s/a_001.tif"), QDir::toNativeSeparators("C:/s/a.svs")}));
    QVERIFY(!a.contains("--lossless") && !a.contains("--drop-associated") && !a.contains("--force"));
    // Lossless copies tiles: no codec, quality, tile size or factor.
    j.factor = 1;
    j.lossless = true;
    j.dropAssociated = QStringList{"label", "overview"};
    j.force = true;
    a = extract::arguments(j);
    QVERIFY(a.contains("--lossless") && a.contains("--force"));
    QVERIFY(a.join(' ').contains("--drop-associated label,overview"));
    QVERIFY(!a.contains("--icc") && !a.contains("--description"));
    j.icc = "embed";  // wsitools' default: not passed
    QVERIFY(!extract::arguments(j).contains("--icc"));
    j.icc = "ignore";
    j.description = "Tumor margin";
    a = extract::arguments(j);
    QVERIFY(a.join(' ').contains("--icc ignore") && a.join(' ').contains("--description Tumor margin"));
    QCOMPARE(a.indexOf("Tumor margin"), a.indexOf("--description") + 1);  // one argument
    {
        // Convert Slide, lossless: a plain convert, every level copied (no
        // --rect, no --lossless, no codec); re-encoded, the whole slide's
        // rectangle as before.
        extract::Job w = j;
        w.wholeSlide = true;
        w.rect = QRect(0, 0, 78000, 30462);
        w.container = "svs";
        w.codec = "jpeg";
        QStringList wa = extract::arguments(w);
        QVERIFY2(!wa.contains("--rect") && !wa.contains("--lossless") && !wa.contains("--codec"), qPrintable(wa.join(' ')));
        QVERIFY(wa.join(' ').contains("convert --to svs --drop-associated label,overview"));
        QVERIFY(extract::hasDryRun(w));
        w.container = "ife";
        QVERIFY(!extract::hasDryRun(w));
        w.container = "svs";
        w.lossless = false;
        w.factor = 2;
        wa = extract::arguments(w);
        QVERIFY(wa.join(' ').contains("--rect 0,0,78000,30462 --factor 2 --codec jpeg"));
    }
    // Tile sizes TIFF can hold: multiples of 16.
    QVERIFY(extract::tileFits("svs", QSize(256, 256)) && extract::tileFits("tiff", QSize(1024, 1360)));
    QVERIFY(!extract::tileFits("svs", QSize(340, 256)) && !extract::tileFits("bif", QSize(340, 256)));
    QVERIFY(extract::tileFits("dicom", QSize(340, 256)) && extract::tileFits("svs", QSize()));
    // The dry run: no progress or cancel, forced, --dry-run --json before -o.
    const QStringList dry = extract::dryRunArguments(j);
    QVERIFY(!dry.contains("--progress") && !dry.contains("--cancel-on-stdin"));
    QVERIFY(dry.contains("--force") && dry.contains("--dry-run") && dry.contains("--json"));
    QCOMPARE(dry.mid(dry.size() - 5), (QStringList{"--dry-run", "--json", "-o", QDir::toNativeSeparators("C:/s/a_001.tif"),
                                                    QDir::toNativeSeparators("C:/s/a.svs")}));
    QVERIFY(extract::hasDryRun(j));
    // A flat image goes through region, scaled, with the JPEG quality.
    extract::Job f;
    f.input = "C:/s/a.svs";
    f.output = "C:/s/a_001.jpg";
    f.rect = QRect(100, 200, 3000, 2000);
    f.factor = 4;
    f.container = "flat-jpeg";
    f.quality = 80;
    f.icc = "apply";
    f.description = "not for images";
    f.dropAssociated = QStringList{"label"};
    a = extract::arguments(f);
    QVERIFY2(a.join(' ').contains("region --rect 100,200,3000,2000 --scale 0.25 --quality 80 --icc apply"), qPrintable(a.join(' ')));
    QVERIFY(!a.contains("--description") && !a.contains("--drop-associated") && !a.contains("--to"));
    f.factor = 1;
    f.container = "flat-png";
    a = extract::arguments(f);
    QVERIFY(a.join(' ').contains("--scale 1 ") && !a.contains("--quality"));
    QVERIFY(!extract::hasDryRun(f));
    QCOMPARE(extract::containerSuffix("flat-png"), QString(".png"));
    QCOMPARE(extract::outputSize(QSize(2001, 1001), 2, true), QSize(1001, 501));  // as region rounds
    QCOMPARE(extract::outputSize(QSize(2001, 1001), 2), QSize(1000, 500));        // as convert does
    // No dry run into DZI or SZI, nor into IFE unless it copies the tiles.
    extract::Job d;
    d.container = "dzi";
    QVERIFY(!extract::hasDryRun(d));
    d.container = "ife";
    QVERIFY(!extract::hasDryRun(d));
    d.lossless = true;
    QVERIFY(extract::hasDryRun(d));
    QVERIFY(extract::descriptionFits("svs", "Tumor, 20x"));
    QVERIFY(!extract::descriptionFits("svs", QString::fromUtf8("Tumör")));
    QVERIFY(extract::descriptionFits("ome-tiff", QString::fromUtf8("Tumör")));
    QVERIFY(!a.contains("--codec") && !a.contains("--quality") && !a.contains("--tile-size") && !a.contains("--factor"));

    // The tile grid a lossless crop snaps to (as `crop --dry-run` reports
    // for CMU-2: 10000,10000,5000x4000 -> 9984,9984,5120x4096), within the slide.
    QCOMPARE(extract::snapToTiles(QRect(10000, 10000, 5000, 4000), QSize(256, 256), QSize(78000, 30462)), QRect(9984, 9984, 5120, 4096));
    QCOMPARE(extract::snapToTiles(QRect(77900, 30400, 100, 62), QSize(256, 256), QSize(78000, 30462)), QRect(77824, 30208, 176, 254));
    QCOMPARE(extract::outputSize(QSize(3000, 2001), 2), QSize(1500, 1000));

    // Names.
    QTemporaryDir dir;
    const QString slide = dir.filePath("scan_616_.svs");
    QCOMPARE(extract::defaultOutput(slide, "svs"), dir.filePath("scan_616__001.svs"));
    QVERIFY(QFile(dir.filePath("scan_616__001.svs")).open(QIODevice::WriteOnly));
    QCOMPARE(extract::defaultOutput(slide, "svs"), dir.filePath("scan_616__002.svs"));
    QCOMPARE(extract::defaultOutput(slide, "ome-tiff"), dir.filePath("scan_616__001.ome.tif"));
    QCOMPARE(extract::defaultOutput(slide, "dicom"), dir.filePath("scan_616__001"));
    QCOMPARE(extract::withSuffix(dir.filePath("x.ome.tif"), "svs"), dir.filePath("x.svs"));
    QCOMPARE(extract::withSuffix(dir.filePath("x.svs"), "ome-tiff"), dir.filePath("x.ome.tif"));
    QCOMPARE(extract::sameFormatTarget("generic-tiff"), QString("tiff"));
    QCOMPARE(extract::sameFormatTarget("ndpi"), QString());
}

void TestAnnotations::extractParse() {
    using E = extract::Event;
    E e = extract::parseEvent(R"J({"event":"progress","label":"encoding","done":12,"total":48})J");
    QCOMPARE(e.kind, E::Progress);
    QCOMPARE(e.label, QString("encoding"));
    QCOMPARE(e.done, 12);
    QCOMPARE(e.total, 48);
    e = extract::parseEvent(R"J({"event":"done","output":"a.tiff","bytes":123456789,"elapsed_ms":84211})J");
    QCOMPARE(e.kind, E::Done);
    QCOMPARE(e.output, QString("a.tiff"));
    QCOMPARE(e.bytes, 123456789);
    e = extract::parseEvent(R"J({"error":{"code":"output_exists","message":"output a.tiff already exists (use --force)","path":"a.tiff"},"exit_code":1})J");
    QCOMPARE(e.kind, E::Error);
    QCOMPARE(e.code, QString("output_exists"));
    e = extract::parseEvent("wrote a.svs (1.1 MB) in 410ms");
    QCOMPARE(e.kind, E::Other);
    QCOMPARE(e.message, QString("wrote a.svs (1.1 MB) in 410ms"));
    e = extract::parseEvent(R"J({"time":"t","level":"INFO","msg":"x"})J");  // a JSON log record
    QCOMPARE(e.kind, E::Other);
    e = extract::parseEvent(R"J({"event":"phase","label":"encoding","total":206,"unit":"tiles"})J");
    QCOMPARE(e.kind, E::Phase);
    QCOMPARE(e.total, 206);
    QCOMPARE(e.unit, QString("tiles"));

    // The times the dialog shows.
    QCOMPARE(extract::durationText(800), QString("0.8 s"));
    QCOMPARE(extract::durationText(12345), QString("12 s"));
    QCOMPARE(extract::durationText(65000), QString("1 min 05 s"));
    QCOMPARE(extract::durationText(3720000), QString("1 h 02 min"));
    {
        // The command as typed: without OpenScope's own options, quoted.
        extract::Job j;
        j.input = "C:/slides/a.svs";
        j.output = "C:/my slides/b.tif";
        j.rect = QRect(1, 2, 30, 40);
        j.factor = 2;
        j.container = "tiff";
        j.codec = "jpeg";
        const QString c = extract::commandLine(j);
        QVERIFY2(c.startsWith("wsitools convert --to tiff --rect 1,2,30,40"), qPrintable(c));
        QVERIFY2(c.endsWith(QDir::toNativeSeparators(R"( -o "C:/my slides/b.tif" C:/slides/a.svs)")), qPrintable(c));
        QVERIFY(!c.contains("--progress") && !c.contains("--cancel-on-stdin"));
    }

    extract::Capabilities c;
    QString err;
    const QByteArray caps = R"J({"schema":1,"version":"0.39.0","commands":["convert","region"],"icc_apply":true,
        "codecs":{"jpeg":{"encode":true,"decode":true},"jpegxl":{"encode":false,"decode":true},"lzw":{"encode":true,"decode":true}},
        "containers":{"tiff":{"codecs":{"conformant":["jpeg","jpegxl","lzw"],"nonconformant":[]},"lossless_crop":{"source_codecs":["jpeg"]}},
                      "svs":{"codecs":{"conformant":["jpeg"],"nonconformant":[]},"lossless_crop":{"source_codecs":["jpeg","lzw"]},
                             "drop_associated":["label","overview","thumbnail"],"description":true},
                      "dzi":{"codecs":{"conformant":["png"],"nonconformant":[]},"lossless_crop":{"source_codecs":[]}}}})J";
    QVERIFY2(extract::parseCapabilities(caps, &c, &err), qPrintable(err));
    QCOMPARE(c.version, QString("0.39.0"));
    QCOMPARE(int(c.containers.size()), 2);  // dzi: nothing this build can encode
    QCOMPARE(c.containers[0].name, QString("svs"));  // the common ones first
    QCOMPARE(c.find("tiff")->codecs, (QStringList{"jpeg", "lzw"}));  // jpegxl can't be encoded here
    QCOMPARE(c.find("svs")->losslessFrom, (QStringList{"jpeg", "lzw"}));
    QCOMPARE(c.find("svs")->dropAssociated, (QStringList{"label", "overview", "thumbnail"}));
    QVERIFY(c.find("tiff")->dropAssociated.isEmpty());
    QVERIFY(c.find("svs")->description && !c.find("tiff")->description);
    QVERIFY(c.iccApply && c.commands.contains("region"));
    QVERIFY(!extract::parseCapabilities(R"J({"schema":2})J", &c, &err));
    // Iris: a lossless crop only from 256 px tiles, and only 256 px tiles
    // written (listed by wsitools, or known when it isn't).
    QVERIFY2(extract::parseCapabilities(R"J({"schema":1,"codecs":{"jpeg":{"encode":true,"decode":true}},
        "containers":{"ife":{"codecs":{"conformant":["jpeg"],"nonconformant":[]},"lossless_crop":{"source_codecs":["jpeg"],"tile_size":256}},
                      "tiff":{"codecs":{"conformant":["jpeg"],"nonconformant":[]},"lossless_crop":{"source_codecs":["jpeg"]}}}})J", &c, &err),
             qPrintable(err));
    QCOMPARE(c.find("ife")->losslessTileSize, 256);
    QCOMPARE(c.find("ife")->fixedTileSize, 256);
    QCOMPARE(c.find("tiff")->losslessTileSize, 0);
    QCOMPARE(c.find("tiff")->fixedTileSize, 0);

    extract::SourceInfo info;
    QVERIFY(extract::parseInfo(R"J({"format":"svs","levels":[{"index":0,"compression":"jpeg","tile_width":240,"tile_height":240}],"metadata":{"icc_profile_bytes":141992},
        "associated_images":[{"type":"label","width":387,"height":463},{"type":"overview","width":1280,"height":431}]})J", &info, &err));
    QCOMPARE(info.format, QString("svs"));
    QCOMPARE(info.codec, QString("jpeg"));
    QCOMPARE(info.tile, QSize(240, 240));
    QCOMPARE(int(info.associated.size()), 2);
    QCOMPARE(info.associated[1].type, QString("overview"));
    QCOMPARE(info.associated[0].size, QSize(387, 463));
    QCOMPARE(extract::associatedLabel("overview"), QString("Macro"));
    QCOMPARE(info.iccBytes, 141992);

    extract::Estimate est;
    QVERIFY(extract::parseEstimate(R"J({"schema":1,"kind":"crop","resolved":{"x":768,"y":768,"w":20480,"h":10240},
        "estimated_bytes":66551660,"uncompressed_bytes":838809600})J", &est, &err));
    QCOMPARE(est.bytes, 66551660);
    QCOMPARE(est.uncompressed, 838809600);
    QCOMPARE(est.resolved, QRect(768, 768, 20480, 10240));
    QVERIFY(!extract::parseEstimate(R"J({"schema":1})J", &est, &err));
}

void TestAnnotations::extractAnnotations() {
    AnnotationModel m;
    auto area = [&](const QRectF& r, const QString& name) {
        Feature f;
        f.geomType = "Polygon";
        f.parts = {{geom::rectRing(r)}};
        f.properties["name"] = name;
        return m.add(f, "add");
    };
    area({1100, 1100, 100, 100}, "inside");
    area({900, 1500, 400, 100}, "crossing");  // half outside the left edge
    area({5000, 5000, 10, 10}, "outside");
    Feature circle;
    circle.geomType = "Polygon";
    circle.parts = {{geom::ellipseRing({1500, 1500}, 40, 40)}};
    circle.properties["name"] = "circle";
    circle.properties["radius"] = 40;
    m.add(circle, "add");
    Feature line;
    line.geomType = "LineString";
    line.parts = {{QPolygonF{QPointF(900, 1200), QPointF(1200, 1200)}}};
    m.add(line, "add");
    Feature point;
    point.geomType = "Point";
    point.parts = {{QPolygonF{QPointF(1300, 1300)}}};
    point.properties["name"] = "point";
    m.add(point, "add");

    AnnotationModel out;
    const extract::CarryCount n = extract::carryAnnotations(m, QRectF(1000, 1000, 1000, 1000), 2, &out);
    QCOMPARE(n.kept, 3);     // inside, circle, point
    QCOMPARE(n.clipped, 1);  // crossing
    QCOMPARE(n.dropped, 1);  // the line
    QCOMPARE(int(out.featureCount()), 4);
    QCOMPARE(m.featureCount(), size_t(6));  // the source is untouched
    QCOMPARE(out.undoStack()->count(), 0);
    QHash<QString, const Feature*> byName;
    for (const Layer& l : out.layers())
        for (FeatureId id : l.features) byName.insert(out.feature(id)->name(), out.feature(id));
    // Moved to the region's origin and halved.
    QCOMPARE(byName.value("inside")->bounds, QRectF(50, 50, 50, 50));
    QCOMPARE(byName.value("crossing")->bounds, QRectF(0, 250, 150, 50));
    QCOMPARE(byName.value("circle")->properties.value("radius").toDouble(), 20.0);
    QVERIFY(std::abs(byName.value("circle")->bounds.center().x() - 250) < 0.5);
    QCOMPARE(byName.value("point")->parts[0][0][0], QPointF(150, 150));
}

void TestAnnotations::extractRun() {
    const QString path = qEnvironmentVariable("OPENSCOPE_TEST_SLIDE");
    if (path.isEmpty()) QSKIP("set OPENSCOPE_TEST_SLIDE");
    if (extract::toolPath().isEmpty()) QSKIP("no wsitools.exe beside the tests");
    QByteArray json;
    QString err;
    QVERIFY2(extract::runJson({"capabilities", "--json"}, &json, &err), qPrintable(err));
    extract::Capabilities caps;
    QVERIFY2(extract::parseCapabilities(json, &caps, &err), qPrintable(err));
    QVERIFY(caps.find("svs") && caps.find("tiff"));

    std::unique_ptr<Slide> s = Slide::open(path, &err);
    QVERIFY2(s, qPrintable(err));
    const QSize size = s->size().toSize();
    QTemporaryDir dir;
    extract::Runner runner;
    QSignalSpy progress(&runner, &extract::Runner::progress);
    QSignalSpy finished(&runner, &extract::Runner::finished);

    // A small region, halved, as tiled TIFF.
    extract::Job j;
    j.input = path;
    j.output = dir.filePath("region.tif");
    j.rect = QRect(size.width() / 3, size.height() / 3, 3000, 2001);
    j.factor = 2;
    j.container = "tiff";
    j.codec = "jpeg";
    j.quality = 80;
    runner.start(j);
    QVERIFY(finished.wait(120000));
    QList<QVariant> r = finished.takeFirst();
    QVERIFY2(r[0].toBool(), qPrintable(r[3].toString()));
    QCOMPARE(QFileInfo(r[1].toString()).absoluteFilePath(), QFileInfo(j.output).absoluteFilePath());
    QVERIFY(r[2].toLongLong() > 0);
    QVERIFY(!progress.isEmpty());
    {
        std::unique_ptr<Slide> out = Slide::open(j.output, &err);
        QVERIFY2(out, qPrintable(err));
        QCOMPARE(out->size().toSize(), extract::outputSize(j.rect.size(), 2));
    }

    // It's there now: without force, wsitools refuses, with its error code.
    runner.start(j);
    QVERIFY(finished.wait(60000));
    r = finished.takeFirst();
    QVERIFY(!r[0].toBool());
    QCOMPARE(r[4].toString(), QString("output_exists"));

    // The whole slide, re-encoded: canceled once it's under way leaves nothing.
    j.output = dir.filePath("whole.tif");
    j.rect = QRect(QPoint(0, 0), size);
    j.factor = 1;
    progress.clear();
    runner.start(j);
    QTRY_VERIFY_WITH_TIMEOUT(!progress.isEmpty() || !finished.isEmpty(), 60000);
    QVERIFY2(finished.isEmpty(), "finished before it could be canceled");
    runner.cancel();
    QVERIFY(finished.wait(60000));
    r = finished.takeFirst();
    QVERIFY(!r[0].toBool());
    QCOMPARE(r[4].toString(), QString("canceled"));
    QVERIFY(!QFileInfo::exists(j.output));
    QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot), QStringList{"region.tif"});

    // A flat JPEG of a region at a quarter, through region: as big as
    // outputSize says (rounded to the nearest pixel), the profile applied.
    QVERIFY(caps.commands.contains("region"));
    extract::Job f;
    f.input = path;
    f.output = dir.filePath("flat.jpg");
    f.rect = QRect(size.width() / 3, size.height() / 3, 3001, 2001);
    f.factor = 4;
    f.container = "flat-jpeg";
    f.quality = 80;
    f.icc = caps.iccApply ? "apply" : "embed";
    runner.start(f);
    QVERIFY(finished.wait(120000));
    r = finished.takeFirst();
    QVERIFY2(r[0].toBool(), qPrintable(r[3].toString()));
    QCOMPARE(QImage(f.output).size(), extract::outputSize(f.rect.size(), 4, true));
    QCOMPARE(extract::outputSize(f.rect.size(), 4, true), QSize(750, 500));

    // The dry run of the first job: an estimate, nothing written.
    j.output = dir.filePath("region.tif");  // exists: the dry run's --force keeps it going
    j.rect = QRect(size.width() / 3, size.height() / 3, 3000, 2001);
    j.factor = 2;
    j.description = "OpenScope test";
    QVERIFY(extract::hasDryRun(j));
    const qint64 before = QFileInfo(j.output).size();
    QVERIFY2(extract::runJson(extract::dryRunArguments(j), &json, &err), qPrintable(err));
    extract::Estimate e;
    QVERIFY2(extract::parseEstimate(json, &e, &err), qPrintable(err));
    QVERIFY(e.bytes > 0 && e.uncompressed > e.bytes);
    QCOMPARE(QFileInfo(j.output).size(), before);
}

void TestAnnotations::extractDialog() {
    const QString path = qEnvironmentVariable("OPENSCOPE_TEST_SLIDE");
    if (path.isEmpty()) QSKIP("set OPENSCOPE_TEST_SLIDE");
    if (extract::toolPath().isEmpty()) QSKIP("no wsitools.exe beside the tests");
    QCoreApplication::setOrganizationName("WSILabsTest");
    QSettings().remove("extract");
    QString err;
    std::unique_ptr<Slide> s = Slide::open(path, &err);
    QVERIFY2(s, qPrintable(err));
    AnnotationModel m;
    {
        Feature f;
        f.geomType = "Polygon";
        f.parts = {{geom::rectRing(QRectF(1100, 1100, 100, 100))}};
        m.add(f, "add");
    }
    QPointer<ExtractDialog> d = new ExtractDialog(ExtractDialog::sourceOf(*s, 0), QRect(1000, 1000, 1000, 900), &m);
    QSignalSpy region(d.data(), &ExtractDialog::regionChanged);
    d->show();
    auto* extractBtn = d->findChildren<QPushButton*>().value(0);
    for (QPushButton* b : d->findChildren<QPushButton*>())
        if (b->text() == "Extract") extractBtn = b;
    QTRY_VERIFY_WITH_TIMEOUT(extractBtn->isEnabled(), 30000);
    auto combos = d->findChildren<QComboBox*>();
    QComboBox* format = nullptr;
    for (QComboBox* c : combos)
        if (c->findData("svs") >= 0) format = c;
    QVERIFY(format);
    const QString fmt = extract::sameFormatTarget(QFileInfo(path).suffix().toLower() == "svs" ? "svs" : "");
    if (!fmt.isEmpty()) QCOMPARE(format->currentData().toString(), fmt);  // the slide's own kind
    // The slide's own tiles can be copied: lossless by default, and the
    // outline snaps to its tile grid.
    QCheckBox* lossless = nullptr;
    QCheckBox* annotations = nullptr;
    for (QCheckBox* c : d->findChildren<QCheckBox*>()) {
        if (c->text().contains("lossless")) lossless = c;
        if (c->text().startsWith("Annotations")) annotations = c;
    }
    QVERIFY(lossless && annotations);
    QVERIFY(annotations->isEnabled());
    QVERIFY(annotations->text().contains("1 in the region"));
    // EXTRACT_DIALOG_SNAP=file.png: a picture of the dialog, to look at.
    if (qEnvironmentVariableIsSet("EXTRACT_DIALOG_SNAP")) QVERIFY(d->grab().save(qEnvironmentVariable("EXTRACT_DIALOG_SNAP")));
    if (lossless->isEnabled()) {
        QVERIFY(lossless->isChecked());
        const QList<QVariant> last = region.last();
        QCOMPARE(last[0].toRect(), QRect(1000, 1000, 1000, 900));
        const QSize tile(s->levels()[0].tileW, s->levels()[0].tileH);
        QCOMPARE(last[1].toRect(), extract::snapToTiles(QRect(1000, 1000, 1000, 900), tile, s->size().toSize()));
        // Scaling re-encodes: no lossless then.
        QComboBox* scale = nullptr;
        for (QComboBox* c : combos)
            if (c->findData(2) >= 0 && c->itemText(0) == "100%") scale = c;
        QVERIFY(scale);
        const QRect scaleAt = scale->geometry();
        const QRect formatAt(format->mapTo(d.data(), QPoint(0, 0)), format->size());
        scale->setCurrentIndex(1);
        QVERIFY(!lossless->isEnabled());
        QCOMPARE(region.last()[1].toRect(), QRect(1000, 1000, 1000, 900));
        // The output text changes length; nothing in the dialog moves.
        QApplication::processEvents();
        QCOMPARE(scale->geometry(), scaleAt);
        QCOMPARE(QRect(format->mapTo(d.data(), QPoint(0, 0)), format->size()), formatAt);
        if (qEnvironmentVariableIsSet("EXTRACT_DIALOG_SNAP"))
            QVERIFY(d->grab().save(QString(qEnvironmentVariable("EXTRACT_DIALOG_SNAP")).replace(".png", "-50.png")));
        scale->setCurrentIndex(0);
    }
    // Whole Slide after a region away from the corner: all of it (the old
    // region's limits cut the size once).
    QPushButton* whole = nullptr;
    for (QPushButton* b : d->findChildren<QPushButton*>())
        if (b->text() == "Whole Slide") whole = b;
    QVERIFY(whole);
    d->setRegion(QRect(6000, 4000, 1000, 1000));
    whole->click();
    QCOMPARE(region.last()[0].toRect(), QRect(QPoint(0, 0), s->size().toSize()));

    // A box for each associated image the slide has (wsitools' info); into
    // TIFF each can be left out, into SVS the thumbnail can't.
    std::map<QString, QCheckBox*> assoc;
    for (QCheckBox* c : d->findChildren<QCheckBox*>())
        for (const char* name : {"Thumbnail", "Label", "Macro"})
            if (c->text().startsWith(name)) assoc[name] = c;
    if (QFileInfo(path).fileName() == "CMU-2.svs") {
        QCOMPARE(int(assoc.size()), 3);
        QVERIFY(assoc["Label"]->text().contains("387"));
        format->setCurrentIndex(format->findData("svs"));
        QVERIFY(!assoc["Thumbnail"]->isEnabled() && assoc["Thumbnail"]->isChecked());
        QVERIFY(assoc["Label"]->isEnabled());
        format->setCurrentIndex(format->findData("tiff"));
        QVERIFY(assoc["Thumbnail"]->isEnabled() && assoc["Label"]->isEnabled() && assoc["Macro"]->isEnabled());
        assoc["Label"]->setChecked(false);
        if (qEnvironmentVariableIsSet("EXTRACT_DIALOG_SNAP"))
            QVERIFY(d->grab().save(QString(qEnvironmentVariable("EXTRACT_DIALOG_SNAP")).replace(".png", "-assoc.png")));
    }

    // The estimate: wsitools' dry run for the choices as they stand.
    QLabel* estimate = nullptr;
    for (QLabel* l : d->findChildren<QLabel*>())
        if (l->toolTip().contains("dry run")) estimate = l;
    QVERIFY(estimate);
    format->setCurrentIndex(format->findData("svs"));
    d->setRegion(QRect(1000, 1000, 4000, 3000));
    QTRY_VERIFY_WITH_TIMEOUT(estimate->text().contains(":1)"), 30000);  // "1.2 MB (12.3:1)"
    if (qEnvironmentVariableIsSet("EXTRACT_DIALOG_SNAP"))
        QVERIFY(d->grab().save(QString(qEnvironmentVariable("EXTRACT_DIALOG_SNAP")).replace(".png", "-est.png")));
    QLineEdit* description = nullptr;
    for (QLineEdit* e : d->findChildren<QLineEdit*>())
        if (e->placeholderText().contains("title")) description = e;
    QVERIFY(description && description->isEnabled());
    // SVS keeps the description as ASCII: refused before running.
    description->setText(QString::fromUtf8("Tumör"));
    QVERIFY(!extractBtn->isEnabled());
    description->setText("Tumor");
    QTRY_VERIFY_WITH_TIMEOUT(extractBtn->isEnabled(), 30000);

    // ICC: the slide has a profile; applying it needs re-encoding.
    QRadioButton *embed = nullptr, *apply = nullptr;
    for (QRadioButton* b : d->findChildren<QRadioButton*>()) {
        if (b->text() == "Embed") embed = b;
        if (b->text() == "Apply") apply = b;
    }
    QVERIFY(embed && apply);
    if (!s->iccProfile().isEmpty()) {
        QVERIFY(embed->isEnabled());
        if (lossless->isEnabled()) {
            lossless->setChecked(true);
            QVERIFY(!apply->isEnabled());
            lossless->setChecked(false);
            QVERIFY(apply->isEnabled());
        }
    }

    // Iris: 256 px tiles only. The tile size is set to it and locked, and
    // the slide's tiles can't be copied unless they're 256 px (CMU-2's are;
    // an NDPI's are 512); another format gives the choice back.
    {
        QComboBox* tile = nullptr;
        for (QComboBox* c : d->findChildren<QComboBox*>())
            if (c->findData(1024) >= 0) tile = c;
        QVERIFY(tile);
        const int tw = s->levels()[0].tileW;
        QCOMPARE(tile->itemText(0), QString("Same as the slide's (%1)").arg(tw));
        const int svs = format->findData("svs"), ife = format->findData("ife");
        if (ife >= 0) {
            format->setCurrentIndex(ife);
            QVERIFY(!tile->isEnabled());
            QCOMPARE(tile->currentData().toInt(), 256);
            if (tw != 256) {
                QVERIFY(!lossless->isEnabled());
                QVERIFY2(lossless->toolTip().contains("256 px"), qPrintable(lossless->toolTip()));
            }
            format->setCurrentIndex(svs);
            QCOMPARE(tile->currentData().toInt(), 0);
            QVERIFY(tile->isEnabled() || lossless->isChecked());
            QVERIFY(lossless->isEnabled());
        }
    }

    // A flat JPEG: no codec, tiles, associated images, shapes, description
    // or estimate; a quality.
    const int jpeg = format->findData("flat-jpeg");
    QVERIFY(jpeg >= 0);
    format->setCurrentIndex(jpeg);
    QVERIFY(!annotations->isVisibleTo(d) && !description->isEnabled());  // Include is hidden
    QCOMPARE(estimate->text(), QString("—"));
    QTRY_VERIFY(extractBtn->isEnabled());
    if (qEnvironmentVariableIsSet("EXTRACT_DIALOG_SNAP"))
        QVERIFY(d->grab().save(QString(qEnvironmentVariable("EXTRACT_DIALOG_SNAP")).replace(".png", "-jpeg.png")));
    format->setCurrentIndex(format->findData("svs"));
    d->close();
    QTRY_VERIFY(d.isNull());  // deletes itself
    QCOMPARE(region.last()[0].toRect(), QRect());
    QSettings().remove("extract");
}

// A stitched scan (OPENSCOPE_TEST_STITCHED: an MRXS or a Ventana BIF): its
// tiles overlap, so wsitools can't copy them; the dialog finds out and turns
// lossless off, with the reason. An MRXS's 340 px tiles aren't offered for a
// TIFF-based format. And whatever wsitools writes is checked to open.
void TestAnnotations::extractStitched() {
    const QString path = qEnvironmentVariable("OPENSCOPE_TEST_STITCHED");
    if (path.isEmpty()) QSKIP("set OPENSCOPE_TEST_STITCHED");
    if (extract::toolPath().isEmpty()) QSKIP("no wsitools.exe beside the tests");
    TestSettings settings;
    QSettings().remove("extract");
    QString err;
    std::unique_ptr<Slide> s = Slide::open(path, &err);
    QVERIFY2(s, qPrintable(err));
    const QSize size = s->size().toSize();
    const QRect region(size.width() / 2, size.height() / 2, 1500, 1200);
    QPointer<ExtractDialog> d = new ExtractDialog(ExtractDialog::sourceOf(*s, 0), region, nullptr);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->show();
    QCheckBox* lossless = nullptr;
    for (QCheckBox* b : d->findChildren<QCheckBox*>())
        if (b->text().contains("lossless")) lossless = b;
    QVERIFY(lossless);
    QTRY_VERIFY_WITH_TIMEOUT(lossless->toolTip().contains("overlap"), 30000);
    QVERIFY(!lossless->isEnabled() && !lossless->isChecked());

    QComboBox *format = nullptr, *tile = nullptr;
    for (QComboBox* c : d->findChildren<QComboBox*>()) {
        if (c->findData("svs") >= 0) format = c;
        if (c->findData(1024) >= 0) tile = c;
    }
    QVERIFY(format && tile);
    format->setCurrentIndex(format->findData("tiff"));
    const QSize own(s->levels()[0].tileW, s->levels()[0].tileH);
    if (!extract::tileFits("tiff", own)) {
        QCOMPARE(tile->currentData().toInt(), 256);
        auto* model = qobject_cast<QStandardItemModel*>(tile->model());
        QVERIFY(model && !model->item(0)->isEnabled());
    }

    // Written (re-encoded), then checked: it opens, or the dialog says it
    // doesn't (wsitools#277) and doesn't offer Open.
    QTemporaryDir dir;
    const QString out = dir.filePath("stitched.tif");
    d->findChild<QLineEdit*>("output")->setText(QDir::toNativeSeparators(out));
    d->findChild<QCheckBox*>("openWhenDone")->setChecked(false);
    QPushButton* go = nullptr;
    for (QPushButton* b : d->findChildren<QPushButton*>())
        if (b->text() == "Extract") go = b;
    QTRY_VERIFY_WITH_TIMEOUT(go->isEnabled(), 30000);
    go->click();
    auto* openBtn = d->findChild<QPushButton*>("open");
    QTRY_VERIFY_WITH_TIMEOUT(openBtn->isVisible(), 120000);
    const QString status = d->findChild<QLabel*>("status")->text();
    if (Slide::open(out, &err)) {
        QVERIFY(openBtn->isEnabled());
    } else {
        QVERIFY2(status.contains("can't read it back") && !openBtn->isEnabled(), qPrintable(status));
        qInfo() << "as wsitools#277 says:" << status;
    }
    d->close();
    QTRY_VERIFY(d.isNull());
    QSettings().remove("extract");
}

void TestAnnotations::snapshotGeometry() {
    // The view: 800 x 600 logical px at 0.5 px per slide px, dpr 1.5.
    snapshot::Request r = snapshot::forView(QPointF(5000, 4000), 0.5, QSizeF(800, 600), 0, 1.5);
    QCOMPARE(r.slideRect, QRectF(4200, 3400, 1600, 1200));
    QCOMPARE(r.size, QSize(1200, 900));
    QCOMPARE(snapshot::turnedSize(r), QSize(1200, 900));
    // Turned a quarter: the window's width runs along the slide's height.
    r = snapshot::forView(QPointF(5000, 4000), 0.5, QSizeF(800, 600), 90, 1);
    QCOMPARE(r.slideRect, QRectF(4400, 3200, 1200, 1600));
    QCOMPARE(r.size, QSize(600, 800));
    QCOMPARE(snapshot::turnedSize(r), QSize(800, 600));
    // Whole slide: powers of 2 under the caps, down to about 512 px.
    const QSizeF big(100000, 80000);
    const std::vector<double> ds = snapshot::wholeSlideDownsamples(big);
    QVERIFY(!ds.empty());
    for (double d : ds) QVERIFY(big.width() / d * (big.height() / d) <= double(snapshot::kMaxPixels));
    QCOMPARE(ds.front(), 8.0);  // 12,500 x 10,000 = 125 MP; 1/4 would be 500 MP
    QVERIFY(big.width() / ds.back() >= 512 && big.width() / ds.back() / 2 < 512);  // 781 px
    const snapshot::Request w = snapshot::forWholeSlide(big, 8, 270, 1);
    QCOMPARE(w.size, QSize(12500, 10000));
    QCOMPARE(snapshot::turnedSize(w), QSize(10000, 12500));
    QCOMPARE(w.uiScale, 5.0);  // strokes as on a 2,500 px screen
    QCOMPARE(snapshot::wholeSlideDownsamples(QSizeF(300, 200)), std::vector<double>{1.0});
    // Names: the next free number.
    QTemporaryDir dir;
    const QString first = snapshot::defaultPath(dir.path(), "C:/x/CMU-2.svs", "png");
    QCOMPARE(QFileInfo(first).fileName(), QString("CMU-2_snapshot_001.png"));
    QFile(first).open(QIODevice::WriteOnly);
    QCOMPARE(QFileInfo(snapshot::defaultPath(dir.path(), "C:/x/CMU-2.svs", "png")).fileName(), QString("CMU-2_snapshot_002.png"));
}

void TestAnnotations::snapshotRender() {
    const QString path = qEnvironmentVariable("OPENSCOPE_TEST_SLIDE");
    if (path.isEmpty()) QSKIP("set OPENSCOPE_TEST_SLIDE");
    QString err;
    std::unique_ptr<Slide> s = Slide::open(path, &err);
    QVERIFY2(s, qPrintable(err));
    const QSizeF size = s->size();
    // A filled square near the top-left of a region in the slide's middle.
    const QPointF c(size.width() / 2, size.height() / 2);
    AnnotationModel m;
    {
        Feature f;
        f.geomType = "Polygon";
        f.parts = {{geom::rectRing(QRectF(c.x() - 900, c.y() - 900, 400, 400))}};
        f.properties["color"] = QJsonArray{0, 0, 255};
        f.properties["fillOpacity"] = 1.0;
        m.add(f, "add");
    }
    // 2,000 x 2,000 slide px at 1/4: 500 x 500 out; the square at (25..125).
    snapshot::Request r = snapshot::forView(c, 0.25, QSizeF(500, 500), 0, 1);
    r.annotations = false;
    const QImage plain = snapshot::render(*s, &m, r, &err);
    QVERIFY2(!plain.isNull(), qPrintable(err));
    QCOMPARE(plain.size(), QSize(500, 500));
    // The same pixels as the slide's level read directly (smoothing aside).
    const QImage direct = s->readRegion(0, QRect(int(c.x()) - 1000, int(c.y()) - 1000, 2000, 2000)).scaled(500, 500, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    double diff = 0;
    for (int y = 0; y < 500; y += 10)
        for (int x = 0; x < 500; x += 10) {
            const QColor a = plain.pixelColor(x, y), b = direct.pixelColor(x, y);
            diff += std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue());
        }
    QVERIFY2(diff / (50 * 50 * 3) < 12, qPrintable(QString::number(diff / (50 * 50 * 3))));
    r.annotations = true;
    const QImage drawn = snapshot::render(*s, &m, r, &err);
    QCOMPARE(drawn.pixelColor(75, 75), QColor(0, 0, 255));
    QCOMPARE(drawn.pixelColor(400, 400), plain.pixelColor(400, 400));
    // Turned 90 clockwise: the square goes to the top-right.
    r.rotation = 90;
    const QImage turned = snapshot::render(*s, &m, r, &err);
    QCOMPARE(turned.size(), QSize(500, 500));
    QCOMPARE(turned.pixelColor(500 - 75, 75), QColor(0, 0, 255));
    QVERIFY(turned.pixelColor(75, 75) != QColor(0, 0, 255));
    // A scale bar: its dark box in the bottom-left.
    if (s->mppX() > 0) {
        r.rotation = 0;
        r.annotations = false;
        r.scaleBar = true;
        const QImage bar = snapshot::render(*s, &m, r, &err);
        QVERIFY(qGray(bar.pixel(16, 500 - 16)) < qGray(plain.pixel(16, 500 - 16)));
        // A custom length, as a black line alone: exactly that many px,
        // from x = 20, 4 px thick ending 20 px up, and no box.
        const double um = snapshot::umPerPx(*s, r);
        r.bar = {snapshot::BarStyle::BlackLine, std::round(200 * um)};
        const QImage line = snapshot::render(*s, &m, r, &err);
        const int px = int(std::lround(r.bar.lengthUm / um));
        QCOMPARE(line.pixelColor(25, 478), QColor(Qt::black));
        QCOMPARE(line.pixelColor(20 + px - 2, 478), QColor(Qt::black));
        QVERIFY(qGray(line.pixel(20 + px + 3, 478)) > 100);
        QCOMPARE(line.pixel(14, 470), plain.pixel(14, 470));  // where the box would be
        // The same in the top-right corner.
        r.bar.corner = snapshot::Corner::TopRight;
        const QImage topRight = snapshot::render(*s, &m, r, &err);
        QCOMPARE(topRight.pixelColor(500 - 20 - 2, 22), QColor(Qt::black));
        QCOMPARE(topRight.pixelColor(500 - 20 - px + 2, 22), QColor(Qt::black));
        QCOMPARE(topRight.pixel(25, 478), plain.pixel(25, 478));
        // Line and length, no box: the bar, dark text above it, and the
        // slide (not a box) around them.
        r.bar = {snapshot::BarStyle::BlackText, r.bar.lengthUm, snapshot::Corner::BottomLeft};
        const QImage text = snapshot::render(*s, &m, r, &err);
        QCOMPARE(text.pixelColor(25, 478), QColor(Qt::black));
        int dark = 0;
        for (int y = 450; y < 470; ++y)
            for (int x = 20; x < 20 + px; ++x) dark += qGray(text.pixel(x, y)) < 80;
        QVERIFY(dark > 10);
        QCOMPARE(text.pixel(14, 476), plain.pixel(14, 476));
        // White box: opaque.
        r.bar = {snapshot::BarStyle::WhiteBox, 0};
        QCOMPARE(snapshot::render(*s, &m, r, &err).pixelColor(16, 500 - 16), QColor(Qt::white));
        // Too long for the picture: not drawn.
        r.bar = {snapshot::BarStyle::BlackLine, 600 * um};
        QVERIFY(!snapshot::barFits(r.bar.lengthUm, um, 500));
        QCOMPARE(snapshot::render(*s, &m, r, &err), plain);
        QCOMPARE(snapshot::autoLength(1.0), 100.0);
        QCOMPARE(snapshot::lengthText(2000), QString("2 mm"));
    }
    // Saved: PNG exactly, JPEG through Qt's plugin.
    QTemporaryDir dir;
    QVERIFY2(snapshot::save(drawn, dir.filePath("a.png"), 90, &err), qPrintable(err));
    QCOMPARE(QImage(dir.filePath("a.png")).convertToFormat(QImage::Format_RGB32), drawn);
    QVERIFY2(snapshot::save(drawn, dir.filePath("a.jpg"), 90, &err), qPrintable(err));
    QCOMPARE(QImage(dir.filePath("a.jpg")).size(), drawn.size());
    // Past the slide's edges: the background picked. A view centered on the
    // slide's top-left corner is background in its top-left quarter.
    snapshot::Request edge = snapshot::forView(QPointF(0, 0), 0.25, QSizeF(500, 500), 0, 1);
    edge.annotations = false;
    const QImage white = snapshot::render(*s, &m, edge, &err);
    QCOMPARE(white.pixelColor(100, 100), QColor(Qt::white));
    edge.background = snapshot::Background::Dark;
    const QImage dark = snapshot::render(*s, &m, edge, &err);
    QCOMPARE(dark.pixelColor(100, 100), QColor(28, 28, 28));
    QCOMPARE(dark.pixel(400, 400), white.pixel(400, 400));  // the slide itself doesn't change
    edge.background = snapshot::Background::Transparent;
    const QImage clear = snapshot::render(*s, &m, edge, &err);
    QVERIFY(clear.hasAlphaChannel());
    QCOMPARE(qAlpha(clear.pixel(100, 100)), 0);
    QCOMPARE(qAlpha(clear.pixel(400, 400)), 255);
    QVERIFY2(snapshot::save(clear, dir.filePath("clear.png"), 90, &err), qPrintable(err));
    const QImage reread(dir.filePath("clear.png"));
    QVERIFY(reread.hasAlphaChannel());
    QCOMPARE(qAlpha(reread.pixel(100, 100)), 0);
    QVERIFY(snapshot::keepsAlpha("PNG") && !snapshot::keepsAlpha("jpg") && !snapshot::keepsAlpha("bmp"));
    // A canceled render: nothing, and no error.
    std::atomic<bool> cancel{true};
    err.clear();
    QVERIFY(snapshot::render(*s, &m, r, &err, &cancel).isNull());
    QVERIFY(err.isEmpty());
}

void TestAnnotations::snapshotDialog() {
    const QString path = qEnvironmentVariable("OPENSCOPE_TEST_SLIDE");
    if (path.isEmpty()) QSKIP("set OPENSCOPE_TEST_SLIDE");
    QCoreApplication::setOrganizationName("WSILabsTest");
    QSettings().remove("snapshot");
    QString err;
    std::unique_ptr<Slide> s = Slide::open(path, &err);
    QVERIFY2(s, qPrintable(err));
    AnnotationModel m;
    QTemporaryDir dir;
    QSettings().setValue("snapshot/dir", dir.path());
    SnapshotDialog::View v;
    v.center = QPointF(s->size().width() / 2, s->size().height() / 2);
    v.scale = 0.1;
    v.logical = QSizeF(640, 480);
    QPointer<SnapshotDialog> d = new SnapshotDialog(*s, &m, v);
    QSignalSpy saved(d.data(), &SnapshotDialog::saved);
    d->show();
    // The picture's size is always shown: the view's, then the slide's.
    QLabel* picture = nullptr;
    for (QLabel* l : d->findChildren<QLabel*>())
        if (l->text().startsWith("640 × 480 px")) picture = l;
    QVERIFY(picture);
    QRadioButton* whole = nullptr;
    for (QRadioButton* b : d->findChildren<QRadioButton*>())
        if (b->text().contains("whole slide")) whole = b;
    QVERIFY(whole);
    whole->setChecked(true);
    const QSize ws = snapshot::turnedSize(d->request());
    QVERIFY(picture->text().startsWith(QLocale().toString(ws.width())));
    whole->setChecked(false);
    for (QRadioButton* b : d->findChildren<QRadioButton*>())
        if (b->text().contains("view")) b->setChecked(true);
    // Save: the next free name in the folder, then ready for another.
    QPushButton* save = nullptr;
    for (QPushButton* b : d->findChildren<QPushButton*>())
        if (b->text() == "Save") save = b;
    QVERIFY(save && save->isEnabled());
    save->click();
    QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, 30000);
    const QString out = saved.first().first().toString();
    QCOMPARE(QFileInfo(out).fileName(), QFileInfo(path).completeBaseName() + "_snapshot_001.png");
    QCOMPARE(QImage(out).size(), QSize(640, 480));
    QLineEdit* file = d->findChild<QLineEdit*>();
    QVERIFY(file->text().endsWith("_snapshot_002.png"));
    // The format dropdown sets the extension; typing one sets the dropdown.
    QComboBox* format = nullptr;
    for (QComboBox* c : d->findChildren<QComboBox*>())
        if (c->findData("bmp") >= 0) format = c;
    QVERIFY(format);
    // Transparent: offered for PNG; picking JPEG goes back to white.
    QComboBox* background = nullptr;
    for (QComboBox* c : d->findChildren<QComboBox*>())
        if (c->findText("Black") >= 0) background = c;
    QVERIFY(background);
    QCOMPARE(d->request().background, snapshot::Background::White);
    const int clearIdx = background->findData(int(snapshot::Background::Transparent));
    background->setCurrentIndex(clearIdx);
    QCOMPARE(d->request().background, snapshot::Background::Transparent);
    format->setCurrentIndex(format->findData("jpg"));
    emit format->activated(format->currentIndex());
    QVERIFY(file->text().endsWith("_snapshot_002.jpg"));
    QCOMPARE(d->request().background, snapshot::Background::White);
    auto* bgModel = qobject_cast<QStandardItemModel*>(background->model());
    QVERIFY(bgModel && !bgModel->item(clearIdx)->isEnabled());
    file->setText(dir.filePath("y.bmp"));
    emit file->textEdited(file->text());
    QCOMPARE(format->currentData().toString(), QString("bmp"));
    // The bar's length: Automatic, or typed once that's off.
    QCheckBox* autoLen = nullptr;
    for (QCheckBox* c : d->findChildren<QCheckBox*>())
        if (c->text() == "Automatic") autoLen = c;
    QDoubleSpinBox* len = d->findChild<QDoubleSpinBox*>();
    QVERIFY(autoLen && len);
    QVERIFY(autoLen->isChecked() && !len->isEnabled());
    QCOMPARE(d->request().bar.lengthUm, 0.0);
    autoLen->setChecked(false);
    QVERIFY(len->isEnabled());
    QVERIFY(d->request().bar.lengthUm > 0);  // starts from the automatic length
    len->setValue(250);
    QCOMPARE(d->request().bar.lengthUm, 250.0);
    // A name the format can't come from: no Save.
    file->setText(dir.filePath("x.tif"));
    emit file->textEdited(file->text());
    QVERIFY(!save->isEnabled());
    d->close();
    QTRY_VERIFY(d.isNull());
    QSettings().remove("snapshot");
}
QTEST_MAIN(TestAnnotations)
#include "test_annotations.moc"
