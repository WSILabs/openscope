#include "SnapshotDialog.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QVBoxLayout>

#include <cmath>

#include "Annotations.h"
#include "Slide.h"

namespace {
bool isJpeg(const QString& path) {
    const QString s = QFileInfo(path).suffix().toLower();
    return s == QLatin1String("jpg") || s == QLatin1String("jpeg");
}
const QStringList kSuffixes = {QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("bmp")};
}  // namespace

SnapshotDialog::SnapshotDialog(const Slide& slide, const AnnotationModel* annotations, const View& view, QWidget* parent)
    : QDialog(parent), m_slide(slide), m_annotations(annotations), m_view(view) {
    setWindowTitle(tr("Snapshot — %1").arg(QFileInfo(slide.path()).fileName()));
    setAttribute(Qt::WA_DeleteOnClose);
    setModal(true);
    QSettings st;

    // Area.
    m_areaView = new QRadioButton(tr("The view, as on screen"));
    m_areaSlide = new QRadioButton(tr("The whole slide"));
    auto* areas = new QButtonGroup(this);
    areas->addButton(m_areaView);
    areas->addButton(m_areaSlide);
    (st.value("snapshot/area").toString() == QLatin1String("slide") ? m_areaSlide : m_areaView)->setChecked(true);
    m_size = new QComboBox;
    m_size->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    const QSizeF full = slide.size();
    const double mag = slide.magnification();
    const int wantSide = st.value("snapshot/side", 4096).toInt();  // the long side picked last
    int best = 0;
    double bestMiss = 1e300;
    for (double d : snapshot::wholeSlideDownsamples(full)) {
        const snapshot::Request r = snapshot::forWholeSlide(full, d, view.rotation, view.dpr);
        const QSize s = snapshot::turnedSize(r);
        QString text = tr("%1 × %2 px").arg(QLocale().toString(s.width()), QLocale().toString(s.height()));
        if (mag > 0) text += tr("  (%1×)").arg(QLocale().toString(mag / d, 'g', 3));
        m_size->addItem(text, d);
        const double miss = std::abs(std::log(double(std::max(s.width(), s.height())) / wantSide));
        if (miss < bestMiss) {
            bestMiss = miss;
            best = m_size->count() - 1;
        }
    }
    m_size->setCurrentIndex(best);
    m_outSize = new QLabel;
    // What fills the view past the slide's edges.
    m_background = new QComboBox;
    m_background->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_background->addItem(tr("White"), int(snapshot::Background::White));
    m_background->addItem(tr("Dark gray (as in OpenScope)"), int(snapshot::Background::Dark));
    m_background->addItem(tr("Black"), int(snapshot::Background::Black));
    m_background->addItem(tr("Transparent (PNG only)"), int(snapshot::Background::Transparent));
    m_background->setCurrentIndex(std::max(0, m_background->findData(st.value("snapshot/background", 0).toInt())));
    m_background->setToolTip(tr("What fills the picture past the slide's edges"));
    auto* areaBox = new QGroupBox(tr("Area"));
    auto* af = new QFormLayout(areaBox);
    af->addRow(m_areaView);
    af->addRow(m_areaSlide);
    af->addRow(tr("Size:"), m_size);
    af->addRow(tr("Picture:"), m_outSize);
    af->addRow(tr("Background:"), m_background);

    // What's drawn on it.
    m_withAnnotations = new QCheckBox(tr("Annotations"));
    m_withAnnotations->setChecked(st.value("snapshot/annotations", true).toBool());
    m_withAnnotations->setToolTip(tr("The shapes as shown (hidden layers stay hidden; selected shapes aren't highlighted)"));
    m_scaleBar = new QCheckBox(tr("Scale bar"));
    m_scaleBar->setChecked(st.value("snapshot/scaleBar", true).toBool());
    if (slide.mppX() <= 0) {
        m_scaleBar->setChecked(false);
        m_scaleBar->setEnabled(false);
        m_scaleBar->setToolTip(tr("The slide doesn't say its pixel size"));
    }
    // The scale bar's look and length, for pictures going into papers and
    // talks: the plain lines leave room for one's own label over them.
    m_barStyle = new QComboBox;
    m_barStyle->addItem(tr("As shown in OpenScope"), int(snapshot::BarStyle::AsShown));
    m_barStyle->addItem(tr("Black line and length"), int(snapshot::BarStyle::BlackText));
    m_barStyle->addItem(tr("White line and length"), int(snapshot::BarStyle::WhiteText));
    m_barStyle->addItem(tr("Black on a white box"), int(snapshot::BarStyle::WhiteBox));
    m_barStyle->addItem(tr("White on a black box"), int(snapshot::BarStyle::BlackBox));
    m_barStyle->addItem(tr("Black line only (no length)"), int(snapshot::BarStyle::BlackLine));
    m_barStyle->addItem(tr("White line only (no length)"), int(snapshot::BarStyle::WhiteLine));
    m_barStyle->setCurrentIndex(std::max(0, m_barStyle->findData(st.value("snapshot/barStyle", 0).toInt())));
    m_barStyle->setToolTip(tr("The lines alone are exactly the bar's length, with square ends, to put your own label or style over"));
    m_barAuto = new QCheckBox(tr("Automatic"));
    m_barAuto->setChecked(st.value("snapshot/barAuto", true).toBool());
    m_barAuto->setToolTip(tr("1, 2 or 5 × 10ⁿ µm, up to about 160 screen px"));
    m_barLength = new QDoubleSpinBox;
    m_barLength->setRange(0.1, 100000);
    m_barLength->setDecimals(1);
    m_barLength->setSuffix(tr(" µm"));
    m_barLength->setValue(st.value("snapshot/barLength", 100).toDouble());
    // Turning Automatic off starts from the length it had.
    connect(m_barAuto, &QCheckBox::toggled, this, [this](bool on) {
        if (!on) {
            const snapshot::Request r = request();
            if (const double um = snapshot::umPerPx(m_slide, r) * r.uiScale; um > 0) m_barLength->setValue(snapshot::autoLength(um));
        }
        updateState();
    });
    auto* lengthRow = new QHBoxLayout;
    lengthRow->addWidget(m_barAuto);
    lengthRow->addWidget(m_barLength, 1);
    m_barCorner = new QComboBox;
    m_barCorner->addItem(tr("Bottom left"), int(snapshot::Corner::BottomLeft));
    m_barCorner->addItem(tr("Bottom right"), int(snapshot::Corner::BottomRight));
    m_barCorner->addItem(tr("Top left"), int(snapshot::Corner::TopLeft));
    m_barCorner->addItem(tr("Top right"), int(snapshot::Corner::TopRight));
    m_barCorner->setCurrentIndex(std::max(0, m_barCorner->findData(st.value("snapshot/barCorner", 0).toInt())));
    m_barNote = new QLabel;
    auto* withBox = new QGroupBox(tr("Include"));
    auto* wl = new QFormLayout(withBox);
    wl->addRow(m_withAnnotations);
    wl->addRow(m_scaleBar);
    wl->addRow(tr("Style:"), m_barStyle);
    wl->addRow(tr("Length:"), lengthRow);
    wl->addRow(tr("Corner:"), m_barCorner);
    wl->addRow(QString(), m_barNote);

    // File.
    m_output = new QLineEdit;
    m_output->setMinimumWidth(420);
    QString folder = st.value("snapshot/dir").toString();
    if (folder.isEmpty() || !QFileInfo(folder).isDir()) folder = QFileInfo(slide.path()).absolutePath();
    QString suffix = st.value("snapshot/suffix", QStringLiteral("png")).toString();
    if (!kSuffixes.contains(suffix)) suffix = QStringLiteral("png");
    m_output->setText(QDir::toNativeSeparators(snapshot::defaultPath(folder, slide.path(), suffix)));
    connect(m_output, &QLineEdit::textEdited, this, [this] {
        m_outputEdited = true;
        updateState();
    });
    auto* browseBtn = new QPushButton(tr("Output File…"));
    connect(browseBtn, &QPushButton::clicked, this, &SnapshotDialog::browse);
    m_quality = new QSpinBox;
    m_quality->setRange(1, 100);
    m_quality->setValue(st.value("snapshot/quality", 90).toInt());
    m_qualityLabel = new QLabel(tr("JPEG quality:"));
    auto* outRow = new QHBoxLayout;
    outRow->addWidget(browseBtn);
    outRow->addWidget(m_output, 1);
    // The format: the dropdown sets the file's extension, and typing one
    // sets the dropdown.
    m_format = new QComboBox;
    m_format->addItem(tr("PNG"), QStringLiteral("png"));
    m_format->addItem(tr("JPEG"), QStringLiteral("jpg"));
    m_format->addItem(tr("BMP"), QStringLiteral("bmp"));
    m_format->setCurrentIndex(std::max(0, m_format->findData(suffix == QLatin1String("jpeg") ? QStringLiteral("jpg") : suffix)));
    connect(m_format, &QComboBox::activated, this, [this] {
        const QString want = m_format->currentData().toString();
        QString p = m_output->text().trimmed();
        const QFileInfo fi(p);
        const QString cur = fi.suffix().toLower();
        if (cur == want || (want == QLatin1String("jpg") && cur == QLatin1String("jpeg"))) return;
        if (kSuffixes.contains(cur)) p.chop(cur.size() + 1);
        if (!p.isEmpty()) m_output->setText(p + QLatin1Char('.') + want);
        updateState();
    });
    auto* qRow = new QHBoxLayout;
    qRow->addWidget(new QLabel(tr("Format:")));
    qRow->addWidget(m_format);
    qRow->addSpacing(16);
    qRow->addWidget(m_qualityLabel);
    qRow->addWidget(m_quality);
    qRow->addStretch();

    m_progress = new QProgressBar;
    m_progress->setVisible(false);
    m_status = new QLabel;
    m_status->setWordWrap(true);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);

    m_save = new QPushButton(tr("Save"));
    m_save->setDefault(true);
    m_copy = new QPushButton(tr("Copy to Clipboard"));
    m_cancel = new QPushButton(tr("Cancel"));
    m_cancel->setVisible(false);
    m_show = new QPushButton(tr("Show in Folder"));
    m_show->setVisible(false);
    m_close = new QPushButton(tr("Close"));
    connect(m_save, &QPushButton::clicked, this, [this] { start(Target::File); });
    connect(m_copy, &QPushButton::clicked, this, [this] { start(Target::Clipboard); });
    connect(m_cancel, &QPushButton::clicked, this, [this] { m_cancelFlag = true; });
    connect(m_close, &QPushButton::clicked, this, &QDialog::close);
    connect(m_show, &QPushButton::clicked, this, [this] {
        QProcess::startDetached(QStringLiteral("explorer.exe"),
                                {QStringLiteral("/select,"), QDir::toNativeSeparators(QFileInfo(m_lastSaved).absoluteFilePath())});
    });
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(m_save);
    buttons->addWidget(m_copy);
    buttons->addWidget(m_cancel);
    buttons->addStretch();
    buttons->addWidget(m_show);
    buttons->addWidget(m_close);

    auto* boxes = new QHBoxLayout;
    boxes->addWidget(areaBox, 1);
    boxes->addWidget(withBox);
    auto* top = new QVBoxLayout(this);
    top->addLayout(boxes);
    top->addLayout(outRow);
    top->addLayout(qRow);
    top->addWidget(m_progress);
    top->addWidget(m_status);
    top->addLayout(buttons);

    connect(m_areaView, &QRadioButton::toggled, this, &SnapshotDialog::updateState);
    connect(m_size, &QComboBox::currentIndexChanged, this, &SnapshotDialog::updateState);
    connect(m_background, &QComboBox::currentIndexChanged, this, &SnapshotDialog::updateState);
    connect(m_scaleBar, &QCheckBox::toggled, this, &SnapshotDialog::updateState);
    connect(m_barStyle, &QComboBox::currentIndexChanged, this, &SnapshotDialog::updateState);
    connect(m_barLength, &QDoubleSpinBox::valueChanged, this, &SnapshotDialog::updateState);
    connect(m_barCorner, &QComboBox::currentIndexChanged, this, &SnapshotDialog::updateState);
    updateState();
}

