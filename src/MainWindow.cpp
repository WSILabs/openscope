#include "MainWindow.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QListWidget>
#include <QToolBar>
#include <QUndoStack>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QSettings>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHeaderView>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPointer>
#include <QStatusBar>
#include <QTableWidget>
#include <QVBoxLayout>

#include <cmath>

#include "AnnotationTools.h"
#include "Icons.h"
#include "Annotations.h"
#include "Slide.h"
#include "SlideView.h"

// Scale bar in the bottom-left of the canvas, painted into the view's overlay.
static void paintScaleBar(QPainter& g, const SlideView& v) {
    const Slide* s = v.slide();
    if (!s || s->mppX() <= 0) return;
    const double umPerPx = s->mppX() / v.viewport().scale;
    // A "nice" length (1, 2 or 5 x 10^k um) up to ~160 px.
    const double maxUm = 160 * umPerPx;
    const double p = std::pow(10.0, std::floor(std::log10(maxUm)));
    double len = p;
    for (double m : {5.0, 2.0, 1.0})
        if (m * p <= maxUm) { len = m * p; break; }
    const double px = len / umPerPx;
    const QString label = len >= 1000 ? QStringLiteral("%1 mm").arg(len / 1000) : QStringLiteral("%1 µm").arg(len);
    const QRectF box(12, v.height() - 52, px + 16, 40);
    g.setBrush(QColor(0, 0, 0, 140));
    g.setPen(Qt::NoPen);
    g.drawRoundedRect(box, 4, 4);
    g.setPen(QPen(Qt::white, 3));
    g.drawLine(QPointF(box.left() + 8, box.bottom() - 9), QPointF(box.left() + 8 + px, box.bottom() - 9));
    g.setPen(Qt::white);
    g.drawText(QRectF(box.left() + 8, box.top() + 2, 200, 18), Qt::AlignLeft | Qt::AlignVCenter, label);
}

namespace {
// "Zoom In (+)": the action's text without mnemonics, plus its first shortcut
// (or `keys` when the shortcut is handled by the canvas itself).
void setTip(QAction* a, const QString& keys = {}) {
    QString t = a->text();
    t.remove(QLatin1Char('&'));
    if (t.endsWith(QStringLiteral("…"))) t.chop(1);
    const QString k = !keys.isEmpty() ? keys : a->shortcut().toString(QKeySequence::NativeText);
    a->setToolTip(k.isEmpty() ? t : QStringLiteral("%1 (%2)").arg(t, k));
}
}  // namespace

