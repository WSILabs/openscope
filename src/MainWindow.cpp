#include "MainWindow.h"

#include "ChannelProbe.h"
#include "ChannelsPanel.h"

#include <QAction>
#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QKeyEvent>
#include <QApplication>
#include <QCloseEvent>
#include <QListWidget>
#include <QToolBar>
#include <QStyleHints>
#include <QToolButton>
#include <QUndoStack>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QDoubleSpinBox>
#include <QDir>
#include <QDockWidget>
#include <QSettings>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QInputDialog>
#include <QHeaderView>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPointer>
#include <QSignalBlocker>
#include <QLocale>
#include <QPushButton>
#include <QStatusBar>
#include <QTableWidget>
#include <QThreadPool>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>
#include <functional>
#include <iterator>

#include "AboutDialog.h"
#include "AnnotationTools.h"
#include "AppPaths.h"
#include "Autosave.h"
#include "ExtractDialog.h"
#include "Snapshot.h"
#include "SnapshotDialog.h"
#include "Icons.h"
#include "Annotations.h"
#include "LayerClassPanels.h"
#include "PropertiesPanel.h"
#include "ToolOptionsBar.h"
#include "SlideInfoDialog.h"
#include "Slide.h"
#include "TissueDialog.h"
#include "ViewRotation.h"
#include "SlideGallery.h"
#include "SlideView.h"

// Scale bar in the bottom-left of the canvas, painted into the view's overlay.
static void paintScaleBar(QPainter& g, const SlideView& v) {
    const Slide* s = v.slide();
    if (!s || s->mppX() <= 0) return;
    snapshot::paintScaleBar(g, s->mppX() / v.viewport().scale, QSizeF(v.width(), v.height()));
}

namespace {
// Objective presets, as wsi-viewer's [ / ] keys.
constexpr double kObjectives[] = {2, 4, 10, 20, 40};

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
    setWindowTitle(tr("OpenScope"));
    setAcceptDrops(true);

    m_view = new SlideView;
    m_canvas = QWidget::createWindowContainer(m_view, this);
    m_canvas->setFocusPolicy(Qt::StrongFocus);
    m_canvas->setAcceptDrops(true);
    setCentralWidget(m_canvas);
    m_view->paintOverlay = paintScaleBar;
    m_view->overlayRect = [](const SlideView& v) { return QRect(0, v.height() - 64, 420, 64); };
    connect(m_view, &SlideView::filesDropped, this, &MainWindow::openPaths);
    connect(m_view, &SlideView::escapePressed, this, [this] {
        if (m_screen != Screen::Normal) setScreen(Screen::Normal);
    });
    applySettings();

    // File
    QMenu* file = menuBar()->addMenu(tr("&File"));
    QAction* openAct = file->addAction(faIcon(QStringLiteral("folder-open")), tr("&Open…"), this, &MainWindow::openDialog);
    openAct->setShortcut(QKeySequence::Open);
    QAction* openDirAct = file->addAction(tr("Open &Folder…"), this, &MainWindow::openFolderDialog);
    openDirAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    openDirAct->setToolTip(tr("Add a folder's slides to the open slides (a DICOM series folder opens as one slide)"));
    // Recent slides: one entry per slide, however many files it's stored in.
    m_recentMenu = file->addMenu(tr("Recent &Slides"));
    m_recentMenu->setToolTipsVisible(true);
    connect(m_recentMenu, &QMenu::aboutToShow, this, &MainWindow::fillRecentMenu);
    m_closeAct = file->addAction(tr("&Close"), this, &MainWindow::closeSlide);
    m_closeAct->setShortcut(QKeySequence::Close);
    file->addAction(tr("Close A&ll"), this, &MainWindow::closeAllSlides)->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_W));
    file->addSeparator();
    // The whole slide into another format or size. A region of it is the
    // toolbar's Extract Region tool (X), as in ImageScope.
    QAction* convertAct = file->addAction(faIcon(QStringLiteral("file-export")), tr("Con&vert Slide…"), this, &MainWindow::convertSlide);
    convertAct->setStatusTip(tr("Write the whole slide as a new slide file: another format, compression or size"));
    m_annActs << convertAct;
    QAction* snapshotAct = file->addAction(faIcon(QStringLiteral("camera")), tr("Snaps&hot…"), this, &MainWindow::showSnapshot);
    snapshotAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
    snapshotAct->setStatusTip(tr("Save the view or the whole slide as a picture (PNG, JPEG), with or without the annotations"));
    m_annActs << snapshotAct;
    file->addSeparator();
    m_nextSlideAct = file->addAction(tr("&Next Slide"), this, [this] { stepSlide(+1); });
    m_nextSlideAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_PageDown));
    m_prevSlideAct = file->addAction(tr("&Previous Slide"), this, [this] { stepSlide(-1); });
    m_prevSlideAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_PageUp));
    file->addSeparator();
    QAction* prefsAct = file->addAction(tr("&Preferences…"), this, &MainWindow::showPreferences);
    prefsAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Comma));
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
    // Objective presets: zoom to N x about the view center.
    QMenu* magMenu = view->addMenu(tr("&Magnification"));
    for (double m : kObjectives) {
        QAction* a = magMenu->addAction(objectiveIcon(m), QStringLiteral("%1×").arg(m), this, [this, m] { setObjective(m); });
        a->setToolTip(tr("%1× objective").arg(m));
        m_magActs << a;
    }
    magMenu->addSeparator();
    QAction* nextObjAct = magMenu->addAction(tr("&Next Objective"), this, [this] { stepObjective(+1); });
    nextObjAct->setShortcut(Qt::Key_BracketRight);
    QAction* prevObjAct = magMenu->addAction(tr("&Previous Objective"), this, [this] { stepObjective(-1); });
    prevObjAct->setShortcut(Qt::Key_BracketLeft);
    m_magActs << nextObjAct << prevObjAct;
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
    // Turn the view (the slide's pixels and annotations stay as stored),
    // remembered per slide.
    QAction* rotRightAct = view->addAction(tr("Rotate &Right"), this, [this] { rotateView(90); });
    rotRightAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    QAction* rotLeftAct = view->addAction(tr("Rotate &Left"), this, [this] { rotateView(-90); });
    rotLeftAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R));
    m_annActs << rotRightAct << rotLeftAct;
    m_infoAct = view->addAction(faIcon(QStringLiteral("circle-info")), tr("Slide &Info…"), this, qOverload<>(&MainWindow::showInfo));
    m_infoAct->setShortcut(Qt::CTRL | Qt::Key_I);
    view->addSeparator();
    m_colorAct = view->addAction(faIcon(QStringLiteral("palette")), tr("&Color Management (ICC)"));
    m_colorAct->setCheckable(true);
    connect(m_colorAct, &QAction::toggled, this, &MainWindow::setColorManagement);
    view->addSeparator();
    m_fullAct = view->addAction(tr("&Full Screen"), this, [this] { setScreen(m_screen == Screen::Full ? Screen::Normal : Screen::Full); });
    m_fullAct->setCheckable(true);
    m_fullAct->setShortcut(Qt::Key_F11);
    m_viewerOnlyAct = view->addAction(tr("&Viewer Only (Full Screen)"), this,
                                      [this] { setScreen(m_screen == Screen::ViewerOnly ? Screen::Normal : Screen::ViewerOnly); });
    m_viewerOnlyAct->setCheckable(true);
    m_viewerOnlyAct->setShortcut(Qt::SHIFT | Qt::Key_F11);

    // Main toolbar: the same buttons as wsi-viewer's, icons only.
    QToolBar* mainBar = addToolBar(tr("Main toolbar"));
    mainBar->setObjectName("mainToolbar");
    mainBar->setIconSize(QSize(18, 18));
    for (QAction* a : {openAct, fitAct, centerAct, m_navAct, m_colorAct}) setTip(a);
    mainBar->addAction(openAct);
    mainBar->addSeparator();
    mainBar->addActions({zoomInAct, zoomOutAct, fitAct, centerAct});
    mainBar->addSeparator();
    // Tools that make something from the slide (Extract Region) go here,
    // before this separator: they're not annotation tools (buildAnnotationUi).
    m_mainBar = mainBar;
    m_slideToolsEnd = mainBar->addSeparator();
    mainBar->addActions({m_navAct, m_colorAct});
    mainBar->addSeparator();
    // Current magnification, then the objective presets: an objective with
    // its color band, and the power beside it.
    m_magLabel = new QLabel;
    m_magLabel->setMinimumWidth(48);
    m_magLabel->setAlignment(Qt::AlignCenter);
    m_magLabel->setToolTip(tr("Magnification"));
    mainBar->addWidget(m_magLabel);
    for (int i = 0; i < int(std::size(kObjectives)); ++i) {
        mainBar->addAction(m_magActs[i]);
        if (auto* b = qobject_cast<QToolButton*>(mainBar->widgetForAction(m_magActs[i])))
            b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    }

    buildAnnotationUi();  // puts Extract Region on the main toolbar
    setTip(snapshotAct);
    m_mainBar->insertAction(m_slideToolsEnd, snapshotAct);

    // Slide gallery dock: the open slides.
    m_galleryDock = new GalleryDock(this);
    m_gallery = m_galleryDock->gallery();
    addDockWidget(Qt::LeftDockWidgetArea, m_galleryDock);
    view->addSeparator();
    view->addAction(m_galleryDock->toggleViewAction());
    view->addAction(m_galleryDock->collapseAction());
    connect(m_gallery, &SlideGallery::openRequested, this, [this](const QString& path) {
        const Slide* s = m_view->slide();
        if (s && QFileInfo(s->path()) == QFileInfo(path)) return;
        openSlide(path);
    });
    // A card that needs indexing: the Gallery's job picks it up (batched).
    connect(m_gallery, &SlideGallery::indexNeeded, this, [this] {
        QTimer::singleShot(0, this, &MainWindow::schedulePreIndex);
    });
    connect(m_gallery, &SlideGallery::closeRequested, this, [this](const QString& path) {
        if (!m_opening.isEmpty() && QFileInfo(m_opening) == QFileInfo(path)) cancelOpen();  // closed while it opens
        if (!m_preIndexing.isEmpty() && QFileInfo(m_preIndexing) == QFileInfo(path)) stopPreIndex();
        QTimer::singleShot(0, this, &MainWindow::schedulePreIndex);  // the next one, or the count without it
        const Slide* s = m_view->slide();
        if (s && QFileInfo(s->path()) == QFileInfo(path)) closeSlide();
        else m_gallery->removeSlide(path);
    });
    connect(m_gallery, &SlideGallery::closeAllRequested, this, &MainWindow::closeAllSlides);
    connect(m_gallery, &SlideGallery::closeOthersRequested, this, [this](const QString& keep) {
        if (!m_preIndexing.isEmpty() && QFileInfo(m_preIndexing) != QFileInfo(keep)) stopPreIndex();
        QTimer::singleShot(0, this, &MainWindow::schedulePreIndex);
        for (const QString& p : m_gallery->slides()) {
            if (QFileInfo(p) == QFileInfo(keep)) continue;
            const Slide* s = m_view->slide();
            if (s && QFileInfo(s->path()) == QFileInfo(p)) closeSlide();
            else m_gallery->removeSlide(p);
        }
    });
    connect(m_gallery, &SlideGallery::infoRequested, this, &MainWindow::showInfoFor);

    // Light or dark, at the menu bar's right end: saved, else the system's.
    {
        auto* theme = new QToolButton(menuBar());
        theme->setAutoRaise(true);
        theme->setIconSize(QSize(16, 16));
        auto dark = [] { return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark; };
        auto refresh = [theme, dark] {
            // The icon shows what a click switches to.
            theme->setIcon(themeIcon(!dark()));
            theme->setToolTip(dark() ? tr("Switch to light mode") : tr("Switch to dark mode"));
        };
        connect(theme, &QToolButton::clicked, this, [dark] {
            const Qt::ColorScheme to = dark() ? Qt::ColorScheme::Light : Qt::ColorScheme::Dark;
            QGuiApplication::styleHints()->setColorScheme(to);
            QSettings().setValue("view/colorScheme", to == Qt::ColorScheme::Dark ? "dark" : "light");
        });
        connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, theme, refresh);
        refresh();
        menuBar()->setCornerWidget(theme, Qt::TopRightCorner);
    }

    // Help
    QMenu* help = menuBar()->addMenu(tr("&Help"));
    QAction* refAct = help->addAction(tr("&Quick Reference"), this, [this] {
        // Kept open beside the slide while working; one at a time.
        if (!m_quickRef) {
            m_quickRef = new QuickReferenceDialog(this);
            m_quickRef->setAttribute(Qt::WA_DeleteOnClose);
        }
        m_quickRef->show();
        m_quickRef->raise();
        m_quickRef->activateWindow();
    });
    refAct->setShortcut(QKeySequence::HelpContents);  // F1
    help->addSeparator();
    help->addAction(tr("&About OpenScope"), this, [this] {
        AboutDialog d(m_view->adapterInfo(), this);
        d.exec();
    });

    // Status bar
    m_fileLabel = new QLabel;
    m_zoomLabel = new QLabel;
    m_levelLabel = new QLabel;
    m_posLabel = new QLabel;
    m_loadLabel = new QLabel;
    m_iccLabel = new QLabel;
    m_channelLabel = new QLabel;
    for (QLabel* l : {m_fileLabel, m_zoomLabel, m_levelLabel, m_posLabel, m_channelLabel, m_loadLabel}) statusBar()->addWidget(l);
    m_indexLabel = new QLabel;
    m_indexLabel->setToolTip(tr("Finding where the tiles are in DICOM slides stored without an offset table, so they "
                                "show without waiting. Kept on disk (Preferences > Performance)."));
    m_indexLabel->hide();
    statusBar()->addPermanentWidget(m_indexLabel);
    statusBar()->addPermanentWidget(m_iccLabel);

    connect(m_view, &SlideView::viewChanged, this, &MainWindow::updateStatus);
    // Clicking the slide doesn't take the keyboard focus from a widget by
    // itself (it's a native window in a container), so a number typed into
    // the tool options bar without Enter would never be applied. Take it, so
    // the field applies it first.
    connect(m_view, &SlideView::pressed, this, [this] {
        if (!m_canvas->hasFocus()) m_canvas->setFocus();
    });
    connect(m_view, &SlideView::cursorMoved, this, [this](QPointF p) {
        m_cursor = p;
        updateStatus();
    });
    m_view->onFrame = [this] { updateStatus(); };

    // Shortcuts also live on the window, so they keep working while
    // Viewer Only hides the menu bar and toolbars. (Delete stays with the
    // view, which handles it.)
    std::function<void(QMenu*)> addShortcuts = [&](QMenu* menu) {
        for (QAction* a : menu->actions()) {
            if (a->menu()) addShortcuts(a->menu());
            else if (!a->shortcut().isEmpty() && a != m_delAct) addAction(a);
        }
    };
    for (QAction* a : menuBar()->actions())
        if (a->menu()) addShortcuts(a->menu());

    resize(1400, 900);
    updateStatus();
}