SnapshotDialog::~SnapshotDialog() {
    m_cancelFlag = true;
    if (m_worker.joinable()) m_worker.join();
}

snapshot::Request SnapshotDialog::request() const {
    snapshot::Request r =
        m_areaSlide->isChecked() && m_size->count()
            ? snapshot::forWholeSlide(m_slide.size(), m_size->currentData().toDouble(), m_view.rotation, m_view.dpr)
            : snapshot::forView(m_view.center, m_view.scale, m_view.logical, m_view.rotation, m_view.dpr);
    r.annotations = m_withAnnotations->isChecked() && m_withAnnotations->isEnabled();
    r.scaleBar = m_scaleBar->isChecked() && m_slide.mppX() > 0;
    r.bar.style = snapshot::BarStyle(m_barStyle->currentData().toInt());
    r.bar.lengthUm = m_barAuto->isChecked() ? 0 : m_barLength->value();
    r.bar.corner = snapshot::Corner(m_barCorner->currentData().toInt());
    r.background = snapshot::Background(m_background->currentData().toInt());
    return r;
}

void SnapshotDialog::updateState() {
    if (m_areaSlide->isChecked() && !m_size->count()) m_areaView->setChecked(true);  // nothing small enough
    m_areaSlide->setEnabled(m_size->count() > 0 && !m_running);
    m_areaView->setEnabled(!m_running);
    m_size->setEnabled(m_areaSlide->isChecked() && !m_running);
    const snapshot::Request r = request();
    const QSize s = snapshot::turnedSize(r);
    QString text = tr("%1 × %2 px").arg(QLocale().toString(s.width()), QLocale().toString(s.height()));
    text += tr(", %1 MP").arg(QLocale().toString(double(s.width()) * s.height() / 1e6, 'f', 1));
    if (m_slide.mppX() > 0)
        text += tr(", %1 µm/px").arg(QLocale().toString(m_slide.mppX() * r.slideRect.width() / r.size.width(), 'g', 3));
    m_outSize->setText(text);

    int shapes = 0;
    if (m_annotations) shapes = int(m_annotations->visibleIn(r.slideRect).size());
    m_withAnnotations->setText(shapes ? tr("Annotations (%n shown)", nullptr, shapes) : tr("Annotations (none shown)"));
    m_withAnnotations->setEnabled(shapes > 0 && !m_running);
    m_scaleBar->setEnabled(m_slide.mppX() > 0 && !m_running);
    const bool bar = r.scaleBar;
    m_barStyle->setEnabled(bar && !m_running);
    m_barAuto->setEnabled(bar && !m_running);
    m_barLength->setEnabled(bar && !m_barAuto->isChecked() && !m_running);
    m_barCorner->setEnabled(bar && !m_running);
    // The length it will have (the lines alone don't say it), or why it can't.
    bool barOk = true;
    if (bar) {
        const double um = snapshot::umPerPx(m_slide, r) * r.uiScale;  // per painter px, as drawn
        const double len = r.bar.lengthUm > 0 ? r.bar.lengthUm : snapshot::autoLength(um);
        barOk = snapshot::barFits(len, um, s.width() / r.uiScale);
        m_barNote->setText(barOk ? tr("%1, %2 px").arg(snapshot::lengthText(len)).arg(qRound(len / um * r.uiScale))
                                 : tr("%1 is too long for this picture").arg(snapshot::lengthText(len)));
    } else {
        m_barNote->clear();
    }

    const QString path = m_output->text().trimmed();
    const QString suffix = QFileInfo(path).suffix().toLower();
    const bool jpeg = isJpeg(path);
    m_quality->setEnabled(jpeg && !m_running);
    m_qualityLabel->setEnabled(jpeg && !m_running);
    const bool known = kSuffixes.contains(suffix);
    // Transparent only where the file keeps it (the clipboard follows the
    // format picked, so it's the same picture either way).
    const int transparent = m_background->findData(int(snapshot::Background::Transparent));
    const bool alphaOk = !known || snapshot::keepsAlpha(suffix);
    if (auto* model = qobject_cast<QStandardItemModel*>(m_background->model()))
        if (QStandardItem* it = model->item(transparent)) it->setEnabled(alphaOk);
    if (!alphaOk && m_background->currentIndex() == transparent) {
        const QSignalBlocker block(m_background);
        m_background->setCurrentIndex(m_background->findData(int(snapshot::Background::White)));
    }
    // The whole slide has no area past its edges.
    m_background->setEnabled(!m_areaSlide->isChecked() && !m_running);
    if (known) m_format->setCurrentIndex(m_format->findData(jpeg ? QStringLiteral("jpg") : suffix));
    m_format->setEnabled(!m_running);
    m_save->setEnabled(!m_running && !path.isEmpty() && known && barOk);
    m_save->setToolTip(known ? QString() : tr("End the file name with .png, .jpg or .bmp, or pick a format"));
    m_copy->setEnabled(!m_running && barOk);
}

