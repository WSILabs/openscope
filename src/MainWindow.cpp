#include "MainWindow.h"

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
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

#include "Navigator.h"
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

    m_nav = new Navigator;
    m_navDock = new QDockWidget(tr("Navigator"), this);
    m_navDock->setObjectName("navigator");
    m_navDock->setWidget(m_nav);
    addDockWidget(Qt::RightDockWidgetArea, m_navDock);

    // File
    QMenu* file = menuBar()->addMenu(tr("&File"));
    QAction* openAct = file->addAction(tr("&Open…"), this, &MainWindow::openDialog);
    openAct->setShortcut(QKeySequence::Open);
    m_closeAct = file->addAction(tr("&Close"), this, &MainWindow::closeSlide);
    m_closeAct->setShortcut(QKeySequence::Close);
    file->addSeparator();
    QAction* quitAct = file->addAction(tr("E&xit"), qApp, &QApplication::quit);
    quitAct->setShortcut(QKeySequence::Quit);

    // View
    QMenu* view = menuBar()->addMenu(tr("&View"));
    QAction* fitAct = view->addAction(tr("&Fit to Window"), m_view, &SlideView::fitToWindow);
    fitAct->setShortcut(Qt::Key_Home);
    view->addAction(m_navDock->toggleViewAction());
    m_infoAct = view->addAction(tr("Slide &Info…"), this, &MainWindow::showInfo);
    m_infoAct->setShortcut(Qt::CTRL | Qt::Key_I);
    view->addSeparator();
    m_colorAct = view->addAction(tr("&Color Management (ICC)"));
    m_colorAct->setCheckable(true);
    connect(m_colorAct, &QAction::toggled, this, &MainWindow::setColorManagement);

    // Help
    QMenu* help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("&About"), this, [this] {
        QMessageBox::about(this, tr("About OpenScope"),
                           tr("<b>OpenScope</b> (Qt prototype)<br>Whole-slide image viewer by WSILabs.<br><br>"
                              "Drag to pan, wheel to zoom, Home to fit. Open slides with Ctrl+O or drag and drop."));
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
    connect(m_nav, &Navigator::navigate, m_view, &SlideView::centerOn);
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
    m_navDock->hide();
    m_canvas->setFixedSize(canvas);
    adjustSize();
}

bool MainWindow::openSlide(const QString& path, QString* error) {
    QString err;
    std::unique_ptr<Slide> s = Slide::open(path, &err);
    if (!s) {
        if (error) *error = err;
        else QMessageBox::warning(this, tr("Couldn't open slide"), QStringLiteral("%1\n\n%2").arg(QDir::toNativeSeparators(path), err));
        return false;
    }
    stopThumbnail();
    if (m_colorAct->isChecked()) s->setColorManagement(true);
    m_view->setSlide(std::move(s));
    setWindowTitle(tr("OpenScope (Qt prototype) — %1").arg(QFileInfo(path).fileName()));
    startThumbnail();
    updateStatus();
    return true;
}

void MainWindow::closeSlide() {
    stopThumbnail();
    m_view->setSlide(nullptr);
    m_nav->clear();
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
    const double hw = m_view->width() / 2.0 / v.scale, hh = m_view->height() / 2.0 / v.scale;
    m_nav->setViewRect(QRectF(v.cx - hw, v.cy - hh, 2 * hw, 2 * hh));
}

void MainWindow::startThumbnail() {
    Slide* s = m_view->slide();
    if (!s) return;
    m_nav->setThumbnail({}, s->size());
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
        const QSizeF size = s->size();
        QMetaObject::invokeMethod(self, [self, thumb, size, cancel] {
            if (self && !*cancel) self->m_nav->setThumbnail(thumb, size);
        }, Qt::QueuedConnection);
    });
}

void MainWindow::stopThumbnail() {
    if (m_thumbCancel) *m_thumbCancel = true;
    if (m_thumbThread.joinable()) m_thumbThread.join();
    m_thumbCancel.reset();
}
