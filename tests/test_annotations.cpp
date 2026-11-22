// Annotation model, file formats and drawing tools.
//
// The tool tests drive a real SlideView with synthetic mouse events; they
// need a slide (OPENSCOPE_TEST_SLIDE=path) and are skipped without one.
#include <QJsonArray>
#include <cmath>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "AnnotationTools.h"
#include "Annotations.h"
#include "Slide.h"
#include "SlideView.h"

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

}  // namespace

class TestAnnotations : public QObject {
    Q_OBJECT
private slots:
    void quPathRoundTrip();
    void wsiViewerRoundTrip();
    void rejectsNonGeoJson();
    void undoRedo();
    void hitTest();
    void drawingOrderAndVisibility();
    void negativeCoordinates();

    void tools_data();
    void tools();
    void polygonTool();
    void selectAndDelete();
    void wheelZoom();
    void zoomLimits();
    void escapeReachesWindow();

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
    QCOMPARE(f->ownColor(), QColor(200, 0, 0));
    QCOMPARE(f->bounds, QRectF(0, 0, 300, 100));

    const QString out = dir.filePath("out.geojson");
    QVERIFY2(m.exportGeoJSON(out, &err), qPrintable(err));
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
    QJsonObject layerA{{"id", "layer_a"}, {"name", "Tumour"}, {"color", "#00ff00"}, {"fillOpacity", 0.5}, {"strokeWidth", 3},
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
    QCOMPARE(a.name, QString("Tumour"));
    QCOMPARE(a.color, QColor("#00ff00"));
    QCOMPARE(a.fillOpacity, 0.5);
    QCOMPARE(a.strokeWidth, 3.0);
    QCOMPARE(a.opacity, 0.8);
    QVERIFY(!m.layers()[1].visible);
    QVERIFY(m.feature(a.features[0])->isArrow());

    const QString out = dir.filePath("out.json");
    QVERIFY2(m.exportWsiViewer(out, &err), qPrintable(err));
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
    QCOMPARE(m.hitTest({15, 15}, 1), vis[1]);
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
    // 1 logical px = 2 level-0 px, window centre at (10000, 10000).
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
    QTest::newRow("rectangle") << int(AnnotationTool::Rectangle) << "Polygon" << "Rectangle" << QRectF(10000, 10000, 200, 100);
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
    if (mode == AnnotationTool::Circle) {
        QCOMPARE(f->parts[0][0].size(), 33);  // 32 points, closed
        QVERIFY(qAbs(f->properties["radius"].toDouble() - std::hypot(200.0, 100.0)) < 0.5);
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

QTEST_MAIN(TestAnnotations)
#include "test_annotations.moc"
