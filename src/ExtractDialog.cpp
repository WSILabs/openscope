#include "ExtractDialog.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFontDatabase>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QButtonGroup>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTime>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

#include "AppPaths.h"
#include "Annotations.h"
#include "Autosave.h"
#include "Slide.h"
#include "ViewRotation.h"

namespace {
// Codecs whose --quality is a plain 1-100.
bool hasQuality(const QString& codec) {
    return codec == QLatin1String("jpeg") || codec == QLatin1String("webp") || codec == QLatin1String("avif") ||
           codec == QLatin1String("jpegxl");
}

QString codecLabel(const QString& c) {
    if (c == QLatin1String("jpeg")) return QStringLiteral("JPEG");
    if (c == QLatin1String("jpeg2000")) return QStringLiteral("JPEG 2000");
    if (c == QLatin1String("htj2k")) return QStringLiteral("HTJ2K");
    if (c == QLatin1String("jpegxl")) return QStringLiteral("JPEG XL");
    if (c == QLatin1String("avif")) return QStringLiteral("AVIF");
    if (c == QLatin1String("webp")) return QStringLiteral("WebP");
    if (c == QLatin1String("lzw")) return QStringLiteral("LZW (lossless)");
    if (c == QLatin1String("deflate")) return QStringLiteral("Deflate (lossless)");
    if (c == QLatin1String("none")) return QStringLiteral("None (uncompressed)");
    if (c == QLatin1String("png")) return QStringLiteral("PNG");
    return c;
}
}  // namespace

ExtractDialog::Source ExtractDialog::sourceOf(const Slide& s, int viewRotation) {
    Source src;
    src.path = s.path();
    src.size = s.size().toSize();
    if (!s.levels().isEmpty()) src.tile = QSize(s.levels()[0].tileW, s.levels()[0].tileH);
    src.mag = s.magnification();
    src.mpp = s.mppX() > 0 && s.mppY() > 0 ? std::sqrt(s.mppX() * s.mppY()) : 0;
    src.fluorescence = s.isFluorescence();
    src.storedTurn = s.defaultRotation();
    src.viewRotation = viewRotation;
    return src;
}

