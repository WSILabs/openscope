#include "TissueDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QThreadPool>
#include <QVBoxLayout>

#include <cmath>

#include "Slide.h"

namespace {
constexpr int kPreviewSide = 560;
const QRgb kTissueTint = qRgb(0, 170, 90), kGlassTint = qRgb(40, 110, 230);
}  // namespace

TissueDialog::TissueDialog(const Slide* slide, QWidget* parent)
    : QDialog(parent), m_slide(slide), m_cancel(std::make_shared<std::atomic<bool>>(false)) {
    setWindowTitle(tr("Find Tissue"));
    const bool scaled = slide && slide->mppX() > 0 && slide->mppY() > 0;

    m_preview = new QLabel;
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setMinimumSize(kPreviewSide, kPreviewSide * 2 / 3);
    m_preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    m_status = new QLabel;
    m_status->setWordWrap(true);
    m_status->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_status->setMinimumHeight(m_status->fontMetrics().lineSpacing() * 4);

    m_output = new QComboBox;
    m_output->addItem(tr("Tissue"), TissueOnly);
    m_output->addItem(tr("Background (glass)"), BackgroundOnly);
    m_output->addItem(tr("Tissue and background"), Both);

    m_detail = new QComboBox;
    m_detail->addItem(tr("Standard"), tissue::kLongSide);
    m_detail->addItem(tr("Fine (slower)"), tissue::kFineLongSide);
    m_detail->setToolTip(tr("How big a picture of the slide to work on. Fine keeps thinner septa, "
                            "so more fat is found."));

    m_auto = new QCheckBox(tr("Automatic"));
    m_auto->setToolTip(tr("Just above the glass's own variation in color"));
    m_threshold = new QDoubleSpinBox;
    m_threshold->setRange(1, 60);
    m_threshold->setDecimals(1);
    m_threshold->setSingleStep(0.5);
    m_threshold->setSuffix(tr(" ΔE"));
    m_threshold->setToolTip(tr("How different from the glass's color a pixel must be to count as tissue "
                               "(CIELAB ΔE; about 2.3 is just noticeable). Lower finds paler tissue, "
                               "and more dust and coverslip edge."));
    auto* thresholdRow = new QHBoxLayout;
    thresholdRow->addWidget(m_auto);
    thresholdRow->addWidget(m_threshold, 1);

    m_bridge = new QDoubleSpinBox;
    m_bridge->setDecimals(0);
    m_bridge->setRange(0, scaled ? 500 : 50);
    m_bridge->setSingleStep(scaled ? 10 : 1);
    m_bridge->setSuffix(scaled ? QStringLiteral(" µm") : QStringLiteral(" px"));
    m_bridge->setToolTip(tr("Gaps between tissue up to this wide are bridged, joining nearby pieces "
                            "and the septa around fat cells"));

    auto areaSpin = [scaled] {
        auto* s = new QDoubleSpinBox;
        s->setDecimals(scaled ? 3 : 0);
        s->setRange(0, scaled ? 100 : 1e7);
        s->setSingleStep(scaled ? 0.005 : 10);
        s->setSuffix(scaled ? QStringLiteral(" mm²") : QStringLiteral(" px"));
        return s;
    };
    m_minPiece = areaSpin();
    m_minPiece->setToolTip(tr("Tissue pieces smaller than this (dust, debris) are left out"));
    m_minHole = areaSpin();
    m_minHole->setToolTip(tr("Holes in the tissue smaller than this (fat cells, small tears) are filled"));
    m_allHoles = new QCheckBox(tr("All"));
    m_allHoles->setToolTip(tr("Fill every hole: outer borders only (lumens and tears too)"));
    auto* holeRow = new QHBoxLayout;
    holeRow->addWidget(m_minHole, 1);
    holeRow->addWidget(m_allHoles);

    QSettings st;
    m_output->setCurrentIndex(std::clamp(st.value("tissue/output", 0).toInt(), 0, 2));
    m_detail->setCurrentIndex(std::clamp(st.value("tissue/detail", 0).toInt(), 0, 1));
    m_auto->setChecked(st.value("tissue/auto", true).toBool());
    m_threshold->setValue(st.value("tissue/threshold", 8.0).toDouble());
    m_bridge->setValue(st.value(scaled ? "tissue/bridgeUm" : "tissue/bridgePx", scaled ? 20 : 2).toDouble());
    m_minPiece->setValue(st.value(scaled ? "tissue/minPieceMm2" : "tissue/minPiecePx", scaled ? 0.01 : 50).toDouble());
    m_minHole->setValue(st.value(scaled ? "tissue/minHoleMm2" : "tissue/minHolePx", scaled ? 0.02 : 100).toDouble());
    m_allHoles->setChecked(st.value("tissue/allHoles", false).toBool());
    m_threshold->setEnabled(!m_auto->isChecked());
    m_minHole->setEnabled(!m_allHoles->isChecked());

    auto* form = new QFormLayout;
    form->addRow(tr("Find:"), m_output);
    form->addRow(tr("Detail:"), m_detail);
    form->addRow(tr("Threshold:"), thresholdRow);
    form->addRow(tr("Bridge gaps up to:"), m_bridge);
    form->addRow(tr("Smallest piece:"), m_minPiece);
    form->addRow(tr("Fill holes under:"), holeRow);

    auto* legend = new QLabel(tr("<span style='color:%1'>■</span> tissue &nbsp; <span style='color:%2'>■</span> background")
                                  .arg(QColor(kTissueTint).name(), QColor(kGlassTint).name()));

    m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_buttons->button(QDialogButtonBox::Ok)->setText(tr("Add"));
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
    connect(m_buttons, &QDialogButtonBox::accepted, this, [this] {
        saveSettings();
        accept();
    });
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* side = new QVBoxLayout;
    side->addLayout(form);
    side->addWidget(legend);
    side->addWidget(m_status);
    side->addStretch(1);
    auto* top = new QHBoxLayout;
    top->addWidget(m_preview, 1);
    top->addLayout(side);
    auto* lay = new QVBoxLayout(this);
    lay->addLayout(top, 1);
    lay->addWidget(m_buttons);

    for (QDoubleSpinBox* s : {m_threshold, m_bridge, m_minPiece, m_minHole})
        connect(s, &QDoubleSpinBox::valueChanged, this, &TissueDialog::update);
    connect(m_output, &QComboBox::currentIndexChanged, this, &TissueDialog::update);
    connect(m_detail, &QComboBox::currentIndexChanged, this, &TissueDialog::load);
    connect(m_auto, &QCheckBox::toggled, this, [this](bool on) {
        m_threshold->setEnabled(!on);
        update();
    });
    connect(m_allHoles, &QCheckBox::toggled, this, [this](bool on) {
        m_minHole->setEnabled(!on);
        update();
    });
    load();
}