MainWindow::~MainWindow() {
    stopThumbnail();
    stopIndexing();
    stopPreIndex();
    // The view goes after the probe and the panel (children are deleted in
    // order) and announces it: let go of the slide now, and stop listening.
    disconnect(m_view, &SlideView::slideAboutToChange, this, nullptr);
    if (m_probe) m_probe->setSlide(nullptr);
    if (m_channelsPanel) m_channelsPanel->setSlide(nullptr);
}

void MainWindow::setAutosave(bool on) {
    if (!on) m_autosaveTimer->stop();
    m_autosave = on;
}

void MainWindow::flushAutosave() {
    if (!m_autosaveTimer->isActive()) return;
    m_autosaveTimer->stop();
    saveNow();
}

void MainWindow::saveNow() {
    if (!m_autosave || m_slideKey.isEmpty() || !m_view->slide()) return;
    QString err;
    if (!autosave::save(*m_ann, m_slideKey, m_view->slide()->path(), &err))
        statusBar()->showMessage(tr("Couldn't save annotations: %1").arg(err), 10000);
    else
        m_gallery->setAnnotationCount(m_view->slide()->path(), int(m_ann->featureCount()));
}

// Bump when the docks or toolbars change enough that an old layout would be wrong.
constexpr int kLayoutVersion = 1;

bool MainWindow::restoreLayout() {
    QSettings st;
    const bool geometry = restoreGeometry(st.value("window/geometry").toByteArray());
    restoreState(st.value("window/state").toByteArray(), kLayoutVersion);
    updateToolOptions();
    return geometry;
}

void MainWindow::updateToolOptions() {
    if (!m_toolOptions) return;
    m_toolOptions->setVisible(m_toolOptionsAct->isChecked() && m_toolOptions->hasOptions() && m_screen != Screen::ViewerOnly && !m_benchLayout);
}

void MainWindow::saveLayout() {
    if (m_benchLayout) return;
    QSettings st;
    // In full screen, the layout from before it (its docks aren't really closed).
    st.setValue("window/geometry", m_screen == Screen::Normal ? saveGeometry() : m_normalGeometry);
    st.setValue("window/state", m_screen == Screen::Normal ? saveState(kLayoutVersion) : m_normalState);
}

void MainWindow::setBenchLayout(QSize canvas) {
    m_benchLayout = true;
    setAutosave(false);
    menuBar()->hide();
    statusBar()->hide();
    for (QToolBar* t : findChildren<QToolBar*>()) t->hide();
    for (QDockWidget* d : findChildren<QDockWidget*>()) d->hide();  // the canvas alone (not saved: saveLayout skips)
    m_view->setNavigatorVisible(false);  // benchmarks match the other viewers' layout
    if (canvas.isValid()) {
        m_canvas->setFixedSize(canvas);
        adjustSize();
    }
    // else the window fills the screen, and the canvas with it.
}

void MainWindow::openFolder(const QString& dir) {
    const QString abs = QDir(dir).absolutePath();
    QSettings().setValue("gallery/folder", abs);
    // The scan reads DICOM headers, which takes a second or more on a cold
    // disk: off the GUI thread, so the window doesn't freeze meanwhile.
    statusBar()->showMessage(tr("Looking for slides in %1…").arg(QDir::toNativeSeparators(abs)));
    QPointer<MainWindow> self(this);
    QThreadPool::globalInstance()->start([self, abs] {
        const QStringList slides = slidefolder::slidesIn(abs, false);
        QMetaObject::invokeMethod(self, [self, abs, slides] {
            if (!self) return;
            const int added = self->m_gallery->addSlides(slides);
            self->m_galleryDock->show();
            self->m_galleryDock->raise();
            if (added) self->m_galleryDock->setCollapsed(false);
            const QString where = QDir::toNativeSeparators(abs);
            self->statusBar()->showMessage(slides.isEmpty() ? tr("No slides in %1").arg(where)
                                           : added == 0     ? tr("The slides in %1 are already open").arg(where)
                                                            : tr("Added %n slide(s) from %1", nullptr, added).arg(where),
                                           5000);
        }, Qt::QueuedConnection);
    });
}

void MainWindow::closeAllSlides() {
    stopPreIndex();
    closeShownSlide(false);
    m_gallery->clear();
    updateIndexStatus();
}

void MainWindow::saveSession() {
    QSettings st;
    if (!st.value("gallery/reopen", false).toBool() || m_benchLayout) {
        st.remove("gallery/session");
        st.remove("gallery/sessionShown");
        return;
    }
    st.setValue("gallery/session", m_gallery->slides());
    st.setValue("gallery/sessionShown", m_view->slide() ? m_view->slide()->path() : QString());
}

void MainWindow::restoreSession() {
    QSettings st;
    if (!st.value("gallery/reopen", false).toBool()) return;
    QStringList slides;
    for (const QString& p : st.value("gallery/session").toStringList())
        if (QFileInfo::exists(p)) slides << p;  // moved or deleted since: dropped
    m_gallery->addSlides(slides);
    const QString shown = st.value("gallery/sessionShown").toString();
    if (!shown.isEmpty() && m_gallery->contains(shown)) openSlide(shown);
}

void MainWindow::stepSlide(int step) {
    const QString path = m_gallery->neighbor(step);
    if (path.isEmpty()) {
        statusBar()->showMessage(m_gallery->count() == 0 ? tr("No slides open")
                                 : step > 0           ? tr("This is the last open slide")
                                                      : tr("This is the first open slide"),
                                 3000);
        return;
    }
    openSlide(path);
}

void MainWindow::openSlide(const QString& path) {
    // A folder of slides (not a slide stored as a folder): add them, once
    // they're found (openFolder).
    if (!m_benchLayout && QFileInfo(path).isDir() && !slidefolder::isSlideFolder(path)) {
        openFolder(path);
        return;
    }
    // Opening can take seconds (a DICOM level without an offset table is
    // indexed by reading every frame's header, and a file that isn't in the
    // disk cache comes from the drive): off the GUI thread.
    const quint64 generation = ++m_openGeneration;
    if (m_opening.isEmpty()) QGuiApplication::setOverrideCursor(Qt::BusyCursor);
    m_opening = path;
    statusBar()->showMessage(tr("Opening %1…").arg(QFileInfo(path).fileName()));
    QPointer<MainWindow> self(this);
    QThreadPool::globalInstance()->start([self, generation, path] {
        QString err;
        std::shared_ptr<Slide> s = Slide::open(path, &err);
        QMetaObject::invokeMethod(qApp, [self, generation, path, s, err] {
            if (self) self->openFinished(generation, path, s, err);
        }, Qt::QueuedConnection);
    });
}

void MainWindow::openFinished(quint64 generation, const QString& path, std::shared_ptr<Slide> s, const QString& error) {
    if (generation != m_openGeneration) return;  // a newer open, or canceled: dropped
    m_opening.clear();
    QGuiApplication::restoreOverrideCursor();
    statusBar()->clearMessage();
    if (!s) {
        QMessageBox::warning(this, tr("Couldn't open slide"), QStringLiteral("%1\n\n%2").arg(QDir::toNativeSeparators(path), error));
        return;
    }
    showSlide(path, std::move(s));
}

void MainWindow::cancelOpen() {
    if (m_opening.isEmpty()) return;
    ++m_openGeneration;
    m_opening.clear();
    QGuiApplication::restoreOverrideCursor();
    statusBar()->clearMessage();
}

bool MainWindow::openSlideNow(const QString& path, QString* error) {
    if (!m_benchLayout && QFileInfo(path).isDir() && !slidefolder::isSlideFolder(path)) {
        openFolder(path);
        return true;
    }
    cancelOpen();
    QString err;
    std::shared_ptr<Slide> s = Slide::open(path, &err);
    if (!s) {
        if (error) *error = err;
        else QMessageBox::warning(this, tr("Couldn't open slide"), QStringLiteral("%1\n\n%2").arg(QDir::toNativeSeparators(path), err));
        return false;
    }
    showSlide(path, std::move(s));
    return true;
}