ExtractDialog::ExtractDialog(const Source& src, QRect region, const AnnotationModel* annotations, QWidget* parent, Mode mode)
    : QDialog(parent), m_src(src), m_mode(mode), m_annotations(annotations), m_runner(new extract::Runner(this)) {
    setWindowTitle((mode == Mode::WholeSlide ? tr("Convert Slide — %1") : tr("Extract Region — %1")).arg(QFileInfo(src.path).fileName()));
    setAttribute(Qt::WA_DeleteOnClose);

    // Output file.
    m_output = new QLineEdit;
    m_output->setObjectName("output");
    auto* browseBtn = new QPushButton(tr("Output File…"));
    connect(browseBtn, &QPushButton::clicked, this, &ExtractDialog::browse);
    connect(m_output, &QLineEdit::textEdited, this, [this] { m_outputEdited = true; });
    auto* outRow = new QHBoxLayout;
    outRow->addWidget(browseBtn);
    outRow->addWidget(m_output, 1);
    // Description, under the output as in ImageScope.
    m_description = new QLineEdit;
    m_description->setPlaceholderText(mode == Mode::WholeSlide ? tr("Your title for the new slide (optional)")
                                                               : tr("Your title for the extracted region (optional)"));
    auto* descRow = new QHBoxLayout;
    auto* descLabel = new QLabel(tr("Description:"));
    descLabel->setMinimumWidth(browseBtn->sizeHint().width());
    descRow->addWidget(descLabel);
    descRow->addWidget(m_description, 1);

    // Region, in level 0 px.
    auto spin = [](int max) {
        auto* s = new QSpinBox;
        s->setRange(0, std::max(1, max));
        s->setGroupSeparatorShown(true);
        s->setMinimumWidth(90);
        return s;
    };
    m_x = spin(src.size.width() - 1);
    m_y = spin(src.size.height() - 1);
    m_w = spin(src.size.width());
    m_h = spin(src.size.height());
    m_w->setMinimum(1);
    m_h->setMinimum(1);
    auto* whole = new QPushButton(tr("Whole Slide"));
    connect(whole, &QPushButton::clicked, this, [this] { setRegion(QRect(QPoint(0, 0), m_src.size)); });
    auto* regionBox = new QGroupBox(tr("Region (slide pixels)"));
    // The corner in the first column, the size in the second.
    auto* rg = new QGridLayout(regionBox);
    rg->addWidget(new QLabel(tr("Left:")), 0, 0);
    rg->addWidget(m_x, 0, 1);
    rg->addWidget(new QLabel(tr("Top:")), 1, 0);
    rg->addWidget(m_y, 1, 1);
    rg->addWidget(new QLabel(tr("Width:")), 0, 2);
    rg->addWidget(m_w, 0, 3);
    rg->addWidget(new QLabel(tr("Height:")), 1, 2);
    rg->addWidget(m_h, 1, 3);
    rg->addWidget(whole, 0, 4);
    regionBox->setVisible(mode == Mode::Region);  // Convert Slide: always all of it

    // Size. Powers of 2 only until wsitools scales by any factor (wsitools#136).
    m_scale = new QComboBox;
    for (int f : {1, 2, 4, 8, 16}) m_scale->addItem(QStringLiteral("%1%").arg(QLocale().toString(100.0 / f, 'g', 4)), f);
    m_scale->setToolTip(tr("Scaling by any percent will come when wsitools supports it"));
    m_outSize = new QLabel;
    m_rawSize = new QLabel;
    // The output text's length changes with the scale and the tile grid: it
    // wraps in the room the region above gives the column instead of
    // widening it (which moved everything in the dialog), with two lines
    // kept for it so the height doesn't jump either.
    m_outSize->setWordWrap(true);
    m_outSize->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_outSize->setMinimumHeight(2 * m_outSize->fontMetrics().lineSpacing());
    m_outSize->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    auto* sizeBox = new QGroupBox(tr("Size"));
    auto* sf = new QFormLayout(sizeBox);
    m_scale->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    sf->addRow(tr("Scale:"), m_scale);
    sf->addRow(tr("Output:"), m_outSize);
    sf->addRow(tr("Uncompressed:"), m_rawSize);
    m_estimate = new QLabel;
    m_estimate->setToolTip(tr("wsitools' estimate (a dry run that samples the region's tiles); nothing is written"));
    sf->addRow(tr("Estimated file:"), m_estimate);

    // Format.
    m_format = new QComboBox;
    m_codec = new QComboBox;
    m_quality = new QSpinBox;
    m_quality->setRange(1, 100);
    m_quality->setValue(QSettings().value("extract/quality", 85).toInt());
    m_tile = new QComboBox;
    m_tile->addItem(tr("Same as the slide's"), 0);
    for (int t : {256, 512, 1024}) m_tile->addItem(QString::number(t), t);
    m_lossless = new QCheckBox(tr("Copy the slide's own tiles (lossless)"));
    m_lossless->setToolTip(tr("Keeps the original compressed tiles, untouched. The region grows to the slide's tile "
                              "grid; the outline on the slide shows what will be written."));
    auto* formatBox = new QGroupBox(tr("Output / Compression"));
    auto* ff = new QFormLayout(formatBox);
    ff->addRow(tr("Format:"), m_format);
    ff->addRow(QString(), m_lossless);
    ff->addRow(tr("Compression:"), m_codec);
    ff->addRow(tr("Quality:"), m_quality);
    ff->addRow(tr("Tile size:"), m_tile);
    // The slide's ICC profile, as ImageScope offers it.
    m_iccEmbed = new QRadioButton(tr("Embed"));
    m_iccApply = new QRadioButton(tr("Apply"));
    m_iccIgnore = new QRadioButton(tr("Ignore"));
    m_iccEmbed->setToolTip(tr("Keep the pixels and write the slide's profile with them"));
    m_iccApply->setToolTip(tr("Convert the pixels to sRGB with the profile, and write no profile (re-encodes)"));
    m_iccIgnore->setToolTip(tr("Keep the pixels and write no profile"));
    auto* iccGroup = new QButtonGroup(this);
    auto* iccRow = new QHBoxLayout;
    iccRow->setContentsMargins(0, 0, 0, 0);
    for (QRadioButton* b : {m_iccEmbed, m_iccApply, m_iccIgnore}) {
        iccGroup->addButton(b);
        iccRow->addWidget(b);
    }
    iccRow->addStretch();
    const QString iccWas = QSettings().value("extract/icc", QStringLiteral("embed")).toString();
    (iccWas == QLatin1String("apply") ? m_iccApply : iccWas == QLatin1String("ignore") ? m_iccIgnore : m_iccEmbed)->setChecked(true);
    // Connected once the rest of the dialog exists (below).
    ff->addRow(tr("ICC profile:"), iccRow);

    // What goes with it.
    m_assocNote = new QLabel(tr("Reading the slide's other images…"));
    m_assocNote->setEnabled(false);
    m_withAnnotations = new QCheckBox;
    m_withAnnotations->setChecked(QSettings().value("extract/annotations", true).toBool());
    m_withAnnotations->setToolTip(tr("Shapes in the region go to the new slide, moved and scaled to match; areas are "
                                     "cut at the edge, lines crossing it are left out. They appear when it opens in OpenScope."));
    m_withBox = new QGroupBox(tr("Include"));
    auto* wl = new QVBoxLayout(m_withBox);
    m_assocLayout = new QVBoxLayout;
    m_assocLayout->addWidget(m_assocNote);
    wl->addLayout(m_assocLayout);
    wl->addWidget(m_withAnnotations);

    m_note = new QLabel;
    m_note->setWordWrap(true);
    m_note->setVisible(false);
    m_progress = new QProgressBar;
    m_progress->setVisible(false);
    m_status = new QLabel;
    m_status->setWordWrap(true);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_status->setObjectName("status");
    m_log = new QPlainTextEdit;
    m_log->setObjectName("log");
    m_log->setReadOnly(true);
    m_log->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_log->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_log->setMaximumHeight(m_log->fontMetrics().lineSpacing() * 8 + 12);
    m_log->setPlaceholderText(tr("What wsitools is asked to do, and what it reports, appear here."));
    m_details = new QToolButton;
    m_details->setText(tr("Details"));
    m_details->setCheckable(true);
    m_details->setAutoRaise(true);
    m_details->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_details->setToolTip(tr("The wsitools command, and what it reported, with the time of each step"));
    const bool detailsShown = QSettings().value("extract/details", false).toBool();
    m_details->setChecked(detailsShown);
    m_details->setArrowType(detailsShown ? Qt::DownArrow : Qt::RightArrow);
    m_log->setVisible(detailsShown);
    connect(m_details, &QToolButton::toggled, this, [this](bool on) {
        m_details->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
        m_log->setVisible(on);
        QSettings().setValue("extract/details", on);
    });
    m_tick = new QTimer(this);
    m_tick->setInterval(1000);
    connect(m_tick, &QTimer::timeout, this, &ExtractDialog::showProgress);
    m_openWhenDone = new QCheckBox(tr("Open when done"));
    m_openWhenDone->setObjectName("openWhenDone");
    m_openWhenDone->setChecked(QSettings().value("extract/openWhenDone", true).toBool());
    m_openWhenDone->setToolTip(tr("Show the new slide once it's written. Otherwise it's left as it is: Open shows it."));
    connect(m_openWhenDone, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue("extract/openWhenDone", on); });

    m_extract = new QPushButton(mode == Mode::WholeSlide ? tr("Convert") : tr("Extract"));
    m_extract->setDefault(true);
    m_cancel = new QPushButton(tr("Cancel"));
    m_open = new QPushButton(tr("Open"));
    m_open->setObjectName("open");
    m_show = new QPushButton(tr("Show in Folder"));
    m_close = new QPushButton(tr("Close"));
    m_cancel->setVisible(false);
    m_open->setVisible(false);
    m_show->setVisible(false);
    connect(m_extract, &QPushButton::clicked, this, &ExtractDialog::start);
    connect(m_cancel, &QPushButton::clicked, m_runner, &extract::Runner::cancel);
    connect(m_close, &QPushButton::clicked, this, &QDialog::close);
    connect(m_open, &QPushButton::clicked, this, [this] { emit openRequested(m_lastOutput); });
    connect(m_show, &QPushButton::clicked, this, [this] {
        apppaths::showInFileManager(m_lastOutput);
    });
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(m_extract);
    buttons->addWidget(m_cancel);
    buttons->addWidget(m_openWhenDone);
    buttons->addStretch();
    buttons->addWidget(m_details);
    buttons->addWidget(m_open);
    buttons->addWidget(m_show);
    buttons->addWidget(m_close);

    auto* grid = new QGridLayout;
    if (mode == Mode::Region) {
        grid->addWidget(regionBox, 0, 0);
        grid->addWidget(formatBox, 0, 1, 2, 1);
        grid->addWidget(sizeBox, 1, 0);
        grid->addWidget(m_withBox, 2, 0);
    } else {
        // No region: the size and what goes with it on the left. The region
        // box stays, hidden, holding the whole slide's rectangle.
        regionBox->setParent(this);
        regionBox->hide();
        grid->addWidget(sizeBox, 0, 0);
        grid->addWidget(formatBox, 0, 1, 2, 1);
        grid->addWidget(m_withBox, 1, 0);
        grid->setRowStretch(2, 1);
    }
    auto* top = new QVBoxLayout(this);
    top->addLayout(outRow);
    top->addLayout(descRow);
    top->addLayout(grid);
    top->addWidget(m_note);
    top->addWidget(m_progress);
    top->addWidget(m_status);
    top->addWidget(m_log);
    top->addLayout(buttons);

    for (QSpinBox* s : {m_x, m_y, m_w, m_h}) connect(s, &QSpinBox::valueChanged, this, &ExtractDialog::updateState);
    connect(m_scale, &QComboBox::currentIndexChanged, this, &ExtractDialog::updateState);
    connect(m_lossless, &QCheckBox::toggled, this, &ExtractDialog::updateState);
    connect(m_codec, &QComboBox::currentIndexChanged, this, &ExtractDialog::updateState);
    connect(m_tile, &QComboBox::currentIndexChanged, this, &ExtractDialog::updateState);
    connect(m_quality, &QSpinBox::valueChanged, this, &ExtractDialog::updateState);
    for (QRadioButton* b : {m_iccEmbed, m_iccApply, m_iccIgnore}) connect(b, &QRadioButton::toggled, this, &ExtractDialog::updateState);
    connect(m_description, &QLineEdit::textChanged, this, &ExtractDialog::updateState);
    m_estimateTimer = new QTimer(this);
    m_estimateTimer->setSingleShot(true);
    m_estimateTimer->setInterval(400);
    connect(m_estimateTimer, &QTimer::timeout, this, &ExtractDialog::runEstimate);
    connect(m_format, &QComboBox::currentIndexChanged, this, [this] {
        fillCodecs();
        if (!m_outputEdited) m_output->setText(QDir::toNativeSeparators(extract::defaultOutput(m_src.path, m_format->currentData().toString())));
        else if (!m_output->text().isEmpty()) m_output->setText(QDir::toNativeSeparators(extract::withSuffix(m_output->text(), m_format->currentData().toString())));
        updateState();
    });
    connect(m_runner, &extract::Runner::started, this, [this] {
        m_started = true;
        log(tr("wsitools started"));
        showProgress();
    });
    connect(m_runner, &extract::Runner::phaseStarted, this, [this](const QString& phase, qint64 total, const QString& unit) {
        m_phase = phase;
        m_unit = unit;
        m_done = 0;
        m_total = total;
        m_phaseClock.start();
        const QString name = phase.isEmpty() ? tr("Working") : phase.left(1).toUpper() + phase.mid(1);
        log(total > 0 ? tr("%1: %L2 %3").arg(name).arg(total).arg(unit.isEmpty() ? tr("steps") : unit) : name);
        showProgress();
    });
    connect(m_runner, &extract::Runner::progress, this, [this](const QString& phase, qint64 done, qint64 total) {
        m_progress->setRange(0, total > 0 ? 1000 : 0);
        if (total > 0) m_progress->setValue(int(1000 * done / total));
        if (phase != m_phase) {  // a progress without its phase event
            m_phase = phase;
            m_phaseClock.start();
        }
        m_done = done;
        m_total = total;
        showProgress();
    });
    connect(m_runner, &extract::Runner::message, this, [this](const QString& line) {
        if (!line.isEmpty()) log(line);
    });
    connect(m_runner, &extract::Runner::finished, this, &ExtractDialog::finished);

    setRegion(region);
    setRunning(false);
    m_extract->setEnabled(false);
    m_status->setText(tr("Asking wsitools what it can write…"));
    queryWsitools();
}