void SnapshotDialog::browse() {
    const QString filters = tr("PNG image (*.png);;JPEG image (*.jpg *.jpeg);;BMP image (*.bmp)");
    QString selected = isJpeg(m_output->text()) ? tr("JPEG image (*.jpg *.jpeg)")
                       : QFileInfo(m_output->text()).suffix().compare(QLatin1String("bmp"), Qt::CaseInsensitive) == 0
                           ? tr("BMP image (*.bmp)")
                           : tr("PNG image (*.png)");
    const QString p = QFileDialog::getSaveFileName(this, tr("Save Snapshot As"), m_output->text(), filters, &selected);
    if (p.isEmpty()) return;
    m_output->setText(QDir::toNativeSeparators(p));
    m_outputEdited = true;
    updateState();
}

void SnapshotDialog::setRunning(bool on) {
    m_running = on;
    m_progress->setVisible(on);
    m_cancel->setVisible(on);
    m_save->setVisible(!on);
    m_copy->setVisible(!on);
    m_output->setEnabled(!on);
    updateState();
}

void SnapshotDialog::start(Target t) {
    if (m_running) return;
    const QString path = QDir::fromNativeSeparators(m_output->text().trimmed());
    if (t == Target::File && QFileInfo::exists(path) &&
        QMessageBox::question(this, tr("Snapshot"), tr("%1 already exists. Replace it?").arg(QDir::toNativeSeparators(path))) !=
            QMessageBox::Yes)
        return;
    QSettings st;
    st.setValue("snapshot/area", m_areaSlide->isChecked() ? "slide" : "view");
    st.setValue("snapshot/annotations", m_withAnnotations->isChecked());
    if (m_background->isEnabled()) st.setValue("snapshot/background", m_background->currentData().toInt());
    if (m_scaleBar->isEnabled()) {
        st.setValue("snapshot/scaleBar", m_scaleBar->isChecked());
        st.setValue("snapshot/barStyle", m_barStyle->currentData().toInt());
        st.setValue("snapshot/barAuto", m_barAuto->isChecked());
        if (!m_barAuto->isChecked()) st.setValue("snapshot/barLength", m_barLength->value());
        st.setValue("snapshot/barCorner", m_barCorner->currentData().toInt());
    }
    if (m_areaSlide->isChecked()) {
        const QSize s = snapshot::turnedSize(request());
        st.setValue("snapshot/side", std::max(s.width(), s.height()));
    }
    if (t == Target::File) {
        st.setValue("snapshot/dir", QFileInfo(path).absolutePath());
        st.setValue("snapshot/suffix", QFileInfo(path).suffix().toLower());
        if (isJpeg(path)) st.setValue("snapshot/quality", m_quality->value());
    }

    const snapshot::Request r = request();
    m_cancelFlag = false;
    m_progress->setRange(0, 0);
    m_status->setText(tr("Rendering…"));
    setRunning(true);
    if (m_worker.joinable()) m_worker.join();
    QPointer<SnapshotDialog> self(this);
    const Slide* slide = &m_slide;
    const AnnotationModel* ann = m_annotations;
    std::atomic<bool>* cancel = &m_cancelFlag;  // the destructor joins before it goes
    m_worker = std::thread([self, slide, ann, r, t, cancel] {
        QString err;
        QImage img = snapshot::render(*slide, ann, r, &err, cancel, [self](int done, int total) {
            QMetaObject::invokeMethod(qApp, [self, done, total] {
                if (!self) return;
                self->m_progress->setRange(0, total);
                self->m_progress->setValue(done);
            });
        });
        QMetaObject::invokeMethod(qApp, [self, img = std::move(img), err, t]() mutable {
            if (self) self->finished(std::move(img), err, t);
        });
    });
}