TissueDialog::~TissueDialog() { *m_cancel = true; }

void TissueDialog::load() {
    *m_cancel = true;  // a read still running is dropped
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    m_image = QImage();
    m_mask.clear();
    m_shown = QImage();
    m_preview->setPixmap({});
    m_preview->setText(tr("Reading the slide…"));
    m_status->clear();
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
    QPointer<TissueDialog> self(this);
    auto cancel = m_cancel;
    const Slide* slide = m_slide;
    const int longSide = m_detail->currentData().toInt();
    QThreadPool::globalInstance()->start([self, cancel, slide, longSide] {
        // The edge picture, and the picture averaged down from it.
        const QImage edge = slide ? tissue::slideImage(*slide, tissue::kEdgeLongSide, cancel.get()) : QImage();
        if (*cancel) return;
        const int scale = edge.isNull() ? 1 : std::max(1, int(std::lround(double(std::max(edge.width(), edge.height())) / longSide)));
        QImage img = tissue::shrink(edge, scale);
        auto sc = std::make_shared<tissue::Scores>(img.isNull() ? tissue::Scores{} : tissue::score(img, edge, scale));
        QMetaObject::invokeMethod(self, [self, cancel, img, sc] {
            if (self && !*cancel) self->loaded(img, std::move(*sc));
        }, Qt::QueuedConnection);
    });
}

void TissueDialog::loaded(QImage img, tissue::Scores&& sc) {
    if (img.isNull()) {
        m_preview->setText(tr("Couldn't read the slide."));
        return;
    }
    m_image = std::move(img);
    m_scores = std::move(sc);
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(true);
    update();
}

double TissueDialog::umPerPx() const {
    if (!m_slide || m_slide->mppX() <= 0 || m_slide->mppY() <= 0 || m_image.isNull()) return 0;
    const double umX = m_slide->mppX() * m_slide->size().width() / m_image.width();
    const double umY = m_slide->mppY() * m_slide->size().height() / m_image.height();
    return std::sqrt(umX * umY);
}