ExtractDialog::~ExtractDialog() {
    // A wsitools query still running reports when QWidget deletes it, which
    // is before QObject would disconnect it, and the controls its handler
    // fills are gone by then (closing the dialog, or quitting, just after
    // it opened).
    for (QProcess* p : findChildren<QProcess*>(Qt::FindDirectChildrenOnly)) {
        p->disconnect(this);
        p->kill();
        p->waitForFinished(1000);
    }
}

bool ExtractDialog::running() const { return m_runner->running(); }

void ExtractDialog::queryWsitools() {
    const QString exe = extract::toolPath();
    if (exe.isEmpty()) {
        m_queryError = tr("wsitools didn't come with this OpenScope, so slides can't be written.");
        m_queriesLeft = 0;
        ready();
        return;
    }
    auto ask = [this, exe](const QStringList& args, std::function<void(const QByteArray&)> done) {
        auto* p = new QProcess(this);
        connect(p, &QProcess::finished, this, [this, p, done](int code, QProcess::ExitStatus) {
            const QByteArray out = p->readAllStandardOutput();
            if (code != 0) {
                QString msg;
                for (const QByteArray& line : p->readAllStandardError().split('\n')) {
                    const extract::Event e = extract::parseEvent(line);
                    if (e.kind == extract::Event::Error) msg = e.message;
                }
                if (m_queryError.isEmpty()) m_queryError = msg.isEmpty() ? tr("wsitools failed (exit code %1)").arg(code) : msg;
            } else {
                done(out);
            }
            p->deleteLater();
            if (--m_queriesLeft == 0) ready();
        });
        connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
            if (e != QProcess::FailedToStart) return;
            if (m_queryError.isEmpty()) m_queryError = tr("Couldn't start wsitools: %1").arg(p->errorString());
            p->deleteLater();
            if (--m_queriesLeft == 0) ready();
        });
        p->start(exe, QStringList{QStringLiteral("--error-format"), QStringLiteral("json")} + args);
        p->closeWriteChannel();
    };
    ask({QStringLiteral("capabilities"), QStringLiteral("--json")}, [this](const QByteArray& out) {
        QString err;
        if (!extract::parseCapabilities(out, &m_caps, &err) && m_queryError.isEmpty()) m_queryError = err;
    });
    ask({QStringLiteral("info"), QStringLiteral("--json"), QDir::toNativeSeparators(m_src.path)}, [this](const QByteArray& out) {
        QString err;
        if (!extract::parseInfo(out, &m_info, &err) && m_queryError.isEmpty()) m_queryError = err;
    });
}

void ExtractDialog::ready() {
    m_status->clear();
    {
        const QSignalBlocker block(m_format);
        m_format->clear();
        // Flat images first (one picture, no pyramid), then the slide formats.
        if (m_mode == Mode::Region && !m_caps.containers.empty() && m_caps.commands.contains(QLatin1String("region"))) {
            for (const QString& f : extract::flatFormats()) m_format->addItem(extract::containerLabel(f), f);
            m_format->insertSeparator(m_format->count());
        }
        for (const extract::Container& c : m_caps.containers) m_format->addItem(extract::containerLabel(c.name), c.name);
        // The slide's own kind when wsitools writes it, else the last one used, else SVS.
        QString want = extract::sameFormatTarget(m_info.format);
        if (want.isEmpty() || !m_caps.find(want)) want = QSettings().value("extract/format", QStringLiteral("svs")).toString();
        const int i = m_format->findData(want);
        // Else the first slide format (not a flat image).
        m_format->setCurrentIndex(i >= 0 ? i : m_caps.containers.empty() ? 0 : m_format->findData(m_caps.containers.front().name));
    }
    fillCodecs();
    fillAssociated();
    // The tile size "same as the slide's" means, as wsitools reads it.
    if (const QSize t = sourceTile(); !t.isEmpty())
        m_tile->setItemText(0, t.width() == t.height() ? tr("Same as the slide's (%1)").arg(t.width())
                                                       : tr("Same as the slide's (%1 × %2)").arg(t.width()).arg(t.height()));
    if (m_format->count()) m_output->setText(QDir::toNativeSeparators(extract::defaultOutput(m_src.path, m_format->currentData().toString())));
    // Lossless by default when it's possible: nothing is re-encoded.
    m_lossless->setChecked(losslessPossible());
    updateState();
    probeLossless();
}