MainWindow::MainWindow() {
    setWindowTitle(tr("OpenScope (Qt prototype)"));
    setAcceptDrops(true);

    m_view = new SlideView;
    m_canvas = QWidget::createWindowContainer(m_view, this);
    m_canvas->setFocusPolicy(Qt::StrongFocus);
    m_canvas->setAcceptDrops(true);
    setCentralWidget(m_canvas);
    m_view->paintOverlay = paintScaleBar;
    m_view->overlayRect = [](const SlideView& v) { return QRect(0, v.height() - 64, 420, 64); };
    connect(m_view, &SlideView::fileDropped, this, [this](const QString& path) { openSlide(path); });

    // File
    QMenu* file = menuBar()->addMenu(tr("&File"));
    QAction* openAct = file->addAction(faIcon(QStringLiteral("folder-open")), tr("&Open…"), this, &MainWindow::openDialog);
    openAct->setShortcut(QKeySequence::Open);
    m_closeAct = file->addAction(tr("&Close"), this, &MainWindow::closeSlide);
    m_closeAct->setShortcut(QKeySequence::Close);
    file->addSeparator();
    QAction* quitAct = file->addAction(tr("E&xit"), qApp, &QApplication::quit);
    quitAct->setShortcut(QKeySequence::Quit);

    // View
    QMenu* view = menuBar()->addMenu(tr("&View"));
    auto zoomBy = [this](double f) {
        if (m_view->slide()) m_view->zoomAt(f, QPointF(m_view->width() / 2.0, m_view->height() / 2.0));
    };
    QAction* zoomInAct = view->addAction(faIcon(QStringLiteral("magnifying-glass-plus")), tr("Zoom &In"), this, [zoomBy] { zoomBy(1.5); });
    QAction* zoomOutAct = view->addAction(faIcon(QStringLiteral("magnifying-glass-minus")), tr("Zoom &Out"), this, [zoomBy] { zoomBy(1 / 1.5); });
    // + and - are handled by the canvas (it also takes = and the keypad).
    setTip(zoomInAct, QStringLiteral("+"));
    setTip(zoomOutAct, QStringLiteral("-"));
    QAction* fitAct = view->addAction(faIcon(QStringLiteral("arrows-rotate")), tr("&Fit to Window"), m_view, &SlideView::fitToWindow);
    fitAct->setShortcut(Qt::Key_Home);
    QAction* centerAct = view->addAction(faIcon(QStringLiteral("crosshairs")), tr("&Center Slide"), this, [this] {
        if (Slide* s = m_view->slide()) m_view->centerOn(s->size().width() / 2, s->size().height() / 2);
    });
    m_annActs << zoomInAct << zoomOutAct << fitAct << centerAct;
    view->addSeparator();
    // Navigator overlay (top-right of the canvas); N toggles, as in wsi-viewer.
    m_navAct = view->addAction(faIcon(QStringLiteral("map")), tr("&Navigator"));
    m_navAct->setCheckable(true);
    m_navAct->setShortcut(Qt::Key_N);
    m_navAct->setChecked(QSettings().value("view/navigator", true).toBool());
    m_view->setNavigatorVisible(m_navAct->isChecked());
    connect(m_navAct, &QAction::toggled, this, [this](bool on) {
        m_view->setNavigatorVisible(on);
        QSettings().setValue("view/navigator", on);
    });
    m_infoAct = view->addAction(tr("Slide &Info…"), this, &MainWindow::showInfo);
    m_infoAct->setShortcut(Qt::CTRL | Qt::Key_I);
    view->addSeparator();
    m_colorAct = view->addAction(faIcon(QStringLiteral("palette")), tr("&Color Management (ICC)"));
    m_colorAct->setCheckable(true);
    connect(m_colorAct, &QAction::toggled, this, &MainWindow::setColorManagement);

    // Main toolbar: the same buttons as wsi-viewer's, icons only.
    QToolBar* mainBar = addToolBar(tr("Main toolbar"));
    mainBar->setObjectName("mainToolbar");
    mainBar->setIconSize(QSize(18, 18));
    for (QAction* a : {openAct, fitAct, centerAct, m_navAct, m_colorAct}) setTip(a);
    mainBar->addAction(openAct);
    mainBar->addSeparator();
    mainBar->addActions({zoomInAct, zoomOutAct, fitAct, centerAct});
    mainBar->addSeparator();
    mainBar->addActions({m_navAct, m_colorAct});

    buildAnnotationUi();

    // Help
    QMenu* help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("&About"), this, [this] {
        QMessageBox::about(this, tr("About OpenScope"),
                           tr("<b>OpenScope</b> (Qt prototype)<br>Whole-slide image viewer by WSILabs.<br><br>"
                              "Drag to pan, wheel to zoom, Home to fit. Open slides with Ctrl+O or drag and drop.<br>"
                              "Annotations: pick a tool on the left toolbar (V P L A G R C F, as in wsi-viewer, or 1–8); the middle button always pans. Polygon: click vertices, "
                              "double-click, Enter or click the first vertex to finish; Backspace removes the last vertex. "
                              "Select, then Delete removes. Esc cancels.<br><br>"
                              "Icons: <a href=\"https://fontawesome.com\">Font Awesome Free</a> by Fonticons, Inc., CC BY 4.0."));
    });

    // Status bar
    m_fileLabel = new QLabel;
    m_zoomLabel = new QLabel;
    m_levelLabel = new QLabel;
    m_posLabel = new QLabel;
    m_loadLabel = new QLabel;
    m_iccLabel = new QLabel;
    for (QLabel* l : {m_fileLabel, m_zoomLabel, m_levelLabel, m_posLabel, m_loadLabel}) statusBar()->addWidget(l);
    statusBar()->addPermanentWidget(m_iccLabel);

    connect(m_view, &SlideView::viewChanged, this, &MainWindow::updateStatus);
    connect(m_view, &SlideView::cursorMoved, this, [this](QPointF p) {
        m_cursor = p;
        updateStatus();
    });
    m_view->onFrame = [this] { updateStatus(); };

    resize(1400, 900);
    updateStatus();
}