void MainWindow::showSlide(const QString& path, std::shared_ptr<Slide> s) {
    flushAutosave();
    flushChannels();
    stopThumbnail();
    stopIndexing();
    rememberView();
    if (m_colorAct->isChecked()) s->setColorManagement(true);
    m_ann->clear();
    m_ann->setUmPerPx(s->mppX() > 0 && s->mppY() > 0 ? std::sqrt(s->mppX() * s->mppY()) : 0);
    annio::SlideGeometry geo;
    geo.width = s->size().width();
    geo.height = s->size().height();
    geo.mppX = s->mppX();
    geo.mppY = s->mppY();
    geo.hasOffset = s->slideCenterOffsetNm(&geo.offsetXnm, &geo.offsetYnm);
    m_ann->setSlideGeometry(geo);
    // This slide's key: its annotations and how it's turned, from last time.
    m_slideKey = autosave::slideKey(path);
    m_defaultRotation = s->defaultRotation();
    m_view->setRotation(viewrotation::forSlide(m_slideKey, m_defaultRotation));
    channelsettings::restore(m_slideKey, *s);
    const bool fluorescence = s->isFluorescence();
    m_view->setSlide(std::move(s));
    // Back where it was left, if it was opened before this session.
    if (const auto it = m_savedViews.constFind(m_slideKey); it != m_savedViews.cend() && !it->fit)
        m_view->setViewport({it->cx, it->cy, it->scale});
    m_channelsPanel->setSlide(m_view->slide());
    m_probe->setSlide(m_view->slide());
    m_channelLabel->clear();
    if (fluorescence && !m_benchLayout && !m_channelsDock->isVisible()) {
        // Once the window has laid itself out (a slide opened at startup
        // comes before the saved layout has been applied).
        QTimer::singleShot(0, this, [this] {
            if (m_channelsDock->isVisible() || !m_view->slide() || !m_view->slide()->isFluorescence()) return;
            m_channelsDock->show();
            m_channelsDock->raise();
            // Room for its rows: half the window's height, from the docks above.
            resizeDocks({m_channelsDock}, {height() / 2}, Qt::Vertical);
        });
    }
    m_tool->editor()->slideKey = m_slideKey;
    const bool saved = !autosave::savedFile(m_slideKey).isEmpty();
    if (m_autosave) {
        m_restoring = true;
        QString aerr;
        if (!autosave::restore(*m_ann, m_slideKey, &aerr) && !aerr.isEmpty())
            statusBar()->showMessage(tr("Couldn't restore annotations: %1").arg(aerr), 10000);
        m_restoring = false;
        refreshLayers();
    }
    // Nothing saved for it yet: the annotations a vendor's app left beside it.
    if (!saved && !m_benchLayout && m_sidecarAct->isChecked()) loadSidecars(path);
    setWindowTitle(tr("OpenScope — %1").arg(QFileInfo(path).fileName()));
    if (!m_benchLayout) m_gallery->addSlides({path}, m_view->sharedSlide());
    m_gallery->setCurrent(path);
    setWindowTitle(tr("OpenScope — %1").arg(m_gallery->displayName(path)));
    if (!m_benchLayout) addRecentSlide(path);
    startThumbnail();
    // Not in benchmarks: their timings stay comparable with earlier runs.
    if (!m_benchLayout) startIndexing();
    updateStatus();
    // Back to the slide an Extract Region / Convert Slide dialog is for: its
    // annotations (restored above) and outline again.
    if (m_extract && m_extract->slidePath() == m_view->slide()->path()) m_extract->setAnnotations(m_ann);
}

// ---- recent slides ------------------------------------------------------------

namespace {
constexpr int kMaxRecent = 10;

QString recentKey(const QString& path) {
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath()).toLower();
}
}  // namespace

// Newest first, as {path, name} maps (the name as the Gallery shows it, so a
// DICOM slide is listed by its identifier rather than one of its files).
void MainWindow::addRecentSlide(const QString& path) {
    QSettings st;
    QVariantList list = st.value("recent/slides").toList();
    const QString key = recentKey(path);
    for (qsizetype i = list.size() - 1; i >= 0; --i)
        if (recentKey(list[i].toMap().value("path").toString()) == key) list.removeAt(i);
    list.prepend(QVariantMap{{"path", QDir::cleanPath(QFileInfo(path).absoluteFilePath())}, {"name", m_gallery->displayName(path)}});
    while (list.size() > kMaxRecent) list.removeLast();
    st.setValue("recent/slides", list);
}

void MainWindow::fillRecentMenu() {
    m_recentMenu->clear();
    QSettings st;
    QVariantList list = st.value("recent/slides").toList();
    bool renamed = false;
    for (qsizetype i = 0; i < list.size(); ++i) {
        QVariantMap m = list[i].toMap();
        const QString path = m.value("path").toString();
        // A card's name can arrive after the slide opened (a DICOM slide's
        // identifier is read in the background): take the Gallery's.
        if (m_gallery->contains(path) && m_gallery->displayName(path) != m.value("name").toString()) {
            m["name"] = m_gallery->displayName(path);
            list[i] = m;
            renamed = true;
        }
        const QString name = m.value("name").toString().isEmpty() ? QFileInfo(path).fileName() : m.value("name").toString();
        const QString folder = QFileInfo(path).dir().dirName();
        const QString number = i < 9 ? QStringLiteral("&%1 ").arg(i + 1) : i == 9 ? QStringLiteral("1&0 ") : QString();
        auto literal = [](QString s) { return s.replace(QLatin1Char('&'), QLatin1String("&&")); };  // no stray mnemonics
        QString text = number + literal(name);
        if (!folder.isEmpty() && folder != name) text += QStringLiteral("  (%1)").arg(literal(folder));
        QAction* a = m_recentMenu->addAction(text, this, [this, path] { openSlide(path); });
        const bool exists = QFileInfo::exists(path);
        a->setEnabled(exists);
        a->setToolTip(exists ? QDir::toNativeSeparators(path) : tr("%1 (not found)").arg(QDir::toNativeSeparators(path)));
    }
    if (renamed) st.setValue("recent/slides", list);
    if (list.isEmpty()) m_recentMenu->addAction(tr("No recent slides"))->setEnabled(false);
    m_recentMenu->addSeparator();
    QAction* clear = m_recentMenu->addAction(tr("&Clear Recent Slides"), this, [] { QSettings().remove("recent/slides"); });
    clear->setEnabled(!list.isEmpty());
}

void MainWindow::rememberView() {
    if (m_slideKey.isEmpty() || !m_view->slide()) return;
    const Viewport v = m_view->viewport();
    m_savedViews.insert(m_slideKey, {v.cx, v.cy, v.scale, m_view->atFit()});
}

void MainWindow::closeSlide() {
    closeShownSlide(true);
}

void MainWindow::closeShownSlide(bool showNext) {
    cancelOpen();  // one still opening isn't shown in its place
    stopIndexing();
    QTimer::singleShot(0, this, &MainWindow::schedulePreIndex);  // no longer waiting for the shown slide's
    // The slide after it in the gallery takes its place (or the one before,
    // for the last), as closing a browser tab does.
    QString next;
    if (const Slide* s = m_view->slide()) {
        if (showNext) {
            next = m_gallery->neighbor(+1);
            if (next.isEmpty()) next = m_gallery->neighbor(-1);
        }
        m_gallery->removeSlide(s->path());
    }
    flushAutosave();
    flushChannels();
    rememberView();
    m_channelsPanel->setSlide(nullptr);
    m_ann->clear();
    m_ann->setSlideGeometry(std::nullopt);
    m_slideKey.clear();
    m_tool->editor()->slideKey.clear();
    stopThumbnail();
    m_view->setSlide(nullptr);
    m_view->setNavigatorImage({});
    m_gallery->setCurrent({});
    setWindowTitle(tr("OpenScope"));
    updateStatus();
    if (!next.isEmpty()) openSlide(next);
}

void MainWindow::findTissue() {
    const Slide* s = m_view->slide();
    if (!s) return;
    TissueDialog dialog(s, this);
    if (dialog.exec() != QDialog::Accepted) return;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    // Default colors for the two classes, unless the app remembers others.
    const QHash<QString, QColor> colors = {{QStringLiteral("Tissue"), QColor(0, 170, 90)},
                                           {QStringLiteral("Background"), QColor(40, 110, 230)}};
    std::vector<Feature> features;
    for (TissueDialog::Result& r : dialog.results()) {
        Feature f;
        if (!geom::setGeometry(f, geom::normalized(r.shape))) continue;
        f.id = newFeatureId(QStringLiteral("tissue"));
        f.properties[QStringLiteral("name")] = r.name;
        m_ann->ensureClass(r.name, m_ann->rememberedColors().contains(r.name) ? QColor() : colors.value(r.name));
        f.properties[QStringLiteral("classification")] = QJsonObject{{QStringLiteral("name"), r.name}};
        features.push_back(std::move(f));
    }
    const bool found = !features.empty();
    if (found) m_ann->addMany(std::move(features), tr("Find tissue"));
    QGuiApplication::restoreOverrideCursor();
    if (!found) statusBar()->showMessage(tr("No tissue found"), 4000);
}

void MainWindow::extractRegion(QRect region) {
    const Slide* s = m_view->slide();
    if (!s) return;
    if (region.isEmpty()) {
        QRectF b;
        for (FeatureId id : m_ann->selection())
            if (const Feature* f = m_ann->feature(id)) b = b.united(f->bounds);
        if (b.isEmpty()) {
            QPolygonF corners;
            for (const QPointF& w : {QPointF(0, 0), QPointF(m_view->width(), 0), QPointF(m_view->width(), m_view->height()), QPointF(0, m_view->height())})
                corners << m_view->toSlide(w);
            b = corners.boundingRect();
        }
        region = b.toAlignedRect();
    }
    openExtractDialog(false, region);
}

void MainWindow::convertSlide() { openExtractDialog(true, QRect()); }

void MainWindow::openExtractDialog(bool wholeSlide, QRect region) {
    const Slide* s = m_view->slide();
    if (!s) return;
    const ExtractDialog::Mode mode = wholeSlide ? ExtractDialog::Mode::WholeSlide : ExtractDialog::Mode::Region;
    // One at a time: a waiting one for this slide and kind takes the new
    // rectangle; any other waiting one goes; a running one stays.
    if (m_extract) {
        if (m_extract->slidePath() == s->path() && m_extract->mode() == mode) {
            m_extract->setRegion(region);
            m_extract->raise();
            m_extract->activateWindow();
            return;
        }
        if (m_extract->running()) {
            QMessageBox::information(this, windowTitle(), tr("A slide is still being written (%1).").arg(m_extract->windowTitle()));
            m_extract->raise();
            return;
        }
        m_extract->close();
    }
    auto* d = new ExtractDialog(ExtractDialog::sourceOf(*s, m_view->rotation()), region, m_ann, this, mode);
    m_extract = d;
    connect(d, &ExtractDialog::regionChanged, this, [this, d](QRect asked, QRect written) {
        const bool here = m_view->slide() && m_view->slide()->path() == d->slidePath();
        m_tool->setExtractRegion(here ? QRectF(asked) : QRectF(), here ? QRectF(written) : QRectF());
    });
    connect(d, &ExtractDialog::openRequested, this, [this](const QString& p) { openSlide(p); });
    d->show();
    d->setRegion(region);  // shows the outline, now that it's connected
}