void ExtractDialog::probeLossless() {
    const extract::Container* tiff = m_caps.find(QStringLiteral("tiff"));
    const QSize t = sourceTile();
    if (!m_queryError.isEmpty() || !tiff || !tiff->losslessFrom.contains(m_info.codec) || t.isEmpty()) return;
    // One tile in the middle (a corner may be empty glass, or no tile).
    const QRect one = extract::snapToTiles(QRect(m_src.size.width() / 2, m_src.size.height() / 2, 1, 1), t, m_src.size);
    extract::Job j;
    j.input = m_src.path;
    j.output = QDir::temp().filePath(QStringLiteral("openscope-probe.tif"));
    j.rect = one;
    j.container = QStringLiteral("tiff");
    j.lossless = true;
    auto* p = new QProcess(this);
    connect(p, &QProcess::finished, this, [this, p](int code, QProcess::ExitStatus) {
        p->deleteLater();
        if (code == 0) return;
        for (const QByteArray& line : p->readAllStandardError().split('\n')) {
            const extract::Event e = extract::parseEvent(line);
            // A usage error would be OpenScope's mistake, not the slide's.
            if (e.kind != extract::Event::Error || e.code == QLatin1String("usage")) continue;
            QString why = e.message;
            why.replace(QDir::fromNativeSeparators(m_src.path), QFileInfo(m_src.path).fileName());
            why.replace(QDir::toNativeSeparators(m_src.path), QFileInfo(m_src.path).fileName());
            m_losslessRefused = why;
        }
        if (m_losslessRefused.isEmpty()) return;
        log(tr("No lossless copy: %1").arg(m_losslessRefused));
        m_lossless->setChecked(false);
        updateState();
    });
    p->start(extract::toolPath(), extract::dryRunArguments(j));
    p->closeWriteChannel();
}

void ExtractDialog::fillCodecs() {
    const extract::Container* c = m_caps.find(m_format->currentData().toString());
    const QString was = m_codec->currentData().toString();
    const QSignalBlocker block(m_codec);
    m_codec->clear();
    if (!c) return;
    for (const QString& codec : c->codecs) m_codec->addItem(codecLabel(codec), codec);
    // Keep the choice, else the slide's own codec, else the first.
    for (const QString& want : {was, m_info.codec, QSettings().value("extract/codec").toString()}) {
        const int i = want.isEmpty() ? -1 : m_codec->findData(want);
        if (i >= 0) {
            m_codec->setCurrentIndex(i);
            return;
        }
    }
}

void ExtractDialog::fillAssociated() {
    // Those the last extract left out stay unchecked.
    const QStringList dropped = QSettings().value("extract/dropAssociated").toStringList();
    for (const extract::SourceInfo::Associated& a : m_info.associated) {
        if (std::any_of(m_assoc.begin(), m_assoc.end(), [&](const auto& p) { return p.first == a.type; })) continue;
        QString text = extract::associatedLabel(a.type);
        if (!a.size.isEmpty()) text += tr(" (%1 × %2)").arg(QLocale().toString(a.size.width()), QLocale().toString(a.size.height()));
        auto* box = new QCheckBox(text);
        box->setChecked(!dropped.contains(a.type));
        connect(box, &QCheckBox::toggled, this, &ExtractDialog::updateState);
        m_assocLayout->addWidget(box);
        m_assoc.emplace_back(a.type, box);
    }
    m_assocNote->setText(tr("The slide has no label, macro or thumbnail."));
    m_assocNote->setVisible(m_assoc.empty());
}

QStringList ExtractDialog::dropAssociated() const {
    QStringList drop;
    for (const auto& [type, box] : m_assoc)
        if (box->isEnabled() && !box->isChecked()) drop << type;
    return drop;
}

bool ExtractDialog::flat() const { return extract::isFlat(m_format->currentData().toString()); }

QString ExtractDialog::icc() const {
    return m_iccApply->isChecked() ? QStringLiteral("apply") : m_iccIgnore->isChecked() ? QStringLiteral("ignore") : QStringLiteral("embed");
}

extract::Job ExtractDialog::job() const {
    extract::Job j;
    j.input = m_src.path;
    j.output = QDir::fromNativeSeparators(m_output->text().trimmed());
    j.rect = requested();
    j.factor = factor();
    j.wholeSlide = m_mode == Mode::WholeSlide;
    j.container = m_format->currentData().toString();
    j.lossless = m_lossless->isEnabled() && m_lossless->isChecked();
    j.codec = m_codec->isEnabled() ? m_codec->currentData().toString() : QString();
    j.quality = m_quality->isEnabled() ? m_quality->value() : 0;
    j.tileSize = m_tile->isEnabled() ? m_tile->currentData().toInt() : 0;
    j.dropAssociated = dropAssociated();
    j.icc = m_iccEmbed->isEnabled() ? icc() : QString();
    j.description = m_description->isEnabled() ? m_description->text().trimmed() : QString();
    return j;
}

QStringList ExtractDialog::estimateArgs() const {
    if (m_queriesLeft != 0 || !m_queryError.isEmpty() || m_format->count() == 0) return {};
    extract::Job j = job();
    if (!extract::hasDryRun(j) || !extract::descriptionFits(j.container, j.description)) return {};
    // Where it would go doesn't change the estimate: a fixed name, so typing
    // one doesn't ask again (a dry run writes nothing).
    j.output = extract::withSuffix(QDir::temp().filePath(QStringLiteral("openscope-estimate")), j.container);
    return extract::dryRunArguments(j);
}

void ExtractDialog::runEstimate() {
    if (running()) return;
    const QStringList args = estimateArgs();
    if (args == m_estimateArgs) return;  // shown already, or on its way
    if (m_estimateProc) {
        m_estimateProc->disconnect(this);
        m_estimateProc->kill();
        m_estimateProc->deleteLater();
    }
    m_estimateArgs = args;
    m_estimated = {};
    m_estimateError.clear();
    m_estimateCode.clear();
    if (args.isEmpty()) {
        updateState();
        return;
    }
    auto* p = new QProcess(this);
    m_estimateProc = p;
    connect(p, &QProcess::finished, this, [this, p](int code, QProcess::ExitStatus) {
        if (code == 0) {
            QString err;
            if (!extract::parseEstimate(p->readAllStandardOutput(), &m_estimated, &err)) m_estimateError = err;
        } else {
            for (const QByteArray& line : p->readAllStandardError().split('\n')) {
                const extract::Event e = extract::parseEvent(line);
                if (e.kind == extract::Event::Error) {
                    m_estimateError = e.message;
                    m_estimateCode = e.code;
                }
            }
            if (m_estimateError.isEmpty()) m_estimateError = tr("wsitools failed (exit code %1)").arg(code);
        }
        p->deleteLater();
        m_estimateProc = nullptr;
        updateState();
    });
    p->start(extract::toolPath(), args);
    p->closeWriteChannel();
    updateState();  // "estimating…"
}