MainWindow::~MainWindow() {
    stopThumbnail();
}

void MainWindow::setBenchLayout(QSize canvas) {
    menuBar()->hide();
    statusBar()->hide();
    for (QToolBar* t : findChildren<QToolBar*>()) t->hide();
    m_view->setNavigatorVisible(false);  // benchmarks match the other viewers' layout
    m_canvas->setFixedSize(canvas);
    adjustSize();
}

bool MainWindow::openSlide(const QString& path, QString* error) {
    if (!error && !maybeSaveAnnotations()) return false;
    QString err;
    std::unique_ptr<Slide> s = Slide::open(path, &err);
    if (!s) {
        if (error) *error = err;
        else QMessageBox::warning(this, tr("Couldn't open slide"), QStringLiteral("%1\n\n%2").arg(QDir::toNativeSeparators(path), err));
        return false;
    }
    stopThumbnail();
    if (m_colorAct->isChecked()) s->setColorManagement(true);
    m_ann->clear();
    m_view->setSlide(std::move(s));
    setWindowTitle(tr("OpenScope (Qt prototype) — %1").arg(QFileInfo(path).fileName()));
    startThumbnail();
    updateStatus();
    return true;
}

void MainWindow::closeSlide() {
    if (!maybeSaveAnnotations()) return;
    m_ann->clear();
    stopThumbnail();
    m_view->setSlide(nullptr);
    m_view->setNavigatorImage({});
    setWindowTitle(tr("OpenScope (Qt prototype)"));
    updateStatus();
}

void MainWindow::setColorManagement(bool on) {
    if (m_colorAct->isChecked() != on) m_colorAct->setChecked(on);  // re-enters via toggled
    if (!m_view->slide()) return;
    stopThumbnail();
    m_view->setColorManagement(on);
    startThumbnail();
    updateStatus();
}

void MainWindow::openDialog() {
    QString dir = m_view->slide() ? QFileInfo(m_view->slide()->path()).absolutePath() : QString();
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Open Slide"), dir,
        tr("Whole-slide images (*.svs *.ndpi *.tif *.tiff *.bif *.scn *.dcm *.mrxs *.vms *.vmu *.dzi *.szi *.iris);;All files (*)"));
    if (!path.isEmpty()) openSlide(path);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* e) {
    const auto urls = e->mimeData()->urls();
    if (!urls.isEmpty() && urls.first().isLocalFile()) openSlide(urls.first().toLocalFile());
}

void MainWindow::showInfo() {
    Slide* s = m_view->slide();
    if (!s) return;
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Slide Info"));
    auto* form = new QFormLayout;
    form->addRow(tr("File:"), new QLabel(QDir::toNativeSeparators(s->path())));
    form->addRow(tr("Reader:"), new QLabel(QStringLiteral("opentile-go (libopentile)")));
    form->addRow(tr("Size:"), new QLabel(tr("%1 × %2 px").arg(s->size().width()).arg(s->size().height())));
    form->addRow(tr("Magnification:"), new QLabel(s->magnification() > 0 ? QStringLiteral("%1×").arg(s->magnification()) : tr("unknown")));
    form->addRow(tr("Resolution:"), new QLabel(s->mppX() > 0 ? tr("%1 × %2 µm/px").arg(s->mppX(), 0, 'f', 4).arg(s->mppY(), 0, 'f', 4) : tr("unknown")));
    form->addRow(tr("ICC profile:"), new QLabel(s->iccProfile().isEmpty() ? tr("none")
                                                    : tr("%1 KB%2").arg(s->iccProfile().size() / 1024).arg(s->colorManaged() ? tr(", applied") : QString())));
    auto* table = new QTableWidget(int(s->levels().size()), 4);
    table->setHorizontalHeaderLabels({tr("Level"), tr("Size"), tr("Tile"), tr("Downsample")});
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    for (int i = 0; i < int(s->levels().size()); ++i) {
        const LevelInfo& l = s->levels()[i];
        table->setItem(i, 0, new QTableWidgetItem(QString::number(i)));
        table->setItem(i, 1, new QTableWidgetItem(QStringLiteral("%1 × %2").arg(l.width).arg(l.height)));
        table->setItem(i, 2, new QTableWidgetItem(QStringLiteral("%1 × %2").arg(l.tileW).arg(l.tileH)));
        table->setItem(i, 3, new QTableWidgetItem(QString::number(l.downsample, 'f', 2)));
    }
    table->resizeColumnsToContents();
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    auto* layout = new QVBoxLayout(&dlg);
    layout->addLayout(form);
    layout->addWidget(table);
    layout->addWidget(buttons);
    dlg.resize(560, 420);
    dlg.exec();
}