void SnapshotDialog::finished(QImage image, QString error, Target t) {
    if (m_worker.joinable()) m_worker.join();
    const bool canceled = m_cancelFlag;
    setRunning(false);
    if (m_closeWhenDone) {
        close();
        return;
    }
    if (image.isNull()) {
        m_status->setText(canceled ? tr("Canceled.") : tr("Couldn't render it: %1").arg(error));
        return;
    }
    if (t == Target::Clipboard) {
        QApplication::clipboard()->setImage(image);
        m_status->setText(tr("Copied to the clipboard (%1 × %2 px).").arg(image.width()).arg(image.height()));
        return;
    }
    const QString path = QDir::fromNativeSeparators(m_output->text().trimmed());
    QString err;
    if (!snapshot::save(image, path, m_quality->value(), &err)) {
        m_status->setText(tr("Couldn't save %1: %2").arg(QDir::toNativeSeparators(path), err));
        return;
    }
    m_lastSaved = path;
    m_show->setVisible(true);
    m_status->setText(tr("Saved %1 (%2 × %3 px).").arg(QDir::toNativeSeparators(path)).arg(image.width()).arg(image.height()));
    emit saved(path);
    // Ready for another: the next free name, unless one was typed.
    if (!m_outputEdited)
        m_output->setText(QDir::toNativeSeparators(
            snapshot::defaultPath(QFileInfo(path).absolutePath(), m_slide.path(), QFileInfo(path).suffix())));
    updateState();
}

void SnapshotDialog::closeEvent(QCloseEvent* e) {
    if (m_running) {
        m_cancelFlag = true;  // closes once the render stops
        m_closeWhenDone = true;
        e->ignore();
        return;
    }
    e->accept();
}

void SnapshotDialog::reject() { close(); }