int ExtractDialog::factor() const { return std::max(1, m_scale->currentData().toInt()); }

QRect ExtractDialog::requested() const { return QRect(m_x->value(), m_y->value(), m_w->value(), m_h->value()); }

QRect ExtractDialog::written() const {
    const QRect r = requested();
    return m_lossless->isChecked() && m_lossless->isEnabled() ? extract::snapToTiles(r, sourceTile(), m_src.size) : r;
}

QSize ExtractDialog::sourceTile() const { return m_info.tile.isEmpty() ? m_src.tile : m_info.tile; }

bool ExtractDialog::losslessPossible() const {
    const extract::Container* c = m_caps.find(m_format->currentData().toString());
    return c && factor() == 1 && !m_info.codec.isEmpty() && c->losslessFrom.contains(m_info.codec) && m_losslessRefused.isEmpty() &&
           extract::tileFits(c->name, sourceTile()) && (c->fixedTileSize || m_tile->currentData().toInt() == 0) &&
           (!c->losslessTileSize || sourceTile() == QSize(c->losslessTileSize, c->losslessTileSize));
}

QString ExtractDialog::losslessBlocked() const {
    const extract::Container* c = m_caps.find(m_format->currentData().toString());
    if (!c || m_info.codec.isEmpty()) return QString();
    if (!c->losslessFrom.contains(m_info.codec))
        return tr("%1 can't hold this slide's %2 tiles as they are, so they're re-encoded.").arg(m_format->currentText(), m_info.codec.toUpper());
    if (!m_losslessRefused.isEmpty()) return tr("wsitools can't copy this slide's tiles: %1").arg(m_losslessRefused);
    const QSize t = sourceTile();
    if (!extract::tileFits(c->name, t))
        return tr("This slide's tiles are %1 × %2 px; %3 needs multiples of 16, so they're re-encoded.")
            .arg(t.width())
            .arg(t.height())
            .arg(m_format->currentText());
    if (c->losslessTileSize && t != QSize(c->losslessTileSize, c->losslessTileSize))
        return tr("%1 takes only %2 px tiles, and this slide's are %3 × %4 px, so they're re-encoded.")
            .arg(m_format->currentText())
            .arg(c->losslessTileSize)
            .arg(t.width())
            .arg(t.height());
    if (factor() != 1) return tr("Only at 100%: a smaller size is re-encoded.");
    if (m_tile->currentData().toInt() != 0) return tr("Only with the slide's own tile size.");
    return QString();
}

void ExtractDialog::setRegion(QRect r) {
    if (m_mode == Mode::WholeSlide) r = QRect(QPoint(0, 0), m_src.size);
    r = r.intersected(QRect(QPoint(0, 0), m_src.size));
    if (r.isEmpty()) r = QRect(QPoint(0, 0), m_src.size);
    for (QSpinBox* s : {m_x, m_y, m_w, m_h}) s->blockSignals(true);
    // Width and height are kept within the slide from the left and top
    // (updateState): set for this region first, else the old region's
    // limits cut the new size (Whole Slide after a region to the right).
    m_w->setMaximum(std::max(1, m_src.size.width() - r.x()));
    m_h->setMaximum(std::max(1, m_src.size.height() - r.y()));
    m_x->setValue(r.x());
    m_y->setValue(r.y());
    m_w->setValue(r.width());
    m_h->setValue(r.height());
    for (QSpinBox* s : {m_x, m_y, m_w, m_h}) s->blockSignals(false);
    updateState();
}