void MainWindow::updateStatus() {
    Slide* s = m_view->slide();
    m_closeAct->setEnabled(s);
    m_infoAct->setEnabled(s);
    for (QAction* a : m_annActs) a->setEnabled(s);
    if (m_delAct) m_delAct->setEnabled(s && m_ann->selected());
    if (!s) {
        m_fileLabel->setText(tr("No slide open — File > Open (Ctrl+O) or drag a slide here"));
        for (QLabel* l : {m_zoomLabel, m_levelLabel, m_posLabel, m_loadLabel, m_iccLabel}) l->clear();
        return;
    }
    const Viewport v = m_view->viewport();
    m_fileLabel->setText(QFileInfo(s->path()).fileName());
    QString zoom = tr("zoom %1×").arg(v.scale, 0, 'f', 3);
    if (s->magnification() > 0) zoom += tr("  ≈ %1× objective").arg(s->magnification() * v.scale, 0, 'f', 1);
    m_zoomLabel->setText(zoom);
    m_levelLabel->setText(tr("level %1").arg(m_view->targetLevel()));
    m_posLabel->setText(s->mppX() > 0 ? tr("%1, %2 µm").arg(m_cursor.x() * s->mppX(), 0, 'f', 0).arg(m_cursor.y() * s->mppY(), 0, 'f', 0)
                                      : tr("%1, %2 px").arg(m_cursor.x(), 0, 'f', 0).arg(m_cursor.y(), 0, 'f', 0));
    const size_t b = m_view->backlog();
    m_loadLabel->setText(b ? tr("loading %1 tiles").arg(b) : QString());
    m_iccLabel->setText(s->colorManaged() ? tr("ICC on") : QString());
}