void MainWindow::showSnapshot() {
    const Slide* s = m_view->slide();
    if (!s) return;
    SnapshotDialog::View v;
    const Viewport vp = m_view->viewport();
    v.center = QPointF(vp.cx, vp.cy);
    v.scale = vp.scale;
    v.logical = QSizeF(m_view->width(), m_view->height());
    v.rotation = m_view->rotation();
    v.dpr = m_view->devicePixelRatio();
    auto* d = new SnapshotDialog(*s, m_ann, v, this);
    d->open();
}
void MainWindow::rotateView(int by) {
    if (!m_view->slide()) return;
    const int r = ((m_view->rotation() + by) % 360 + 360) % 360;
    m_view->setRotation(r);
    viewrotation::save(m_slideKey, r, m_defaultRotation);
    m_gallery->reload(m_view->slide()->path());  // its card's thumbnail turns too
    statusBar()->showMessage(tr("Rotated %1°").arg(r), 2000);
}

void MainWindow::setColorManagement(bool on) {
    if (m_colorAct->isChecked() != on) m_colorAct->setChecked(on);  // re-enters via toggled
    if (!m_benchLayout && !m_iccOverride) QSettings().setValue("view/colorManagement", on);
    m_gallery->setColorManagement(on);
    if (!m_view->slide()) return;
    stopThumbnail();
    m_view->setColorManagement(on);
    startThumbnail();
    updateStatus();
}

// ---- view modes, preferences, objectives ----------------------------------

void MainWindow::setScreen(Screen s) {
    if (s != m_screen) {
        const Screen old = m_screen;
        if (old == Screen::Normal) {
            m_normalGeometry = saveGeometry();
            m_normalState = saveState(kLayoutVersion);
        }
        m_screen = s;  // first: the state changes below re-enter changeEvent
        if (old == Screen::ViewerOnly) {
            for (QWidget* w : m_hiddenChrome) w->show();
            m_hiddenChrome.clear();
        }
        if (s == Screen::ViewerOnly) {
            QList<QWidget*> chrome{menuBar(), statusBar()};
            for (QToolBar* t : findChildren<QToolBar*>())
                if (t != m_toolOptions) chrome << t;
            for (QDockWidget* d : findChildren<QDockWidget*>()) chrome << d;
            for (QWidget* w : chrome)
                if (w->isVisible()) {
                    w->hide();
                    m_hiddenChrome << w;
                }
        }
        if (old == Screen::Normal) {
            m_wasMaximized = isMaximized();
            showFullScreen();
        } else if (s == Screen::Normal) {
            if (m_wasMaximized) showMaximized();
            else showNormal();
        }
    }
    m_fullAct->setChecked(m_screen == Screen::Full);
    m_viewerOnlyAct->setChecked(m_screen == Screen::ViewerOnly);
    updateToolOptions();
    m_canvas->setFocus();
}

void MainWindow::changeEvent(QEvent* e) {
    // Left full screen some other way (e.g. the OS): put the chrome back.
    if (e->type() == QEvent::WindowStateChange && m_screen != Screen::Normal && !(windowState() & Qt::WindowFullScreen))
        setScreen(Screen::Normal);
    QMainWindow::changeEvent(e);
}

void MainWindow::keyPressEvent(QKeyEvent* e) {
    // An Esc the canvas didn't get (it hasn't the focus, e.g. after a
    // toolbar click) still steps the tool back first, as on the canvas.
    if (e->key() == Qt::Key_Escape && m_view->slide() && m_tool->keyPress(e)) return;
    if (e->key() == Qt::Key_Escape && m_screen != Screen::Normal) {
        setScreen(Screen::Normal);
        return;
    }
    QMainWindow::keyPressEvent(e);
}

void MainWindow::applySettings() {
    QSettings st;
    m_view->inertia = st.value("view/inertia", true).toBool();
    m_view->smoothZoom = st.value("view/smoothZoom", true).toBool();
    m_view->invertWheel = st.value("view/invertWheel", false).toBool();
    m_view->setGpuBudget(quint64(st.value("view/gpuCacheMB", 1536).toInt()) << 20);
}

void MainWindow::showPreferences() {
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Preferences"));
    auto addCheck = [this](QVBoxLayout* l, const QString& label, const QString& tip, const char* key, bool def) {
        auto* c = new QCheckBox(label);
        c->setToolTip(tip);
        c->setChecked(QSettings().value(key, def).toBool());
        connect(c, &QCheckBox::toggled, this, [this, key](bool on) {
            QSettings().setValue(key, on);
            applySettings();
        });
        l->addWidget(c);
    };

    auto* nav = new QGroupBox(tr("Navigation"));
    auto* navLayout = new QVBoxLayout(nav);
    addCheck(navLayout, tr("Inertia: keep panning after a quick drag"),
             tr("Let go mid-drag and the slide coasts to a stop. A click stops it."), "view/inertia", true);
    addCheck(navLayout, tr("Smooth zoom: animate wheel, keyboard and toolbar zoom"),
             tr("Off: every zoom step jumps straight to the new scale."), "view/smoothZoom", true);
    addCheck(navLayout, tr("Invert scroll wheel zoom (scroll up zooms out, as in ImageScope)"),
             QString(), "view/invertWheel", false);

    auto* slides = new QGroupBox(tr("Slides"));
    auto* slidesLayout = new QVBoxLayout(slides);
    addCheck(slidesLayout, tr("Reopen the slides that were open when OpenScope was closed"),
             tr("Off: OpenScope starts with no slides open."), "gallery/reopen", false);
    {
        auto* row = new QHBoxLayout;
        row->addWidget(new QLabel(tr("Label orientation:")));
        auto* labels = new QComboBox;
        labels->addItem(tr("As the format stores it"), QStringLiteral("format"));
        labels->addItem(tr("Detect automatically"), QStringLiteral("detect"));
        labels->setToolTip(tr("As stored: labels are shown as the slide file keeps them, turned only where the format "
                              "is known to store them turned (MIRAX: upside down).\n"
                              "Detect: a small built-in model finds the turn that makes the text read upright; "
                              "when it isn't sure, the format's rule is used."));
        labels->setCurrentIndex(QSettings().value("labels/orientation").toString() == QLatin1String("detect") ? 1 : 0);
        connect(labels, &QComboBox::currentIndexChanged, this, [this, labels] {
            QSettings().setValue("labels/orientation", labels->currentData());
            m_gallery->reloadAll();
        });
        row->addWidget(labels, 1);
        slidesLayout->addLayout(row);
    }

    auto* perf = new QGroupBox(tr("Performance"));
    auto* perfLayout = new QFormLayout(perf);
    auto* cache = new QComboBox;
    for (int mb : {512, 1024, 1536, 2048, 4096})
        cache->addItem(mb < 1024 ? tr("%1 MB").arg(mb) : tr("%1 GB").arg(mb / 1024.0), mb);
    cache->setCurrentIndex(qMax(0, cache->findData(QSettings().value("view/gpuCacheMB", 1536).toInt())));
    cache->setToolTip(tr("GPU memory for decoded tiles before the least recently used are dropped (default 1.5 GB). "
                         "It's held under what the GPU can use without stalling."));
    // Said when the GPU's memory holds the cache under the preference.
    auto* capped = new QLabel;
    capped->setWordWrap(true);
    capped->setStyleSheet(QStringLiteral("QLabel { color: palette(placeholder-text); }"));
    auto showCap = [this, capped] {
        const quint64 pref = m_view->gpuPreference(), inEffect = m_view->gpuBudget();
        capped->setVisible(inEffect < pref);
        capped->setText(tr("Limited to %1 MB now by this GPU's memory.").arg(inEffect >> 20));
    };
    showCap();
    connect(cache, &QComboBox::currentIndexChanged, this, [this, cache, showCap] {
        QSettings().setValue("view/gpuCacheMB", cache->currentData().toInt());
        applySettings();
        showCap();
    });
    perfLayout->addRow(tr("GPU tile cache:"), cache);
    perfLayout->addRow(QString(), capped);
    {
        // DICOM frame indexes on disk: on by default (main.cpp applies it at
        // startup).
        auto* keep = new QCheckBox(tr("Keep DICOM tile indexes on disk"));
        keep->setToolTip(tr("A DICOM slide stored without an offset table has to be read through once to find its "
                            "tiles: seconds, or a minute for a large slide on a slow disk. With this on, that's done "
                            "once per slide, not at every open.\n"
                            "The index is kept in %1, shared with other wsireader tools. It holds no file names or "
                            "slide identifiers, only their hashes.")
                             .arg(QDir::toNativeSeparators(Slide::indexCacheFolder())));
        keep->setChecked(QSettings().value("slides/dicomIndexCache", true).toBool());
        auto* used = new QLabel;
        auto showUsed = [used] {
            used->setText(tr("%1 used").arg(QLocale().formattedDataSize(Slide::indexCacheBytes())));
        };
        showUsed();
        auto* clear = new QPushButton(tr("Clear"));
        clear->setToolTip(tr("Forget every kept index. Slides without an offset table are read through again when "
                             "they're next shown."));
        connect(keep, &QCheckBox::toggled, this, [this, keep](bool on) {
            QString err;
            if (!Slide::setIndexCacheOnDisk(on, &err)) {
                QMessageBox::warning(this, tr("DICOM tile indexes"), tr("Couldn't use the cache folder: %1").arg(err));
                const QSignalBlocker block(keep);
                keep->setChecked(false);
                on = false;
            }
            QSettings().setValue("slides/dicomIndexCache", on);
        });
        connect(clear, &QPushButton::clicked, this, [showUsed] {
            Slide::clearIndexCache();
            showUsed();
        });
        auto* row = new QHBoxLayout;
        row->addWidget(used);
        row->addStretch(1);
        row->addWidget(clear);
        perfLayout->addRow(keep);
        perfLayout->addRow(QString(), row);
    }

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    auto* layout = new QVBoxLayout(&dlg);
    layout->addWidget(nav);
    layout->addWidget(slides);
    layout->addWidget(perf);
    auto* note = new QLabel(tr("Changes apply immediately."));
    note->setEnabled(false);
    layout->addWidget(note);
    layout->addWidget(buttons);
    dlg.exec();
}

void MainWindow::setObjective(double mag) {
    Slide* s = m_view->slide();
    if (!s || s->magnification() <= 0) return;
    m_view->zoomTo(mag / s->magnification(), QPointF(m_view->width() / 2.0, m_view->height() / 2.0));
}

void MainWindow::stepObjective(int dir) {
    Slide* s = m_view->slide();
    if (!s || s->magnification() <= 0) return;
    // Relative to where the zoom is heading, so quick presses keep stepping.
    const double cur = s->magnification() * m_view->targetScale();
    if (dir > 0) {
        for (double m : kObjectives)
            if (m > cur * 1.02) return setObjective(m);
    } else {
        for (auto it = std::rbegin(kObjectives); it != std::rend(kObjectives); ++it)
            if (*it < cur / 1.02) return setObjective(*it);
    }
}