void ExtractDialog::updateState() {
    // Keep the region on the slide.
    m_w->blockSignals(true);
    m_h->blockSignals(true);
    m_w->setMaximum(std::max(1, m_src.size.width() - m_x->value()));
    m_h->setMaximum(std::max(1, m_src.size.height() - m_y->value()));
    m_w->blockSignals(false);
    m_h->blockSignals(false);

    const bool busy = running();
    const bool isFlat = flat();
    const QString container = m_format->currentData().toString();
    const extract::Container* target = m_caps.find(container);
    const QString targetName = m_format->currentText();
    // One tile size (Iris): set and locked; the earlier choice comes back
    // with another format.
    const int fixedTile = target ? target->fixedTileSize : 0;
    if (fixedTile && !isFlat) {
        const QSignalBlocker b(m_tile);
        if (!m_tileForced) m_tileBefore = m_tile->currentIndex();
        m_tileForced = true;
        if (m_tile->findData(fixedTile) < 0) m_tile->addItem(QString::number(fixedTile), fixedTile);
        m_tile->setCurrentIndex(m_tile->findData(fixedTile));
    } else if (m_tileForced) {
        const QSignalBlocker b(m_tile);
        m_tileForced = false;
        m_tile->setCurrentIndex(m_tileBefore);
    }
    // The slide's own size where the format can't take it (an MRXS's 340 px
    // into a TIFF): not offered; 256 instead.
    const bool ownFits = isFlat || extract::tileFits(container, sourceTile());
    if (auto* model = qobject_cast<QStandardItemModel*>(m_tile->model())) {
        if (QStandardItem* own = model->item(0)) own->setEnabled(ownFits);
    }
    if (!ownFits && m_tile->currentData().toInt() == 0) {
        const QSignalBlocker b(m_tile);
        m_tile->setCurrentIndex(m_tile->findData(256));
    }
    m_tile->setToolTip(fixedTile ? tr("%1 always uses %2 px tiles.").arg(targetName).arg(fixedTile)
                       : !ownFits ? tr("This slide's tiles (%1 × %2 px) aren't a size %3 allows (multiples of 16).")
                                        .arg(sourceTile().width())
                                        .arg(sourceTile().height())
                                        .arg(targetName)
                                  : QString());
    const bool losslessOk = losslessPossible();
    m_lossless->setEnabled(losslessOk && !busy);
    const QString whyNot = losslessOk ? QString() : losslessBlocked();
    const QString losslessTip = m_mode == Mode::WholeSlide
                                    ? tr("Copies every level's compressed tiles as they are: nothing is re-encoded.")
                                    : tr("Keeps the original compressed tiles, untouched. The region grows to the slide's tile "
                                         "grid; the outline on the slide shows what will be written.");
    m_lossless->setToolTip(whyNot.isEmpty() ? losslessTip : whyNot);
    const bool lossless = losslessOk && m_lossless->isChecked();
    // A flat image has no codec or tiles to choose; JPEG has a quality.
    m_codec->setEnabled(!isFlat && !lossless && !busy);
    m_quality->setEnabled(!busy && (isFlat ? container == QLatin1String("flat-jpeg") : !lossless && hasQuality(m_codec->currentData().toString())));
    m_tile->setEnabled(!isFlat && !lossless && !busy && !fixedTile);

    // ICC: only for a slide with a profile. Applying it converts the
    // pixels, which a copy of the tiles can't.
    const bool hasIcc = m_info.iccBytes > 0;
    if (lossless && m_iccApply->isChecked()) {
        const QSignalBlocker b1(m_iccEmbed), b2(m_iccApply);
        m_iccEmbed->setChecked(true);
    }
    for (QRadioButton* b : {m_iccEmbed, m_iccIgnore}) b->setEnabled(hasIcc && !busy);
    m_iccApply->setEnabled(hasIcc && !busy && !lossless && m_caps.iccApply);
    const QString noIcc = m_queriesLeft ? QString() : tr("The slide has no ICC profile.");
    m_iccEmbed->setToolTip(hasIcc ? tr("Keep the pixels and write the slide's profile with them") : noIcc);
    m_iccIgnore->setToolTip(hasIcc ? tr("Keep the pixels and write no profile") : noIcc);
    m_iccApply->setToolTip(!hasIcc         ? noIcc
                           : !m_caps.iccApply ? tr("This wsitools can't convert colors (it was built without lcms2).")
                           : lossless         ? tr("Applying the profile converts the pixels, so the tiles can't be copied: uncheck lossless first.")
                                              : tr("Convert the pixels to sRGB with the profile, and write no profile (re-encodes)"));

    // Description: where the format keeps one.
    const bool descOk = target && target->description;
    m_description->setEnabled(descOk && !busy);
    m_description->setToolTip(descOk || m_queriesLeft ? QString() : tr("%1 doesn't keep a description.").arg(targetName));

    const QRect w = written();
    const QSize out = extract::outputSize(w.size(), factor(), isFlat);
    QString outText = tr("%1 × %2 px").arg(QLocale().toString(out.width()), QLocale().toString(out.height()));
    if (m_src.mag > 0) outText += tr(", %1×").arg(QLocale().toString(m_src.mag / factor(), 'g', 3));
    if (m_src.mpp > 0) outText += tr(" (%1 µm/px)").arg(QLocale().toString(m_src.mpp * factor(), 'g', 3));
    if (lossless && w != requested()) outText += tr(" — grown to the tile grid");
    m_outSize->setText(outText);

    int inRegion = 0;
    if (m_annotations) inRegion = int(m_annotations->visibleIn(QRectF(w)).size());
    if (!m_annotations)
        m_withAnnotations->setText(tr("Annotations (only while its slide is shown)"));
    else if (m_mode == Mode::WholeSlide)
        m_withAnnotations->setText(inRegion ? tr("Annotations (%n)", nullptr, inRegion) : tr("Annotations (none)"));
    else
        m_withAnnotations->setText(inRegion ? tr("Annotations (%n in the region)", nullptr, inRegion) : tr("Annotations (none in the region)"));
    m_withAnnotations->setEnabled(inRegion > 0 && !busy && !isFlat);
    m_withAnnotations->setToolTip(isFlat ? tr("A flat image can't carry shapes. Snapshot (Ctrl+Shift+S) draws them into a picture.")
                                         : tr("Shapes in the region go to the new slide, moved and scaled to match; areas are "
                                              "cut at the edge, lines crossing it are left out. They appear when it opens in OpenScope."));

    // A flat image has no associated images and carries no shapes.
    m_withBox->setVisible(!isFlat);
    // Only slides: OpenScope doesn't read plain JPEG, PNG or TIFF images.
    m_openWhenDone->setEnabled(!isFlat);
    m_openWhenDone->setToolTip(isFlat ? tr("OpenScope opens whole-slide images; it can't open a flat %1 yet.")
                                            .arg(m_format->currentText())
                                      : tr("Show the new slide once it's written. Otherwise it's left as it is: Open shows it."));
    // The associated images the format can leave out can be unchecked; the
    // others go along whatever the box says, so it shows them checked.
    for (const auto& [type, box] : m_assoc) {
        if (isFlat) {
            box->setEnabled(false);
            box->setToolTip(tr("A flat image has no label, macro or thumbnail."));
            continue;
        }
        // An SVS needn't have a thumbnail, but wsitools (since v0.47.1)
        // writes one into every SVS, whatever it's asked, though its
        // capabilities say it can leave it out (wsitools#264). Unlock it
        // when that's fixed.
        const bool svsThumb = target && target->name == QLatin1String("svs") && type == QLatin1String("thumbnail");
        const bool droppable = target && target->dropAssociated.contains(type) && !svsThumb;
        box->setEnabled(droppable && !busy);
        if (!droppable) {
            const QSignalBlocker block(box);
            box->setChecked(true);
        }
        box->setToolTip(svsThumb ? tr("wsitools can't leave the thumbnail out of an SVS yet (wsitools#264); it writes one made from the region.")
                        : droppable ? QString()
                                    : tr("%1 can't leave this image out.").arg(targetName));
    }

    // 3 bytes a pixel; a slide's smaller levels add a third. wsitools' dry
    // run, when it has answered for these choices, knows exactly. The
    // estimate shown is only ever for the choices as they are now.
    double raw = double(out.width()) * out.height() * 3 * (isFlat ? 1.0 : 4.0 / 3);
    const QStringList wantEstimate = estimateArgs();
    const bool current = !wantEstimate.isEmpty() && wantEstimate == m_estimateArgs && m_estimateProc.isNull();
    const bool estimated = current && m_estimated.bytes > 0;
    const bool estimateFailed = current && !m_estimateError.isEmpty();
    if (estimated && m_estimated.uncompressed > 0) raw = double(m_estimated.uncompressed);
    m_rawSize->setText(QLocale().formattedDataSize(qint64(raw)));
    if (estimated) {
        QString text = QLocale().formattedDataSize(m_estimated.bytes);
        if (m_estimated.uncompressed > 0)
            text += tr(" (%1:1)").arg(QLocale().toString(double(m_estimated.uncompressed) / double(m_estimated.bytes), 'f', 1));
        m_estimate->setText(text);
    } else if (estimateFailed) {
        m_estimate->setText(tr("can't estimate"));
    } else if (m_queriesLeft == 0 && m_queryError.isEmpty() && m_format->count() && wantEstimate.isEmpty()) {
        m_estimate->setText(isFlat || !extract::descriptionFits(container, m_description->text()) ? tr("—") : tr("none for this format"));
    } else if (busy) {
        m_estimate->setText(tr("—"));  // estimated once this job is done
    } else {
        m_estimate->setText(m_queriesLeft ? QString() : tr("estimating…"));
    }

    // Notes: what can't be done, or won't come out as shown.
    QStringList notes;
    bool blocked = false;
    if (!m_queryError.isEmpty()) {
        notes << m_queryError;
        blocked = true;
    } else if (m_src.fluorescence) {
        notes << tr("wsitools can't write fluorescence slides yet.");
        blocked = true;
    } else if (m_queriesLeft == 0 && m_format->count() == 0) {
        notes << tr("This wsitools can't write any slide format.");
        blocked = true;
    }
    if (!blocked && m_description->isEnabled() && !extract::descriptionFits(container, m_description->text())) {
        notes << tr("%1 keeps the description as plain ASCII, so it can't have accented letters or other symbols "
                    "(other viewers would show them garbled). OME-TIFF and DICOM take any text.").arg(targetName);
        blocked = true;
    }
    // JPEG can't be wider or taller than 65,535 px.
    if (!blocked && container == QLatin1String("flat-jpeg") && std::max(out.width(), out.height()) > 65535) {
        notes << tr("A JPEG can be at most 65,535 pixels wide or tall: choose a smaller scale, or PNG or TIFF.");
        blocked = true;
    }
    if (!blocked && isFlat && raw > 4.0 * (1 << 30))
        notes << tr("A flat image this large (%1 decoded) is built in memory; wsitools will refuse it if it doesn't fit.")
                     .arg(QLocale().formattedDataSize(qint64(raw)));
    // PNG and flat TIFF are deflated on one core (wsitools#282): slow for a
    // big image, with no progress to show. Rough rates, from one laptop
    // (a 79 Mpx region: PNG 49 s, TIFF 33 s, JPEG 3 s).
    if (!blocked && (container == QLatin1String("flat-png") || container == QLatin1String("flat-tiff"))) {
        const double mpx = double(out.width()) * out.height() / 1e6;
        const double secs = mpx / (container == QLatin1String("flat-png") ? 1.6 : 2.4);
        if (secs >= 10)
            notes << tr("A %1 this size (%2 megapixels) is slow to write: roughly %3 here, with no progress shown "
                        "(wsitools compresses it on one core, wsitools#282). A JPEG image takes seconds.")
                         .arg(container == QLatin1String("flat-png") ? tr("PNG") : tr("flat TIFF"))
                         .arg(QLocale().toString(mpx, 'f', 0))
                         .arg(extract::durationText(qint64(secs * 1000)));
    }
    // What the dry run found wsitools would refuse, before anything is written.
    if (!blocked && estimateFailed) {
        const bool refused = m_estimateCode == QLatin1String("usage") || m_estimateCode == QLatin1String("unsupported_operation");
        notes << (refused ? tr("wsitools won't do this: %1").arg(m_estimateError) : tr("No size estimate: %1").arg(m_estimateError));
        blocked = refused;
    }
    if (!blocked && m_src.storedTurn != 0)
        notes << tr("This slide is stored turned %1° from how it's shown. wsitools can't turn it yet "
                    "(WSILabs/wsitools#138), so other viewers will show the new slide turned; OpenScope "
                    "will show it as you see this one.").arg(m_src.storedTurn);
    m_note->setText(notes.join(QStringLiteral("\n\n")));
    m_note->setVisible(!notes.isEmpty());
    m_note->setStyleSheet(blocked ? QStringLiteral("color: #c0392b;") : QString());
    m_extract->setEnabled(!busy && !blocked && m_queriesLeft == 0 && m_format->count() > 0);

    // A new estimate when the choices have settled (runEstimate skips one
    // already shown for them).
    if (!busy && m_queriesLeft == 0) m_estimateTimer->start();

    // Convert Slide has no rectangle to outline on the view.
    if (m_mode == Mode::Region) emit regionChanged(requested(), w);
}