void MainWindow::startThumbnail() {
    Slide* s = m_view->slide();
    if (!s) return;
    m_view->setNavigatorImage({});
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    m_thumbCancel = cancel;
    QPointer<MainWindow> self(this);
    m_thumbThread = std::thread([self, s, cancel] {
        // Compose the coarsest level, then shrink it to ~512 px.
        const int top = int(s->levels().size()) - 1;
        const LevelInfo& l = s->levels()[top];
        QImage img(l.width, l.height, QImage::Format_RGBA8888);
        img.fill(Qt::white);
        {
            QPainter p(&img);
            for (int y = 0; y < l.gridH && !*cancel; ++y)
                for (int x = 0; x < l.gridW && !*cancel; ++x) {
                    QImage t = s->decodeTile(top, x, y);
                    if (!t.isNull()) p.drawImage(x * l.tileW, y * l.tileH, t);
                }
        }
        if (*cancel) return;
        QImage thumb = img.scaled(512, 512, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QMetaObject::invokeMethod(self, [self, thumb, cancel] {
            if (self && !*cancel) self->m_view->setNavigatorImage(thumb);
        }, Qt::QueuedConnection);
    });
}

void MainWindow::stopThumbnail() {
    if (m_thumbCancel) *m_thumbCancel = true;
    if (m_thumbThread.joinable()) m_thumbThread.join();
    m_thumbCancel.reset();
}

// ---- annotations ----------------------------------------------------------

void MainWindow::buildAnnotationUi() {
    m_ann = new AnnotationModel;
    m_ann->setParent(this);
    m_tool = new AnnotationTool(m_view, m_ann);
    m_tool->setParent(this);
    m_view->setTool(m_tool);
    m_view->paintSlideLayer = [this](QPainter& p, const QRectF& r, double scale) { paintAnnotations(p, *m_ann, r, scale); };
    m_view->slideLayerHasContent = [this](const QRectF& r) { return m_ann->anyVisibleIn(r); };
    connect(m_ann, &AnnotationModel::changed, m_view, [this](QRectF area) { m_view->invalidateSlideLayer(area); });
    connect(m_ann, &AnnotationModel::layersChanged, this, &MainWindow::refreshLayers);

    QUndoStack* undo = m_ann->undoStack();
    connect(undo, &QUndoStack::cleanChanged, this, [this](bool clean) { setWindowModified(!clean); });

    // Edit
    QMenu* edit = menuBar()->addMenu(tr("&Edit"));
    QAction* undoAct = undo->createUndoAction(this, tr("&Undo"));
    undoAct->setShortcut(QKeySequence::Undo);
    QAction* redoAct = undo->createRedoAction(this, tr("&Redo"));
    redoAct->setShortcut(QKeySequence::Redo);
    undoAct->setIcon(faIcon(QStringLiteral("rotate-left")));
    redoAct->setIcon(faIcon(QStringLiteral("rotate-right")));
    edit->addAction(undoAct);
    edit->addAction(redoAct);
    edit->addSeparator();
    QAction* delAct = m_delAct = edit->addAction(faIcon(QStringLiteral("trash")), tr("&Delete Annotation"), this, [this] {
        if (m_ann->selected()) m_ann->remove({m_ann->selected()}, tr("Delete annotation"));
    });
    delAct->setShortcut(QKeySequence::Delete);
    delAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);  // the view handles its own Delete
    delAct->setEnabled(false);
    // Selection changes repaint, so `changed` covers them.
    connect(m_ann, &AnnotationModel::changed, delAct, [this] { m_delAct->setEnabled(m_view->slide() && m_ann->selected()); });

    // Annotations menu + toolbar
    QMenu* menu = menuBar()->addMenu(tr("&Annotations"));
    QToolBar* bar = new QToolBar(tr("Annotation tools"), this);
    bar->setObjectName("annotationTools");
    bar->setIconSize(QSize(18, 18));
    addToolBar(Qt::LeftToolBarArea, bar);
    auto* group = new QActionGroup(this);
    const struct { AnnotationTool::Mode mode; const char* label; const char* icon; Qt::Key key; } tools[] = {
        {AnnotationTool::Select, QT_TR_NOOP("Select / Pan"), "hand-pointer", Qt::Key_V},
        {AnnotationTool::Point, QT_TR_NOOP("Point"), "location-dot", Qt::Key_P},
        {AnnotationTool::Line, QT_TR_NOOP("Line"), "minus", Qt::Key_L},
        {AnnotationTool::Arrow, QT_TR_NOOP("Arrow"), "arrow-right", Qt::Key_A},
        {AnnotationTool::Polygon, QT_TR_NOOP("Polygon"), "draw-polygon", Qt::Key_G},
        {AnnotationTool::Rectangle, QT_TR_NOOP("Rectangle"), "square", Qt::Key_R},
        {AnnotationTool::Circle, QT_TR_NOOP("Circle"), "circle", Qt::Key_C},
        {AnnotationTool::Freehand, QT_TR_NOOP("Freehand"), "pen", Qt::Key_F},
    };
    int n = 0;
    for (const auto& t : tools) {
        QAction* a = group->addAction(faIcon(QLatin1String(t.icon)), tr(t.label));
        a->setCheckable(true);
        a->setShortcuts({QKeySequence(t.key), QKeySequence(Qt::Key_1 + n++)});
        setTip(a);
        a->setChecked(t.mode == AnnotationTool::Select);
        const AnnotationTool::Mode mode = t.mode;
        connect(a, &QAction::triggered, this, [this, mode] { m_tool->setMode(mode); });
        bar->addAction(a);
        menu->addAction(a);
        m_annActs << a;
    }
    bar->addSeparator();
    for (QAction* a : {undoAct, redoAct, delAct}) setTip(a);
    bar->addActions({undoAct, redoAct, delAct});
    menu->addSeparator();
    m_annActs << menu->addAction(tr("&Import…"), this, &MainWindow::importAnnotations);
    m_annActs << menu->addAction(tr("&Export GeoJSON (QuPath)…"), this, [this] { exportAnnotations(false); });
    m_annActs << menu->addAction(tr("Export &wsi-viewer Layers…"), this, [this] { exportAnnotations(true); });
    menu->addSeparator();
    m_annActs << menu->addAction(tr("&New Layer"), this, [this] {
        Layer l;
        l.name = tr("Layer %1").arg(m_ann->layers().size() + 1);
        static const QColor palette[] = {QColor(0xFF, 0, 0), QColor(0, 0xA0, 0xFF), QColor(0xFF, 0x99, 0), QColor(0xCC, 0, 0xCC), QColor(0, 0xCC, 0x66)};
        l.color = palette[m_ann->layers().size() % 5];
        m_ann->setActiveLayer(m_ann->addLayer(l));
        refreshLayers();
    });
    m_annActs << menu->addAction(tr("&Clear All…"), this, [this] {
        if (m_ann->featureCount() &&
            QMessageBox::question(this, tr("Clear annotations"), tr("Remove all %1 annotations? This can't be undone.").arg(m_ann->featureCount())) == QMessageBox::Yes)
            m_ann->clear();
    });

    // Layers dock: visibility checkboxes; the current row is where new shapes go.
    m_layerList = new QListWidget;
    m_layerDock = new QDockWidget(tr("Layers"), this);
    m_layerDock->setObjectName("layers");
    m_layerDock->setWidget(m_layerList);
    addDockWidget(Qt::RightDockWidgetArea, m_layerDock);
    connect(m_layerList, &QListWidget::itemChanged, this, [this](QListWidgetItem* it) {
        m_ann->setLayerVisible(it->data(Qt::UserRole).toULongLong(), it->checkState() == Qt::Checked);
    });
    connect(m_layerList, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* it) {
        if (it) m_ann->setActiveLayer(it->data(Qt::UserRole).toULongLong());
    });
    menuBar()->actions()[1]->menu()->addAction(m_layerDock->toggleViewAction());  // View menu
    refreshLayers();
}