void MainWindow::openDialog() {
    QString dir = m_view->slide() ? QFileInfo(m_view->slide()->path()).absolutePath() : QString();
    const QStringList paths = QFileDialog::getOpenFileNames(
        this, tr("Open Slides"), dir,
        tr("Whole-slide images (*.svs *.ndpi *.tif *.tiff *.bif *.scn *.mrxs *.dcm *.dzi *.szi *.iris);;All files (*)"));
    openPaths(paths);
}

// Several at once (the Open dialog, a drop): folders add their slides, and
// the slides join the open slides; the first one is shown.
void MainWindow::openPaths(const QStringList& paths) {
    QString first;
    for (const QString& p : paths) {
        const QFileInfo fi(p);
        if (fi.isDir() && !slidefolder::isSlideFolder(p)) {
            openSlide(p);  // a folder of slides: adds them (or tries it as a slide)
            continue;
        }
        if (first.isEmpty()) first = p;
        else m_gallery->addSlides({p});
    }
    if (!first.isEmpty()) openSlide(first);
}

// A folder of slides (the gallery), or a slide stored as a folder (a DICOM
// series); openSlide tells them apart.
void MainWindow::openFolderDialog() {
    QString dir = m_view->slide() ? QFileInfo(m_view->slide()->path()).absolutePath() : QSettings().value("gallery/folder").toString();
    const QString path = QFileDialog::getExistingDirectory(this, tr("Open Folder (slides, or a DICOM series)"), dir);
    if (!path.isEmpty()) openSlide(path);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* e) {
    QStringList paths;
    for (const QUrl& u : e->mimeData()->urls())
        if (u.isLocalFile()) paths << u.toLocalFile();
    openPaths(paths);
}

void MainWindow::showInfo() {
    if (const Slide* s = m_view->slide()) showInfo(*s);
}

void MainWindow::showInfoFor(const QString& path) {
    const Slide* shown = m_view->slide();
    if (shown && QFileInfo(shown->path()) == QFileInfo(path)) {
        showInfo(*shown);
        return;
    }
    // A slide not on screen: opened just for this (milliseconds to a few
    // tenths of a second).
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    QString err;
    std::unique_ptr<Slide> s = Slide::open(path, &err);
    QGuiApplication::restoreOverrideCursor();
    if (!s) {
        QMessageBox::warning(this, tr("Slide Info"), tr("Can't open %1:\n%2").arg(QDir::toNativeSeparators(path), err));
        return;
    }
    showInfo(*s);
}

void MainWindow::showInfo(const Slide& slide) {
    SlideInfoDialog dlg(slide, this);
    dlg.exec();
}

void MainWindow::updateStatus() {
    Slide* s = m_view->slide();
    m_closeAct->setEnabled(s);
    m_infoAct->setEnabled(s);
    for (QAction* a : m_annActs) a->setEnabled(s);
    if (m_delAct) m_delAct->setEnabled(s && !m_ann->editableSelection().empty());
    const bool hasMag = s && s->magnification() > 0;
    for (QAction* a : m_magActs) a->setEnabled(hasMag);
    m_magLabel->setText(hasMag ? QStringLiteral("%1×").arg(s->magnification() * m_view->viewport().scale, 0, 'f', 1) : QStringLiteral("--"));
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
        // The scanner's stored thumbnail when it will do (milliseconds), else
        // the overview level shrunk to ~512 px.
        // A fluorescence slide: its channels' composite, as they're shown.
        QImage thumb = s->isFluorescence() ? s->compositeImage(512) : s->storedThumbnail(512);
        if (thumb.isNull()) thumb = s->overviewImage(512, cancel.get());
        if (*cancel) return;
        QMetaObject::invokeMethod(self, [self, thumb, cancel] {
            if (!self || *cancel) return;
            self->m_view->setNavigatorImage(thumb);
            // A fluorescence slide's card follows its channels too.
            const Slide* s = self->m_view->slide();
            if (s && s->isFluorescence() && !thumb.isNull()) {
                const int rot = self->m_view->rotation();
                self->m_gallery->setThumbnail(s->path(), rot ? thumb.transformed(QTransform().rotate(rot)) : thumb);
            }
        }, Qt::QueuedConnection);
    });
}

void MainWindow::flushChannels() {
    if (!m_channelsTimer || !m_channelsTimer->isActive()) return;
    m_channelsTimer->stop();
    if (const Slide* s = m_view->slide()) channelsettings::save(m_slideKey, *s);
}

void MainWindow::startIndexing() {
    stopIndexing();
    const std::shared_ptr<Slide> slide = m_view->sharedSlide();
    if (!slide) return;
    // The Gallery's job on this same slide would walk it a second time (each
    // open slide has its own index): this one takes over.
    if (!m_preIndexing.isEmpty() && QFileInfo(m_preIndexing) == QFileInfo(slide->path())) stopPreIndex();
    auto cancel = std::make_shared<std::atomic<int32_t>>(0);
    m_indexCancel = cancel;
    const QString path = slide->path();
    QPointer<MainWindow> self(this);
    // Holds the slide while it runs; stopIndexing ends it within milliseconds.
    QThreadPool::globalInstance()->start([self, slide, cancel, path] {
        const bool done = slide->indexLevels(cancel.get());
        const bool failed = done && slide->indexFailed();
        QMetaObject::invokeMethod(qApp, [self, cancel, path, done, failed] {
            if (!self || self->m_indexCancel != cancel) return;  // stopped, or another slide's since
            self->m_indexCancel.reset();
            if (done) self->indexFinished(path, failed);
            self->schedulePreIndex();
        }, Qt::QueuedConnection);
    });
}

void MainWindow::stopIndexing() {
    if (m_indexCancel) *m_indexCancel = 1;
    m_indexCancel.reset();
}

void MainWindow::schedulePreIndex() {
    updateIndexStatus();
    if (m_benchLayout || !m_preIndexing.isEmpty() || m_indexCancel) return;  // one at a time; the shown slide first
    const Slide* shown = m_view->slide();
    QString next;
    for (const QString& p : m_gallery->slidesToIndex()) {
        if (shown && QFileInfo(p) == QFileInfo(shown->path())) continue;  // startIndexing's
        next = p;
        break;
    }
    if (next.isEmpty()) return;
    auto cancel = std::make_shared<std::atomic<int32_t>>(0);
    m_preCancel = cancel;
    m_preIndexing = next;
    QPointer<MainWindow> self(this);
    QThreadPool::globalInstance()->start([self, cancel, next] {
        bool done = false, failed = false;
        QString err;
        if (*cancel == 0) {
            if (const std::unique_ptr<Slide> s = Slide::open(next, &err)) {
                done = s->indexLevels(cancel.get());
                failed = done && s->indexFailed();
            } else {
                done = failed = true;  // its card says why it won't open
            }
        }
        QMetaObject::invokeMethod(qApp, [self, cancel, next, done, failed] {
            if (!self || self->m_preCancel != cancel) return;  // stopped
            self->m_preCancel.reset();
            self->m_preIndexing.clear();
            if (done) self->indexFinished(next, failed);
            self->schedulePreIndex();
        }, Qt::QueuedConnection);
    });
}

void MainWindow::stopPreIndex() {
    if (m_preCancel) *m_preCancel = 1;
    m_preCancel.reset();
    m_preIndexing.clear();
    // What's left starts again from the Gallery's events (or the shown
    // slide's indexing finishing); not here, where the card may be going.
}

void MainWindow::indexFinished(const QString& path, bool failed) {
    if (m_gallery->indexState(path) == SlideGallery::IndexNeeded) ++m_indexDone;
    m_gallery->setIndexState(path, failed ? SlideGallery::IndexFailed : SlideGallery::IndexDone);
    const Slide* shown = m_view->slide();
    if (failed && shown && QFileInfo(shown->path()) == QFileInfo(path))
        statusBar()->showMessage(tr("Couldn't find where all of this slide's tiles are: the file may be damaged, or "
                                    "couldn't be read. Some tiles may not load; close and reopen it to try again."),
                                 15000);
}