void ExtractDialog::browse() {
    const QString container = m_format->currentData().toString();
    QString path;
    if (container == QLatin1String("dicom")) {
        // DICOM is written as a folder of files: pick where, and name it.
        path = QFileDialog::getSaveFileName(this, tr("DICOM Output Folder"), m_output->text(), tr("Folder (*)"), nullptr,
                                            QFileDialog::DontConfirmOverwrite);
    } else {
        const QString suffix = extract::containerSuffix(container);
        path = QFileDialog::getSaveFileName(this, tr("Output File"), m_output->text(),
                                            tr("%1 (*%2)").arg(extract::containerLabel(container), suffix), nullptr,
                                            QFileDialog::DontConfirmOverwrite);
        if (!path.isEmpty() && !path.endsWith(suffix, Qt::CaseInsensitive)) path = extract::withSuffix(path, container);
    }
    if (path.isEmpty()) return;
    m_output->setText(QDir::toNativeSeparators(path));
    m_outputEdited = true;
}

void ExtractDialog::start() {
    extract::Job j = job();
    if (j.output.isEmpty()) {
        browse();
        j.output = QDir::fromNativeSeparators(m_output->text().trimmed());
        if (j.output.isEmpty()) return;
    }
    if (QFileInfo(j.output).absoluteFilePath() == QFileInfo(j.input).absoluteFilePath()) {
        QMessageBox::warning(this, windowTitle(), tr("The output can't be the slide itself."));
        return;
    }
    if (QFileInfo::exists(j.output)) {
        if (QMessageBox::question(this, windowTitle(), tr("%1 already exists. Replace it?").arg(QDir::toNativeSeparators(j.output))) !=
            QMessageBox::Yes)
            return;
        j.force = true;
    }

    // The annotations as they are now (the view may show another slide by
    // the time this one is written).
    m_carried.reset();
    m_carryCount = {};
    if (m_annotations && m_withAnnotations->isEnabled() && m_withAnnotations->isChecked()) {
        m_carried = std::make_unique<AnnotationModel>();
        m_carryCount = extract::carryAnnotations(*m_annotations, QRectF(written()), j.factor, m_carried.get());
    }

    QSettings st;
    st.setValue("extract/format", j.container);
    if (!j.lossless && !j.codec.isEmpty()) st.setValue("extract/codec", j.codec);
    if (m_iccEmbed->isEnabled()) st.setValue("extract/icc", icc());
    st.setValue("extract/quality", m_quality->value());
    {
        // What was left out, by type, kept for slides that lack some of them.
        QStringList dropped = st.value("extract/dropAssociated").toStringList();
        for (const auto& [type, box] : m_assoc) {
            if (!box->isEnabled()) continue;
            dropped.removeAll(type);
            if (!box->isChecked()) dropped << type;
        }
        st.setValue("extract/dropAssociated", dropped);
    }
    st.setValue("extract/annotations", m_withAnnotations->isChecked());

    m_lastOutput.clear();
    m_status->setStyleSheet(QString());
    m_open->setVisible(false);
    m_show->setVisible(false);
    // The estimate's uncompressed size, when it was for this job: the
    // compression achieved, once it's written.
    m_uncompressed = m_estimateError.isEmpty() && !m_estimateArgs.isEmpty() && m_estimateArgs == estimateArgs() ? m_estimated.uncompressed : 0;
    m_started = false;
    m_phase.clear();
    m_unit.clear();
    m_done = m_total = 0;
    m_log->clear();
    log(extract::commandLine(j));
    m_clock.start();
    m_phaseClock.start();
    setRunning(true);
    m_tick->start();
    showProgress();
    m_runner->start(j);
    updateState();  // running now: what depends on it (setRunning came before it started)
}