void MainWindow::refreshLayers() {
    const QSignalBlocker block(m_layerList);
    m_layerList->clear();
    const auto& layers = m_ann->layers();
    for (auto it = layers.rbegin(); it != layers.rend(); ++it) {  // top layer first
        QPixmap swatch(12, 12);
        swatch.fill(it->color);
        auto* item = new QListWidgetItem(QIcon(swatch), tr("%1 (%2)").arg(it->name).arg(it->features.size()));
        item->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(it->uid));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(it->visible ? Qt::Checked : Qt::Unchecked);
        m_layerList->addItem(item);
        if (it->uid == m_ann->activeLayer()) m_layerList->setCurrentItem(item);
    }
}

void MainWindow::importAnnotations() {
    const QString dir = m_view->slide() ? QFileInfo(m_view->slide()->path()).absolutePath() : QString();
    const QString path = QFileDialog::getOpenFileName(this, tr("Import Annotations"), dir,
                                                      tr("GeoJSON / wsi-viewer (*.geojson *.json);;All files (*)"));
    if (path.isEmpty()) return;
    QString err;
    if (!m_ann->importFile(path, &err)) QMessageBox::warning(this, tr("Couldn't import annotations"), err);
    refreshLayers();
}

void MainWindow::exportAnnotations(bool wsiViewer) {
    const QString base = m_view->slide() ? QFileInfo(m_view->slide()->path()).completeBaseName() : QStringLiteral("annotations");
    const QString dir = m_view->slide() ? QFileInfo(m_view->slide()->path()).absolutePath() : QString();
    const QString path = QFileDialog::getSaveFileName(
        this, wsiViewer ? tr("Export wsi-viewer Layers") : tr("Export GeoJSON"),
        QDir(dir).filePath(base + (wsiViewer ? QStringLiteral("_annotations.json") : QStringLiteral(".geojson"))),
        wsiViewer ? tr("wsi-viewer layers (*.json)") : tr("GeoJSON (*.geojson *.json)"));
    if (path.isEmpty()) return;
    QString err;
    const bool ok = wsiViewer ? m_ann->exportWsiViewer(path, &err) : m_ann->exportGeoJSON(path, &err);
    if (!ok) QMessageBox::warning(this, tr("Couldn't export annotations"), err);
    else m_ann->undoStack()->setClean();
}

bool MainWindow::maybeSaveAnnotations() {
    if (m_ann->undoStack()->isClean() || !m_ann->featureCount()) return true;
    const auto r = QMessageBox::question(this, tr("Unsaved annotations"), tr("Export the annotations before closing the slide?"),
                                         QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (r == QMessageBox::Cancel) return false;
    if (r == QMessageBox::Save) {
        exportAnnotations(false);
        return m_ann->undoStack()->isClean();
    }
    return true;
}

void MainWindow::closeEvent(QCloseEvent* e) {
    if (maybeSaveAnnotations()) e->accept();
    else e->ignore();
}