void MainWindow::updateIndexStatus() {
    if (!m_indexLabel) return;
    const int left = int(m_gallery->slidesToIndex().size());
    if (left == 0) {
        m_indexDone = 0;
        m_indexLabel->hide();
        return;
    }
    m_indexLabel->setText(tr("Indexing slide %1 of %2…").arg(m_indexDone + 1).arg(m_indexDone + left));
    m_indexLabel->setMinimumWidth(m_indexLabel->sizeHint().width());  // not cut short by the other labels
    m_indexLabel->show();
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
    m_view->paintSlideLayer = [this](QPainter& p, const QRectF& r, double scale, int rot) { paintAnnotations(p, *m_ann, r, scale, rot); };
    m_view->slideLayerHasContent = [this](const QRectF& r) { return m_ann->anyVisibleIn(r); };
    connect(m_ann, &AnnotationModel::changed, m_view, [this](QRectF area) { m_view->invalidateSlideLayer(area); });

    // Autosave a moment after the last change (and when the slide closes).
    m_autosaveTimer = new QTimer(this);
    m_autosaveTimer->setSingleShot(true);
    m_autosaveTimer->setInterval(1500);
    connect(m_autosaveTimer, &QTimer::timeout, this, &MainWindow::saveNow);
    connect(m_ann, &AnnotationModel::modified, this, [this] {
        if (m_autosave && !m_restoring && m_view->slide()) m_autosaveTimer->start();
    });

    QUndoStack* undo = m_ann->undoStack();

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
        const std::vector<FeatureId> ids = m_ann->editableSelection();
        if (!ids.empty()) m_ann->remove(ids, ids.size() == 1 ? tr("Delete annotation") : tr("Delete %1 annotations").arg(ids.size()));
    });
    delAct->setShortcut(QKeySequence::Delete);
    delAct->setShortcutContext(Qt::WidgetWithChildrenShortcut);  // the view handles its own Delete
    delAct->setEnabled(false);
    connect(m_ann, &AnnotationModel::selectionChanged, delAct, [this] { m_delAct->setEnabled(m_view->slide() && !m_ann->editableSelection().empty()); });
    edit->addSeparator();
    SelectEditor* ed = m_tool->editor();
    QAction* cutAct = edit->addAction(faIcon(QStringLiteral("scissors")), tr("Cu&t"), ed, &SelectEditor::cut);
    cutAct->setShortcut(QKeySequence::Cut);
    QAction* copyAct = edit->addAction(faIcon(QStringLiteral("copy")), tr("&Copy"), ed, &SelectEditor::copy);
    copyAct->setShortcut(QKeySequence::Copy);
    QAction* pasteAct = edit->addAction(faIcon(QStringLiteral("paste")), tr("&Paste"), ed, &SelectEditor::paste);
    pasteAct->setShortcut(QKeySequence::Paste);
    QAction* dupAct = edit->addAction(faIcon(QStringLiteral("clone")), tr("D&uplicate"), ed, &SelectEditor::duplicate);
    dupAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_D));
    QAction* xformAct = edit->addAction(tr("&Transform"), this, [this] {
        m_selectAct->trigger();  // the box belongs to the Select tool
        m_tool->editor()->startTransform();
    });
    xformAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_T));
    xformAct->setToolTip(tr("Scale and rotate the selection (Enter keeps it, Esc puts it back)"));
    m_annActs << cutAct << copyAct << pasteAct << dupAct << xformAct;
    edit->addSeparator();
    QAction* selAllAct = edit->addAction(tr("Select &All"), m_ann, &AnnotationModel::selectAll);
    selAllAct->setShortcut(QKeySequence::SelectAll);
    QAction* selNoneAct = edit->addAction(tr("Select &None"), this, [this] { m_ann->setSelected(0); });
    selNoneAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_A));
    QAction* selInvAct = edit->addAction(tr("&Invert Selection"), m_ann, &AnnotationModel::invertSelection);
    selInvAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I));
    m_annActs << selAllAct << selNoneAct << selInvAct;

    // Annotations menu, and the tools' toolbar (the tools are only there:
    // their keys pick them, and a menu of 25 tools is hard to use)
    QMenu* menu = menuBar()->addMenu(tr("&Annotations"));
    QToolBar* bar = new QToolBar(tr("Annotation tools"), this);
    bar->setObjectName("annotationTools");
    bar->setIconSize(QSize(18, 18));
    addToolBar(Qt::LeftToolBarArea, bar);
    // Tool slots, as in Photoshop: a slot with several versions is one button
    // with a flyout (press and hold, or right-click); it shows the version
    // used last. The slot's key picks that version, or the next one when the
    // slot's tool is already in use.
    auto* group = new QActionGroup(this);
    // The toolbar's state is kept between runs, as in Photoshop: the tool in
    // use, the version each flyout shows and the recent tools (the slide's
    // right-click menu). Under tools/, by each version's English name.
    QHash<QString, QAction*> byName;
    std::vector<std::pair<QString, QToolButton*>> flyouts;  // the slot's key, its button
    using T = AnnotationTool;
    struct Version {
        T::Mode mode;
        bool alt;  // box/lasso: vertices; area tools: subtract
        const char* label;
        const char* icon;
    };
    struct ToolSlot {
        Qt::Key key;
        bool numbered;  // 1-9, in order
        std::vector<Version> versions;
    };
    const std::vector<ToolSlot> toolSlots = {
        {Qt::Key_V, true, {{T::Select, false, QT_TR_NOOP("Select / Pan"), "hand-pointer"}}},
        {Qt::Key_M, false, {{T::BoxSelect, false, QT_TR_NOOP("Box Select"), "select-box"},
                            {T::BoxSelect, true, QT_TR_NOOP("Box Select Vertices"), "select-box-vertices"}}},
        {Qt::Key_O, false, {{T::LassoSelect, false, QT_TR_NOOP("Lasso Select"), "select-lasso"},
                            {T::LassoSelect, true, QT_TR_NOOP("Lasso Select Vertices"), "select-lasso-vertices"}}},
        {Qt::Key_P, true, {{T::Point, false, QT_TR_NOOP("Point"), "location-dot"}}},
        {Qt::Key_L, true, {{T::Line, false, QT_TR_NOOP("Line"), "minus"}}},
        {Qt::Key_A, true, {{T::Arrow, false, QT_TR_NOOP("Arrow"), "arrow-right"}}},
        {Qt::Key_I, false, {{T::Measure, false, QT_TR_NOOP("Measure"), "ruler"}}},
        {Qt::Key_G, true, {{T::Polygon, false, QT_TR_NOOP("Polygon"), "draw-polygon"},
                           {T::Polygon, true, QT_TR_NOOP("Polygon (Subtract)"), "draw-polygon"}}},
        {Qt::Key_R, true, {{T::Rectangle, false, QT_TR_NOOP("Rectangle"), "rectangle"},
                           {T::Square, false, QT_TR_NOOP("Square"), "square"},
                           {T::Rectangle, true, QT_TR_NOOP("Rectangle (Subtract)"), "rectangle"},
                           {T::Square, true, QT_TR_NOOP("Square (Subtract)"), "square"}}},
        {Qt::Key_C, true, {{T::Circle, false, QT_TR_NOOP("Circle"), "circle"},
                           {T::Ellipse, false, QT_TR_NOOP("Ellipse"), "ellipse"},
                           {T::Circle, true, QT_TR_NOOP("Circle (Subtract)"), "circle"},
                           {T::Ellipse, true, QT_TR_NOOP("Ellipse (Subtract)"), "ellipse"}}},
        {Qt::Key_F, true, {{T::Freehand, false, QT_TR_NOOP("Freehand"), "pen"},
                           {T::Freehand, true, QT_TR_NOOP("Freehand (Subtract)"), "pen"}}},
        {Qt::Key_B, true, {{T::Brush, false, QT_TR_NOOP("Brush"), "paintbrush"},
                           {T::Eraser, false, QT_TR_NOOP("Eraser"), "eraser"},
                           {T::Nudge, false, QT_TR_NOOP("Nudge Border"), "hand"}}},
        {Qt::Key_W, false, {{T::Wand, false, QT_TR_NOOP("Magic Wand"), "wand-magic-sparkles"},
                            {T::Wand, true, QT_TR_NOOP("Magic Wand (Subtract)"), "wand-magic-sparkles"},
                            {T::SmartOutline, false, QT_TR_NOOP("Smart Outline"), "object-ungroup"},
                            {T::SmartOutline, true, QT_TR_NOOP("Smart Outline (Subtract)"), "object-ungroup"}}},
        {Qt::Key_X, false, {{T::Extract, false, QT_TR_NOOP("Extract Region"), "crop-simple"}}},
    };
    int number = 0;
    for (const ToolSlot& slot : toolSlots) {
        QList<QKeySequence> keys{QKeySequence(slot.key)};
        if (slot.numbered) keys << QKeySequence(Qt::Key_1 + number++);
        QStringList keyText;
        for (const QKeySequence& k : keys) keyText << k.toString(QKeySequence::NativeText);
        QList<QAction*> acts;
        for (const Version& v : slot.versions) {
            const bool select = v.mode == T::BoxSelect || v.mode == T::LassoSelect;
            QAction* a = group->addAction(faIcon(QLatin1String(v.icon), v.alt && !select), tr(v.label));
            a->setCheckable(true);
            setTip(a, keyText.join(QStringLiteral(", ")));
            const T::Mode mode = v.mode;
            const bool alt = v.alt;
            connect(a, &QAction::triggered, this, [this, mode, alt, select] {
                m_tool->setVertexMode(select && alt);
                m_tool->setSubtract(!select && alt);
                m_tool->setMode(mode);
            });
            m_annActs << a;
            m_toolKeys.insert(a, keyText.first());  // the letter, as Select / Pan's item shows V
            a->setData(QLatin1String(v.label));
            if (v.mode != T::Extract) byName.insert(QLatin1String(v.label), a);  // not an annotation tool: not kept
            acts << a;
        }
        QToolButton* button = nullptr;
        if (slot.versions[0].mode == T::Extract) {
            // A tool (it takes a drag, and unpicks the others), but not an
            // annotation one: on the main toolbar.
            m_mainBar->insertAction(m_slideToolsEnd, acts[0]);
        } else if (acts.size() == 1) {
            bar->addAction(acts[0]);
        } else {
            button = new QToolButton(bar);
            auto* flyout = new QMenu(button);
            flyout->addActions(acts);
            button->setMenu(flyout);
            button->setPopupMode(QToolButton::DelayedPopup);  // the style draws the corner triangle
            button->setDefaultAction(acts[0]);
            button->setAutoRaise(true);
            button->setIconSize(bar->iconSize());
            button->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(button, &QWidget::customContextMenuRequested, button, &QToolButton::showMenu);
            for (QAction* a : acts) connect(a, &QAction::triggered, button, [button, a] { button->setDefaultAction(a); });
            bar->addWidget(button);
            flyouts.emplace_back(QKeySequence(slot.key).toString(QKeySequence::PortableText), button);
        }
        QAction* key = new QAction(this);
        key->setShortcuts(keys);
        connect(key, &QAction::triggered, this, [group, acts, button] {
            const qsizetype i = acts.indexOf(group->checkedAction());
            QAction* next = i >= 0 ? acts[(i + 1) % acts.size()] : button ? button->defaultAction() : acts[0];
            next->trigger();
        });
        addAction(key);
        m_annActs << key;
        if (slot.versions[0].mode == T::Select) {
            m_selectAct = acts[0];
            m_selectAct->setChecked(true);
        }
    }
    // However a tool is picked (toolbar, flyout, key, the slide's menu).
    m_recentTools = RecentTools<QAction*>(m_selectAct);
    connect(group, &QActionGroup::triggered, this, [this, flyouts, byName](QAction* a) {
        m_recentTools.used(a);
        QSettings st;
        // Extract Region isn't kept: Select / Pan, which it goes back to.
        st.setValue(QStringLiteral("tools/current"), byName.contains(a->data().toString()) ? a->data() : m_selectAct->data());
        // (The button may not have taken `a` yet: which of its signals comes first is unsaid.)
        for (const auto& [key, button] : flyouts)
            st.setValue(QStringLiteral("tools/flyout/") + key, (button->menu()->actions().contains(a) ? a : button->defaultAction())->data());
        QStringList recent;
        for (QAction* r : m_recentTools.list())
            if (byName.contains(r->data().toString())) recent << r->data().toString();
        st.setValue(QStringLiteral("tools/recent"), recent);
    });
    bar->addSeparator();
    for (QAction* a : {undoAct, redoAct, delAct}) setTip(a);
    bar->addActions({undoAct, redoAct, delAct});
    // Operations act on the selected shapes or, with none, on the layers
    // selected in the Layers panel; the menu's title says which.
    auto opsOperands = [this] {
        if (!m_ann->selection().empty()) return m_ann->selection();
        std::vector<FeatureId> ids;
        for (LayerId uid : m_layersPanel->selectedLayers())
            if (const Layer* l = m_ann->layer(uid)) ids.insert(ids.end(), l->features.begin(), l->features.end());
        return ids;
    };
    QMenu* opsMenu = operationsMenu(menu, tr("&Operations"), opsOperands);
    menu->addMenu(opsMenu);
    m_annActs << opsMenu->menuAction();
    QAction* tissueAct = menu->addAction(tr("Find &Tissue…"), this, &MainWindow::findTissue);
    tissueAct->setStatusTip(tr("Outline the tissue (or the glass around it) on the whole slide"));
    m_annActs << tissueAct;
    connect(menu, &QMenu::aboutToShow, this, [this, opsMenu] {
        QString target;
        if (m_ann->selection().empty()) {
            QStringList names;
            for (LayerId uid : m_layersPanel->selectedLayers())
                if (const Layer* l = m_ann->layer(uid)) names << l->name;
            if (names.size() == 1) target = tr(" (Layer “%1”)").arg(names[0]);
            else if (names.size() > 1) target = tr(" (%1 Layers)").arg(names.size());
        }
        opsMenu->setTitle(tr("&Operations") + target);
    });
    // Set Class: Ctrl+0 for none, Ctrl+1-9 for the first nine classes.
    m_classMenu = menu->addMenu(tr("Set &Class"));
    m_annActs << m_classMenu->menuAction();
    auto rebuildClassMenu = [this] {
        m_classMenu->clear();
        auto add = [this](const QString& name, const QString& label, const QColor& c, int key) {
            QPixmap px(12, 12);
            px.fill(c.isValid() ? c : Qt::transparent);
            QAction* a = m_classMenu->addAction(QIcon(px), label, this, [this, name] {
                m_ann->setClassOf(m_ann->editableSelection(), name, name.isEmpty() ? tr("Clear class") : tr("Set class"));
            });
            if (key >= 0) a->setShortcut(QKeySequence(Qt::CTRL | Qt::Key(Qt::Key_0 + key)));
        };
        add(QString(), tr("Unclassified"), QColor(), 0);
        m_classMenu->addSeparator();
        const auto& classes = m_ann->classes();
        for (size_t i = 0; i < classes.size(); ++i) add(classes[i].name, classes[i].name, classes[i].color, i < 9 ? int(i) + 1 : -1);
        if (!classes.empty()) m_classMenu->addSeparator();
        m_classMenu->addAction(tr("&New Class…"), this, [this] {
            // Names used on other slides are offered, with their colors.
            QStringList names;
            for (auto it = m_ann->rememberedColors().cbegin(); it != m_ann->rememberedColors().cend(); ++it)
                if (!m_ann->pathClass(it.key())) names << it.key();
            names.sort(Qt::CaseInsensitive);
            bool ok = false;
            const QString name = QInputDialog::getItem(this, tr("New Class"), tr("Name:"), names, -1, true, &ok).trimmed();
            if (!ok || name.isEmpty()) return;
            m_ann->ensureClass(name);
            if (!m_ann->editableSelection().empty()) m_ann->setClassOf(m_ann->editableSelection(), name, tr("Set class"));
        });
    };
    connect(m_ann, &AnnotationModel::classesChanged, this, rebuildClassMenu);
    // Each slide has its own class list (saved with its annotations); the app
    // remembers a color per class name, so a class keeps its color on the
    // next slide.
    {
        QSettings st;
        st.remove("annotations/classes");  // an app-wide list, before classes were per slide
        QHash<QString, QColor> remembered;
        const QVariantMap saved = st.value("annotations/classColors").toMap();
        for (auto it = saved.cbegin(); it != saved.cend(); ++it) remembered.insert(it.key(), QColor(it.value().toString()));
        m_ann->setRememberedColors(remembered);
    }
    connect(m_ann, &AnnotationModel::classesChanged, this, [this] {
        QHash<QString, QColor> remembered = m_ann->rememberedColors();
        bool grew = false;
        for (const PathClass& c : m_ann->classes())
            if (c.color.isValid() && remembered.value(c.name) != c.color) {
                remembered.insert(c.name, c.color);
                grew = true;
            }
        if (!grew) return;
        m_ann->setRememberedColors(remembered);
        QVariantMap out;
        for (auto it = remembered.cbegin(); it != remembered.cend(); ++it) out.insert(it.key(), it.value().name());
        QSettings().setValue("annotations/classColors", out);
    });
    menu->addSeparator();
    m_annActs << menu->addAction(tr("&Import…"), this, &MainWindow::importAnnotations);
    QMenu* exportMenu = menu->addMenu(tr("&Export"));
    for (const annio::FormatInfo& f : annio::exportFormats())
        exportMenu->addAction(f.label, this, [this, format = f.format] { exportAnnotations(format); });
    m_annActs << exportMenu->menuAction();
    m_sidecarAct = menu->addAction(tr("&Load Files Beside Slides"));
    m_sidecarAct->setCheckable(true);
    m_sidecarAct->setChecked(QSettings().value("annotations/loadSidecars", true).toBool());
    m_sidecarAct->setToolTip(tr("When a slide with no saved annotations opens, load the annotation file beside it "
                                "(an ImageScope .xml, an NDP.view .ndpa, a .geojson)"));
    connect(m_sidecarAct, &QAction::toggled, this, [](bool on) { QSettings().setValue("annotations/loadSidecars", on); });
    menu->addSeparator();
    m_annActs << menu->addAction(tr("&New Layer"), this, [this] { m_layersPanel->newLayer(); });
    m_annActs << menu->addAction(tr("&Clear All…"), this, [this] {
        if (m_ann->featureCount() &&
            QMessageBox::question(this, tr("Clear annotations"), tr("Remove all %1 annotations? This can't be undone.").arg(m_ann->featureCount())) == QMessageBox::Yes)
            m_ann->clear();
    });

    // Layers and Classes docks.
    auto mpp = [this] {
        const Slide* s = m_view->slide();
        return s ? QPointF(s->mppX(), s->mppY()) : QPointF();
    };
    m_layersPanel = new LayersPanel(m_ann);
    m_layersPanel->mpp = mpp;
    m_layersPanel->layerOperations = [this](QWidget* parent, LayerId uid) {
        return operationsMenu(parent, tr("&Operations on Layer"), [this, uid] {
            const Layer* layer = m_ann->layer(uid);
            return layer ? layer->features : std::vector<FeatureId>{};
        });
    };
    m_layerDock = new QDockWidget(tr("Layers"), this);
    m_layerDock->setObjectName("layers");
    m_layerDock->setWidget(m_layersPanel);
    addDockWidget(Qt::RightDockWidgetArea, m_layerDock);
    m_classesPanel = new ClassesPanel(m_ann);
    m_classesPanel->mpp = mpp;
    m_classesDock = new QDockWidget(tr("Classes"), this);
    m_classesDock->setObjectName("classes");
    m_classesDock->setWidget(m_classesPanel);
    addDockWidget(Qt::RightDockWidgetArea, m_classesDock);
    rebuildClassMenu();

    // Properties dock: the selection's name, class, layer, color, lock and
    // measurements.
    m_props = new PropertiesPanel(m_ann);
    m_props->mpp = mpp;
    m_propsDock = new QDockWidget(tr("Properties"), this);
    m_propsDock->setObjectName("properties");
    m_propsDock->setWidget(m_props);
    addDockWidget(Qt::RightDockWidgetArea, m_propsDock);

    // Channels dock: a fluorescence slide's channels (shown when one opens).
    m_channelsPanel = new ChannelsPanel;
    m_channelsDock = new QDockWidget(tr("Channels"), this);
    m_channelsDock->setObjectName("channels");
    m_channelsDock->setWidget(m_channelsPanel);
    addDockWidget(Qt::RightDockWidgetArea, m_channelsDock);
    m_channelsDock->hide();
    m_channelsTimer = new QTimer(this);
    m_channelsTimer->setSingleShot(true);
    m_channelsTimer->setInterval(400);
    connect(m_channelsPanel, &ChannelsPanel::displayChanged, this, [this] {
        m_view->channelsChanged();
        m_channelsTimer->start();
    });
    // Values under the pointer, read on a worker; both readers let go of a
    // slide before it's replaced or closed.
    m_probe = new ChannelProbe(this);
    connect(m_view, &SlideView::slideAboutToChange, this, [this] {
        m_probe->setSlide(nullptr);
        m_channelsPanel->setSlide(nullptr);
    });
    connect(m_view, &SlideView::cursorMoved, this, [this](QPointF p) {
        if (m_view->slide() && m_view->slide()->isFluorescence()) m_probe->request(p, m_view->targetLevel());
    });
    connect(m_probe, &ChannelProbe::values, this, [this](QPointF, int, const QVector<double>& v) {
        m_channelsPanel->setPointerValues(v);
        const Slide* s = m_view->slide();
        if (!s || !s->isFluorescence() || v.size() != int(s->channels().size())) {
            m_channelLabel->clear();
            return;
        }
        // The visible channels, in the panel's order: the first four, then a count.
        QStringList parts, all;
        for (const ChannelDisplay& d : s->display()) {
            if (!d.visible || d.channel >= v.size() || std::isnan(v[d.channel])) continue;
            const QString name = s->channels()[size_t(d.channel)].name.isEmpty() ? tr("Ch %1").arg(d.channel + 1) : s->channels()[size_t(d.channel)].name;
            const QString item = QStringLiteral("%1 %2").arg(name).arg(v[d.channel], 0, 'f', 0);
            all << item;
            if (parts.size() < 4) parts << item;
        }
        QString text = parts.join(QStringLiteral(" · "));
        if (all.size() > parts.size()) text += tr("  +%1").arg(all.size() - parts.size());
        m_channelLabel->setText(text);
        m_channelLabel->setToolTip(all.join(QLatin1Char('\n')));
    });
    connect(m_channelsTimer, &QTimer::timeout, this, [this] {
        if (const Slide* s = m_view->slide()) channelsettings::save(m_slideKey, *s);
        stopThumbnail();
        startThumbnail();
    });
    QMenu* viewMenu = menuBar()->actions()[1]->menu();
    // Tool options: beside the main toolbar, shown only for tools with
    // settings. (In a row of its own, the canvas would jump by a toolbar's
    // height whenever a tool with settings came or went.)
    m_toolOptions = new ToolOptionsBar(m_tool, m_view, this);
    m_toolOptions->setIconSize(QSize(18, 18));
    addToolBar(Qt::TopToolBarArea, m_toolOptions);
    m_toolOptionsAct = viewMenu->addAction(tr("&Tool Options"));
    m_toolOptionsAct->setCheckable(true);
    m_toolOptionsAct->setChecked(QSettings().value("view/toolOptions", true).toBool());
    connect(m_toolOptionsAct, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue("view/toolOptions", on);
        updateToolOptions();
    });
    connect(m_tool, &AnnotationTool::modeChanged, this, &MainWindow::updateToolOptions);
    connect(m_tool, &AnnotationTool::extractRegionDrawn, this, [this](const QRectF& r) { extractRegion(r.toAlignedRect()); });
    // Another slide: the Extract Region / Convert Slide dialog stays (it's
    // closed by the user, or replaced when the tool or menu is used on
    // another slide), but no longer reads this model's annotations, and its
    // outline goes; both come back with its slide (showSlide). First, so
    // its regionChanged can't put the outline back.
    connect(m_view, &SlideView::slideAboutToChange, this, [this] {
        if (m_extract) m_extract->setAnnotations(nullptr);
        m_tool->setExtractRegion({}, {});
    });
    // Esc in a drawing tool drops back to Select: show it on the toolbar.
    connect(m_tool, &AnnotationTool::modeChanged, this, [this](AnnotationTool::Mode mode) {
        if (mode == AnnotationTool::Select && m_selectAct && !m_selectAct->isChecked()) {
            m_selectAct->setChecked(true);
            QSettings().setValue(QStringLiteral("tools/current"), m_selectAct->data());
        }
    });
    updateToolOptions();
    // The toolbar as it was left (once the options bar follows the tool).
    {
        QSettings st;
        for (const auto& [key, button] : flyouts)
            if (QAction* a = byName.value(st.value(QStringLiteral("tools/flyout/") + key).toString())) button->setDefaultAction(a);
        const QStringList recent = st.value(QStringLiteral("tools/recent")).toStringList();
        for (auto it = recent.rbegin(); it != recent.rend(); ++it)
            if (QAction* a = byName.value(*it)) m_recentTools.used(a);
        if (QAction* a = byName.value(st.value(QStringLiteral("tools/current")).toString())) {
            // The tools are off until a slide is shown, so on for this.
            const bool on = a->isEnabled();
            a->setEnabled(true);
            a->trigger();
            a->setEnabled(on);
        }
    }
    viewMenu->addAction(m_layerDock->toggleViewAction());
    viewMenu->addAction(m_classesDock->toggleViewAction());
    viewMenu->addAction(m_propsDock->toggleViewAction());
    viewMenu->addAction(m_channelsDock->toggleViewAction());
    refreshLayers();

    // Right-click on the slide: Select / Pan first (to put down a drawing
    // tool quickly) and the last tool used (to pick it up again), then edit
    // commands and operations on the selection (a shape right-clicked
    // outside the selection becomes it).
    auto* viewMenuCtx = new QMenu(this);
    // Its own action, not the toolbar's checkable one, so it shows no check
    // box; the key is only shown (V is handled by the tool slot's action).
    QAction* handAct = viewMenuCtx->addAction(faIcon(QStringLiteral("hand-pointer")),
                                              tr("Select / Pan") + QStringLiteral("\tV"), this,
                                              [this] { if (m_selectAct) m_selectAct->trigger(); });
    connect(viewMenuCtx, &QMenu::aboutToShow, handAct,
            [this, handAct] { handAct->setEnabled(m_tool->mode() != AnnotationTool::Select); });
    // Then the tool used last, other than Select / Pan and the current one:
    // back to it in one click. Picked through its own toolbar action, so the
    // flyout, the options bar and the check mark follow.
    QAction* recentAct = viewMenuCtx->addAction(QString());
    recentAct->setObjectName(QStringLiteral("recentTool"));
    connect(recentAct, &QAction::triggered, this, [this, recentAct] {
        if (auto* a = recentAct->data().value<QAction*>()) a->trigger();
    });
    connect(viewMenuCtx, &QMenu::aboutToShow, recentAct, [this, recentAct] {
        QAction* current = m_selectAct ? m_selectAct->actionGroup()->checkedAction() : nullptr;
        QAction* a = m_recentTools.offer(current);
        recentAct->setVisible(a != nullptr);
        recentAct->setData(QVariant::fromValue(a));
        if (!a) return;
        recentAct->setIcon(a->icon());
        recentAct->setText(a->text() + QLatin1Char('\t') + m_toolKeys.value(a));
        recentAct->setEnabled(a->isEnabled());
    });
    viewMenuCtx->addSeparator();
    viewMenuCtx->addActions({cutAct, copyAct, pasteAct, dupAct, delAct});
    viewMenuCtx->addSeparator();
    viewMenuCtx->addActions({selAllAct, selNoneAct, selInvAct});
    viewMenuCtx->addSeparator();
    viewMenuCtx->addMenu(m_classMenu);
    viewMenuCtx->addMenu(operationsMenu(viewMenuCtx, tr("&Operations"), [this] { return m_ann->selection(); }));
    connect(m_view, &SlideView::contextMenuRequested, this, [this, viewMenuCtx](QPointF win, QPoint global) {
        if (!m_view->slide()) return;
        const FeatureId hit = m_ann->hitTest(m_view->toSlide(win), 6 / m_view->viewport().scale, 1 / m_view->viewport().scale);
        if (hit && !m_ann->isSelected(hit)) m_ann->setSelected(hit);
        m_tool->editor()->noteCursor(win);  // Paste goes here
        viewMenuCtx->exec(global);
    });
}