void ExtractDialog::log(const QString& line) {
    m_log->appendPlainText(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")) + QLatin1String("  ") + line);
}

void ExtractDialog::showProgress() {
    if (!running()) return;
    QString what;
    if (!m_started) {
        what = tr("Starting wsitools…");
    } else if (m_phase.isEmpty() && flat()) {
        // region reports only its start and end (wsitools#282).
        what = tr("Writing the image… (wsitools reports no progress for this)");
    } else if (m_phase.isEmpty()) {
        what = tr("Reading the slide…");
    } else {
        const QString name = m_phase.left(1).toUpper() + m_phase.mid(1);
        what = m_total > 0 ? tr("%1: %L2 of %L3 %4 (%5%)")
                                 .arg(name)
                                 .arg(m_done)
                                 .arg(m_total)
                                 .arg(m_unit.isEmpty() ? tr("steps") : m_unit)
                                 .arg(int(100 * m_done / m_total))
                           : tr("%1…").arg(name);
    }
    QString text = what + QStringLiteral(" · ") + tr("%1 so far").arg(extract::durationText(m_clock.elapsed()));
    // What's left, from this phase's pace, once there's enough to go by.
    const qint64 t = m_phaseClock.elapsed();
    if (m_total > 0 && m_done > 0 && m_done < m_total && t >= 3000 && m_done * 50 >= m_total) {
        const qint64 left = qint64(double(t) * double(m_total - m_done) / double(m_done));
        text += QStringLiteral(" · ") + tr("about %1 left").arg(extract::durationText(left));
    }
    m_status->setText(text);
}

void ExtractDialog::finished(bool ok, const QString& output, qint64 bytes, const QString& error, const QString& code) {
    const qint64 ms = m_clock.elapsed();
    m_tick->stop();
    setRunning(false);
    const QString took = extract::durationText(ms);
    if (!ok) {
        m_carried.reset();
        const bool canceled = code == QLatin1String("canceled");
        m_status->setText(canceled ? tr("Canceled after %1; nothing was written.").arg(took) : tr("Failed after %1: %2").arg(took, error));
        log(canceled ? tr("Canceled after %1; wsitools removed what it had written.").arg(took)
                     : tr("Failed after %1: %2").arg(took, error) + (code.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(code)));
        return;
    }
    m_lastOutput = output;
    const QLocale loc;
    QString size = loc.formattedDataSize(bytes);
    if (m_uncompressed > 0 && bytes > 0) size += QLatin1String(", ") + tr("%1:1").arg(loc.toString(double(m_uncompressed) / double(bytes), 'f', 1));
    QString text = tr("Wrote %1 (%2) in %3.").arg(QDir::toNativeSeparators(output), size, took);
    log(tr("Done in %1: %2 written, %3/s.").arg(took, loc.formattedDataSize(bytes), loc.formattedDataSize(ms > 0 ? bytes * 1000 / ms : bytes)));
    if (flat()) {
        // A picture, not a slide: nothing to annotate or turn here, and
        // OpenScope can't open it, unless its reader can after all.
        m_carried.reset();
        m_status->setText(text);
        QString err;
        const bool readable = Slide::open(output, &err) != nullptr;
        m_open->setEnabled(readable);
        m_open->setToolTip(readable ? QString() : tr("OpenScope opens whole-slide images; it can't open this one yet."));
        m_open->setVisible(true);
        m_show->setVisible(true);
        if (!m_outputEdited) m_output->setText(QDir::toNativeSeparators(extract::defaultOutput(m_src.path, m_format->currentData().toString())));
        return;
    }
    // wsitools can write what it (and so OpenScope) can't read back
    // (wsitools#277): say so, rather than offer to open it. A folder (DICOM,
    // DZI's tiles) is left to Open.
    QString readErr;
    const bool readable = QFileInfo(output).isDir() || Slide::open(output, &readErr) != nullptr;
    if (!readable) {
        m_carried.reset();
        log(tr("OpenScope can't read it back: %1").arg(readErr));
        m_status->setText(text + QLatin1Char(' ') +
                          tr("But OpenScope can't read it back (%1). That's a wsitools problem; another format or size may work.").arg(readErr));
        m_status->setStyleSheet(QStringLiteral("color: #c0392b;"));
        m_open->setEnabled(false);
        m_open->setToolTip(tr("OpenScope can't read this file."));
        m_open->setVisible(true);
        m_show->setVisible(true);
        if (!m_outputEdited) m_output->setText(QDir::toNativeSeparators(extract::defaultOutput(m_src.path, m_format->currentData().toString())));
        return;
    }
    const QString key = autosave::slideKey(output);
    if (m_carried && m_carried->featureCount()) {
        QString err;
        if (autosave::save(*m_carried, key, output, &err)) {
            text += QLatin1Char(' ') + tr("%n annotation(s) went with it", nullptr, int(m_carried->featureCount()));
            if (m_carryCount.clipped) text += tr(" (%n cut at the edge)", nullptr, m_carryCount.clipped);
            text += QLatin1Char('.');
            if (m_carryCount.dropped) text += QLatin1Char(' ') + tr("%n crossing the edge stayed behind.", nullptr, m_carryCount.dropped);
        } else {
            text += QLatin1Char(' ') + tr("Its annotations couldn't be saved: %1").arg(err);
        }
    }
    m_carried.reset();
    // Shown in OpenScope as this one is now. The new file's own default is
    // upright: wsitools doesn't turn the pixels (wsitools#138).
    viewrotation::save(key, m_src.viewRotation, 0);
    m_status->setText(text);
    m_open->setEnabled(true);
    m_open->setToolTip(QString());
    m_open->setVisible(true);
    m_show->setVisible(true);
    // The next one gets a new name.
    if (!m_outputEdited) m_output->setText(QDir::toNativeSeparators(extract::defaultOutput(m_src.path, m_format->currentData().toString())));
    if (m_openWhenDone->isChecked()) emit openRequested(output);
}

void ExtractDialog::setRunning(bool on) {
    m_progress->setVisible(on);
    m_progress->setRange(0, 0);
    m_extract->setVisible(!on);
    m_cancel->setVisible(on);
    for (QWidget* w : std::initializer_list<QWidget*>{m_output, m_x, m_y, m_w, m_h, m_scale, m_format}) w->setEnabled(!on);
    updateState();
}

// Not QDialog's closeEvent, which calls reject(), which closes.
void ExtractDialog::closeEvent(QCloseEvent* e) {
    if (running()) {
        if (QMessageBox::question(this, windowTitle(), tr("Stop writing the slide? Nothing will be written.")) != QMessageBox::Yes) {
            e->ignore();
            return;
        }
        m_runner->cancel();
    }
    emit regionChanged({}, {});
    e->accept();
}

void ExtractDialog::reject() { close(); }  // Esc: as the Close button, asking first while running