tissue::Params TissueDialog::params() const {
    tissue::Params p;
    p.threshold = m_auto->isChecked() ? 0 : m_threshold->value();
    const double um = umPerPx();
    // Areas in mm² (or px), lengths in µm (or px), to picture px.
    const double area = um > 0 ? 1e6 / (um * um) : 1, length = um > 0 ? 1 / um : 1;
    p.closeRadius = int(std::lround(m_bridge->value() * length / 2));
    p.minPiece = int(std::lround(m_minPiece->value() * area));
    p.minHole = int(std::lround(m_minHole->value() * area));
    p.fillAllHoles = m_allHoles->isChecked();
    return p;
}

void TissueDialog::update() {
    if (m_image.isNull()) return;
    if (m_auto->isChecked()) {
        const QSignalBlocker block(m_threshold);
        m_threshold->setValue(m_scores.autoThreshold);
    }
    m_mask = tissue::mask(m_scores, params());

    // The picture, with what will be added tinted.
    const int out = m_output->currentData().toInt();
    m_shown = m_image.convertToFormat(QImage::Format_RGB32);
    size_t tissuePx = 0;
    for (int y = 0; y < m_shown.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(m_shown.scanLine(y));
        for (int x = 0; x < m_shown.width(); ++x) {
            const bool t = m_mask[size_t(y) * m_shown.width() + x];
            tissuePx += t;
            if (t ? out == BackgroundOnly : out == TissueOnly) continue;
            const QRgb c = t ? kTissueTint : kGlassTint, p = row[x];
            row[x] = qRgb((qRed(p) * 3 + qRed(c) * 2) / 5, (qGreen(p) * 3 + qGreen(c) * 2) / 5, (qBlue(p) * 3 + qBlue(c) * 2) / 5);
        }
    }
    showPreview();

    const double um = umPerPx();
    const double pct = 100.0 * double(tissuePx) / double(m_mask.size());
    QString text = um > 0 ? tr("Tissue: %1 mm² (%2% of the slide)").arg(tissuePx * um * um / 1e6, 0, 'f', 1).arg(pct, 0, 'f', 1)
                          : tr("Tissue: %1% of the slide").arg(pct, 0, 'f', 1);
    text += QStringLiteral("\n") + tr("Automatic threshold: %1 ΔE").arg(m_scores.autoThreshold, 0, 'f', 1);
    if (um > 0) text += QStringLiteral("\n") + tr("Picture: %1 × %2 px, %3 µm/px").arg(m_image.width()).arg(m_image.height()).arg(um, 0, 'f', 1);
    m_status->setText(text);
}

void TissueDialog::showPreview() {
    if (m_shown.isNull()) return;
    m_preview->setPixmap(QPixmap::fromImage(m_shown.scaled(m_preview->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation)));
}

void TissueDialog::resizeEvent(QResizeEvent* e) {
    QDialog::resizeEvent(e);
    showPreview();
}

void TissueDialog::saveSettings() const {
    QSettings st;
    const bool scaled = m_slide && m_slide->mppX() > 0 && m_slide->mppY() > 0;
    st.setValue("tissue/output", m_output->currentIndex());
    st.setValue("tissue/detail", m_detail->currentIndex());
    st.setValue("tissue/auto", m_auto->isChecked());
    st.setValue("tissue/threshold", m_threshold->value());
    st.setValue(scaled ? "tissue/bridgeUm" : "tissue/bridgePx", m_bridge->value());
    st.setValue(scaled ? "tissue/minPieceMm2" : "tissue/minPiecePx", m_minPiece->value());
    st.setValue(scaled ? "tissue/minHoleMm2" : "tissue/minHolePx", m_minHole->value());
    st.setValue("tissue/allHoles", m_allHoles->isChecked());
}

std::vector<TissueDialog::Result> TissueDialog::results() const {
    std::vector<Result> out;
    if (m_image.isNull() || m_mask.empty()) return out;
    const int which = m_output->currentData().toInt();
    const QSizeF size = m_slide->size();
    // The border found again on the edge picture.
    const std::vector<uint8_t> fine = tissue::refine(m_scores, m_mask, params());
    const bool refined = fine.size() != m_mask.size();
    const int w = refined ? m_scores.ew : m_scores.w, h = refined ? m_scores.eh : m_scores.h;
    if (which != BackgroundOnly) {
        geom::MultiPolygon mp = tissue::outline(fine, w, h, size, false);
        if (!mp.empty()) out.push_back({QStringLiteral("Tissue"), std::move(mp)});
    }
    if (which != TissueOnly) {
        geom::MultiPolygon mp = tissue::outline(fine, w, h, size, true);
        if (!mp.empty()) out.push_back({QStringLiteral("Background"), std::move(mp)});
    }
    return out;
}