QMenu* MainWindow::operationsMenu(QWidget* parent, const QString& title, std::function<std::vector<FeatureId>()> operands) {
    auto* m = new QMenu(title, parent);
    m->setToolTipsVisible(true);  // why an item is grayed out
    std::vector<std::pair<QAction*, ops::Op>> acts;
    for (ops::Op op : ops::kAll) {
        QAction* a = m->addAction(ops::name(op));
        connect(a, &QAction::triggered, this, [this, op, operands] { runOperation(op, operands()); });
        acts.emplace_back(a, op);
        if (op == ops::Op::Xor || op == ops::Op::RemoveSmall || op == ops::Op::Simplify || op == ops::Op::SplitByLine) m->addSeparator();
    }
    connect(m, &QMenu::aboutToShow, this, [this, acts, operands] {
        const std::vector<FeatureId> ids = m_view->slide() ? operands() : std::vector<FeatureId>{};
        for (const auto& [a, op] : acts) {
            const QString why = m_view->slide() ? ops::unavailable(*m_ann, ids, op) : tr("Open a slide first");
            a->setEnabled(why.isEmpty());
            a->setToolTip(why);
        }
    });
    return m;
}

void MainWindow::runOperation(ops::Op op, const std::vector<FeatureId>& ids) {
    const Slide* s = m_view->slide();
    if (!s) return;
    ops::Params p;
    p.slide = QRectF(0, 0, s->levels()[0].width, s->levels()[0].height);
    if (ops::needsParams(op) && !askParams(op, &p)) return;
    QString why;
    if (!ops::run(*m_ann, ids, op, p, &why)) statusBar()->showMessage(why, 5000);
}

bool MainWindow::askParams(ops::Op op, ops::Params* p) {
    // Distances in µm when the slide's resolution is known, else in px; the
    // last values are remembered per unit.
    const Slide* s = m_view->slide();
    const double mx = s ? s->mppX() : 0, my = s && s->mppY() > 0 ? s->mppY() : mx;
    const bool um = mx > 0;
    const QString len = um ? QStringLiteral(" µm") : QStringLiteral(" px");
    const QString area = um ? QStringLiteral(" µm²") : QStringLiteral(" px²");
    const QString unitKey = um ? QStringLiteral("_um") : QStringLiteral("_px");
    auto toPx = [&](double v) { return um ? v / ((mx + my) / 2) : v; };
    auto toPx2 = [&](double v) { return um ? v / (mx * my) : v; };

    QString title = ops::name(op);
    title.remove(QLatin1Char('&'));
    title.remove(QStringLiteral("…"));
    QDialog dlg(this);
    dlg.setWindowTitle(title);
    auto* form = new QFormLayout(&dlg);
    QSettings st;
    std::vector<std::pair<QDoubleSpinBox*, QString>> boxes;
    auto spin = [&](const QString& label, const QString& key, double def, double min, const QString& suffix) {
        auto* b = new QDoubleSpinBox;
        b->setRange(min, 1e9);
        b->setDecimals(2);
        b->setSuffix(suffix);
        b->setValue(st.value(QStringLiteral("operations/") + key + unitKey, def).toDouble());
        form->addRow(label, b);
        boxes.emplace_back(b, key);
        return b;
    };
    QDoubleSpinBox *dist = nullptr, *hole = nullptr, *piece = nullptr, *tol = nullptr;
    QComboBox* corners = nullptr;
    switch (op) {
    case ops::Op::Offset:
    case ops::Op::Ring:
        dist = op == ops::Op::Offset ? spin(tr("Distance:"), QStringLiteral("offset"), um ? 10 : 20, -1e9, len)
                                     : spin(tr("Width each side:"), QStringLiteral("ring"), um ? 10 : 20, 0, len);
        if (op == ops::Op::Offset) form->addRow(new QLabel(tr("A negative distance contracts.")));
        corners = new QComboBox;
        corners->addItems({tr("Round"), tr("Square"), tr("Mitered")});
        corners->setCurrentIndex(st.value(QStringLiteral("operations/corners"), 0).toInt());
        form->addRow(tr("Corners:"), corners);
        break;
    case ops::Op::RemoveSmall:
        hole = spin(tr("Holes smaller than:"), QStringLiteral("minHole"), um ? 100 : 400, 0, area);
        piece = spin(tr("Pieces smaller than:"), QStringLiteral("minPiece"), um ? 100 : 400, 0, area);
        break;
    case ops::Op::LineToArea:
        dist = spin(tr("Width:"), QStringLiteral("lineWidth"), um ? 10 : 20, 0, len);
        break;
    case ops::Op::Simplify:
        tol = spin(tr("Tolerance:"), QStringLiteral("tolerance"), um ? 1 : 2, 0, len);
        break;
    default:
        return true;
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(buttons);
    if (dlg.exec() != QDialog::Accepted) return false;
    for (const auto& [b, key] : boxes) st.setValue(QStringLiteral("operations/") + key + unitKey, b->value());
    if (corners) {
        st.setValue(QStringLiteral("operations/corners"), corners->currentIndex());
        p->join = corners->currentIndex() == 1 ? geom::Join::Square : corners->currentIndex() == 2 ? geom::Join::Miter : geom::Join::Round;
    }
    if (dist) p->distance = toPx(dist->value());
    if (hole) p->minHole = toPx2(hole->value());
    if (piece) p->minPiece = toPx2(piece->value());
    if (tol) p->tolerance = toPx(tol->value());
    return true;
}

void MainWindow::refreshLayers() { m_layersPanel->refresh(); }

// A message box listing notes (a reader's issues, a writer's drops): a
// summary, with every one under Show Details.
static void showNotes(QWidget* parent, const QString& title, const QString& text, const QList<annio::Note>& notes) {
    QMessageBox box(QMessageBox::Information, title, text, QMessageBox::Ok, parent);
    box.setInformativeText(annio::summarize(notes));
    box.setDetailedText(annio::details(notes));
    box.exec();
}

void MainWindow::importAnnotations() {
    const QString dir = m_view->slide() ? QFileInfo(m_view->slide()->path()).absolutePath() : QString();
    const QString path = QFileDialog::getOpenFileName(this, tr("Import Annotations"), dir, annio::importFilter());
    if (path.isEmpty()) return;
    QString err;
    QList<annio::Note> issues;
    const bool ok = m_ann->importFile(path, &err, &issues);
    refreshLayers();
    if (!ok) {
        QMessageBox::warning(this, tr("Couldn't import annotations"), err);
        return;
    }
    if (!issues.isEmpty())
        showNotes(this, tr("Imported annotations"),
                  tr("%1 was imported, with %n change(s) or problem(s) along the way:", nullptr, int(issues.size()))
                      .arg(QFileInfo(path).fileName()),
                  issues);
}

void MainWindow::exportAnnotations(annio::Format format) {
    const annio::FormatInfo& info = annio::formatInfo(format);
    const QString slidePath = m_view->slide() ? m_view->slide()->path() : QString();
    const QString base = slidePath.isEmpty() ? QStringLiteral("annotations") : QFileInfo(slidePath).completeBaseName();
    const QString dir = slidePath.isEmpty() ? QString() : QFileInfo(slidePath).absolutePath();
    // NDP.view looks for <slide>.ndpa beside the slide.
    const QString name = format == annio::Format::Ndpa && !slidePath.isEmpty() ? QFileInfo(slidePath).fileName() + QStringLiteral(".ndpa")
                                                                               : base + info.suffix;
    const QString path = QFileDialog::getSaveFileName(this, info.title, QDir(dir).filePath(name), info.filter);
    if (path.isEmpty()) return;
    QString err;
    QList<annio::Note> drops;
    if (!m_ann->exportFile(path, format, &err, &drops)) {
        QMessageBox::warning(this, tr("Couldn't export annotations"), err);
        return;
    }
    if (!drops.isEmpty())
        showNotes(this, info.title,
                  tr("%1 was written, but the format couldn't hold everything (%n item(s) left out):", nullptr, int(drops.size()))
                      .arg(QFileInfo(path).fileName()),
                  drops);
    else
        statusBar()->showMessage(tr("Exported %1").arg(QDir::toNativeSeparators(path)), 5000);
}

void MainWindow::loadSidecars(const QString& slidePath) {
    QStringList loaded;
    int issues = 0;
    for (const QString& p : annio::sidecarsFor(slidePath)) {
        QString err;
        QList<annio::Note> notes;
        if (m_ann->importFile(p, &err, &notes)) {
            loaded << QFileInfo(p).fileName();
            issues += int(notes.size());
        }
    }
    if (loaded.isEmpty()) return;
    refreshLayers();
    statusBar()->showMessage(issues ? tr("Loaded annotations from %1 (%n change(s) or problem(s); use Import to see them)", nullptr, issues)
                                          .arg(loaded.join(QStringLiteral(", ")))
                                    : tr("Loaded annotations from %1").arg(loaded.join(QStringLiteral(", "))),
                             10000);
}

void MainWindow::closeEvent(QCloseEvent* e) {
    flushAutosave();
    saveSession();
    saveLayout();
    e->accept();
}

