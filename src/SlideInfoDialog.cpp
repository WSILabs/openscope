#include "SlideInfoDialog.h"

#include <QClipboard>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QTabWidget>
#include <QTableWidget>
#include <QTransform>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "Slide.h"

namespace {

QTableWidget* makeTable(const QStringList& headers, int rows) {
    auto* t = new QTableWidget(rows, int(headers.size()));
    t->setHorizontalHeaderLabels(headers);
    t->verticalHeader()->hide();
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->horizontalHeader()->setStretchLastSection(true);
    return t;
}

QString tabName(const QString& type) {
    if (type == QLatin1String("label")) return QObject::tr("Label");
    if (type == QLatin1String("overview") || type == QLatin1String("macro")) return QObject::tr("Macro");
    if (type == QLatin1String("thumbnail")) return QObject::tr("Thumbnail");
    return type.isEmpty() ? QObject::tr("Image") : type.left(1).toUpper() + type.mid(1);
}

QString bytesText(qint64 n) {
    const QLocale loc;
    return QObject::tr("%1 bytes (%2)").arg(loc.toString(n), loc.formattedDataSize(n));
}

}  // namespace

SlideInfoDialog::SlideInfoDialog(const Slide& s, QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Slide Info"));
    const SlideDetails d = s.details();
    const QLocale loc;
    QStringList text;  // for Copy

    // ---- Information ----
    auto* info = new QWidget;
    auto* form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto row = [&](const QString& name, const QString& value) {
        if (value.isEmpty()) return;
        auto* l = new QLabel(value);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        l->setWordWrap(true);
        form->addRow(name + QLatin1Char(':'), l);
        text << QStringLiteral("%1: %2").arg(name, value);
    };
    QString file = QDir::toNativeSeparators(s.path());
    if (d.files.size() > 1) file += tr(" (%n files)", nullptr, int(d.files.size()));
    row(tr("File"), file);
    row(tr("Format"), d.format);
    QString scanner = QStringList{d.manufacturer, d.model}.join(QLatin1Char(' ')).trimmed();
    if (!d.serial.isEmpty()) scanner += (scanner.isEmpty() ? QString() : QStringLiteral(", ")) + tr("serial %1").arg(d.serial);
    row(tr("Scanner"), scanner);
    row(tr("Software"), d.software.join(QStringLiteral("; ")));
    if (!d.acquired.isEmpty()) {
        // As the file states it, not turned into local time: many formats
        // (Aperio's Date and Time) record the scanner's clock with no zone.
        const QDateTime t = QDateTime::fromString(d.acquired, Qt::ISODate);
        row(tr("Scanned"), t.isValid() ? loc.toString(t.date(), QLocale::LongFormat) + QLatin1Char(' ') +
                                             loc.toString(t.time(), QLocale::ShortFormat)
                                       : d.acquired);
    }
    // Aperio's description runs its fields together with '|': let it wrap.
    QString description = d.description;
    description.replace(QLatin1Char('|'), QStringLiteral(" | "));
    row(tr("Description"), description.simplified());
    row(tr("Size"), tr("%1 × %2 px").arg(loc.toString(int(s.size().width())), loc.toString(int(s.size().height()))));
    // A plain picture: no scanner, magnification, focal planes or levels;
    // its resolution is the file's, a scale only when fine enough.
    const bool picture = s.isPlainImage();
    if (!picture) row(tr("Magnification"), s.magnification() > 0 ? QStringLiteral("%1×").arg(s.magnification()) : tr("unknown"));
    if (s.mppX() > 0)
        row(tr("Resolution"), tr("%1 × %2 µm/px").arg(s.mppX(), 0, 'f', 4).arg(s.mppY(), 0, 'f', 4));
    else if (picture && d.fileDpi > 0)
        row(tr("Resolution"), tr("none (the file says %1 dpi, a photo's or a scan's, not a scale)").arg(loc.toString(d.fileDpi, 'f', 0)));
    else
        row(tr("Resolution"), picture ? tr("none") : tr("unknown"));
    const int channelCount = s.isFluorescence() ? int(s.channels().size()) : 1;
    if (s.isFluorescence()) {
        const ChannelInfo& c0 = s.channels()[0];
        QString bits = tr("%1-bit").arg(c0.bits);
        if (c0.bitsStored != c0.bits) bits += tr(" (%1 significant)").arg(c0.bitsStored);
        row(tr("Pixels"), tr("%n fluorescence channel(s), %1", nullptr, channelCount).arg(bits));
    } else {
        row(tr("Pixels"), d.samples == 3   ? tr("RGB, %1 bits per sample").arg(d.bits)
                          : d.samples == 4 ? tr("RGBA, %1 bits per sample").arg(d.bits)
                          : d.samples == 1 ? tr("gray, %1 bits").arg(d.bits)
                                           : tr("%1 × %2 bits").arg(d.samples).arg(d.bits));
    }
    if (!picture && d.focalPlanes.size() > 1) {
        const auto [lo, hi] = std::minmax_element(d.focalPlanes.begin(), d.focalPlanes.end());
        row(tr("Focal planes"), tr("%1, from %2 to %3 µm (shown: the nominal one, %4)")
                                    .arg(d.focalPlanes.size())
                                    .arg(*lo, 0, 'g', 4)
                                    .arg(*hi, 0, 'g', 4)
                                    .arg(d.nominalFocalPlane + 1));
    } else if (!picture) {
        row(tr("Focal planes"), QStringLiteral("1"));
    }
    if (!d.levelCompression.isEmpty()) {
        QString c = d.levelCompression[0];
        // Aperio records the JPEG quality in its description ("Q=30").
        const QRegularExpressionMatch q = QRegularExpression(QStringLiteral("\\bQ=(\\d+)")).match(d.description);
        if (c == QLatin1String("JPEG") && q.hasMatch()) c += tr(", quality %1").arg(q.captured(1));
        row(tr("Compression"), c);
    }
    qint64 fileBytes = 0;
    for (const QString& f : d.files) fileBytes += QFileInfo(f).size();
    if (fileBytes > 0) {
        row(tr("File size"), bytesText(fileBytes));
        // As ImageScope reports it: level 0 uncompressed, over the file(s).
        const double raw = s.size().width() * s.size().height() * d.samples * (d.bits / 8.0) * channelCount;
        row(tr("Compression ratio"), QStringLiteral("%1 : 1").arg(raw / double(fileBytes), 0, 'f', 1));
    }
    row(tr("ICC profile"), s.iccProfile().isEmpty() ? tr("none")
                                                    : loc.formattedDataSize(s.iccProfile().size()) + (s.colorManaged() ? tr(", applied") : QString()));
    row(tr("Reader"), picture ? QStringLiteral("Qt (QImageReader)") : QStringLiteral("wsireader (libwsireader)"));

    const auto& levels = s.levels();
    QTableWidget* table = nullptr;
    if (!picture) {
        table = makeTable({tr("Level"), tr("Size"), tr("Tile"), tr("Downsample"), tr("Resolution"), tr("Compression")}, int(levels.size()));
        table->setObjectName("levels");
        text << QString() << tr("Level\tSize\tTile\tDownsample\tResolution\tCompression");
        for (int i = 0; i < int(levels.size()); ++i) {
            const LevelInfo& l = levels[i];
            const QStringList cells = {QString::number(i),
                                       QStringLiteral("%1 × %2").arg(l.width).arg(l.height),
                                       QStringLiteral("%1 × %2").arg(l.tileW).arg(l.tileH),
                                       QString::number(l.downsample, 'f', 2),
                                       s.mppX() > 0 ? tr("%1 µm/px").arg(s.mppX() * l.downsample, 0, 'f', 3) : QString(),
                                       i < d.levelCompression.size() ? d.levelCompression[i] : QString()};
            for (int c = 0; c < int(cells.size()); ++c) table->setItem(i, c, new QTableWidgetItem(cells[c]));
            text << cells.join(QLatin1Char('\t'));
        }
        table->resizeColumnsToContents();
    }

    // A fluorescence slide's channels, with what the file says of each.
    QTableWidget* channels = nullptr;
    if (s.isFluorescence()) {
        const auto& ch = s.channels();
        channels = makeTable({tr("Channel"), tr("Name"), tr("Bits"), tr("Color"), tr("Details")}, int(ch.size()));
        channels->setObjectName("channels");
        text << QString() << tr("Channel\tName\tBits\tColor\tDetails");
        for (int i = 0; i < int(ch.size()); ++i) {
            const ChannelInfo& c = ch[size_t(i)];
            channels->setItem(i, 0, new QTableWidgetItem(QString::number(i + 1)));
            channels->setItem(i, 1, new QTableWidgetItem(c.name));
            const QString bits = c.bitsStored == c.bits ? QString::number(c.bits) : tr("%1 of %2").arg(c.bitsStored).arg(c.bits);
            channels->setItem(i, 2, new QTableWidgetItem(bits));
            auto* color = new QTableWidgetItem(c.fileColor.isValid() ? c.fileColor.name() : tr("none"));
            if (c.fileColor.isValid()) {
                QPixmap pm(12, 12);
                pm.fill(c.fileColor);
                color->setIcon(QIcon(pm));
            }
            channels->setItem(i, 3, color);
            QStringList details;
            for (const auto& [k, v] : c.properties) details << QStringLiteral("%1: %2").arg(k, v);
            auto* dt = new QTableWidgetItem(details.join(QStringLiteral("; ")));
            dt->setToolTip(details.join(QLatin1Char('\n')));
            channels->setItem(i, 4, dt);
            text << QStringList{QString::number(i + 1), c.name, bits, color->text(), details.join(QStringLiteral("; "))}.join(QLatin1Char('\t'));
        }
        channels->resizeColumnsToContents();
    }
    auto* infoLayout = new QVBoxLayout(info);
    infoLayout->addLayout(form);
    if (table) infoLayout->addWidget(table, 1);
    else infoLayout->addStretch(1);
    if (channels) infoLayout->addWidget(channels, 1);

    auto* tabs = new QTabWidget;
    tabs->addTab(info, tr("Information"));

    // ---- Metadata ----
    if (!d.properties.empty()) {
        auto* page = new QWidget;
        auto* filter = new QLineEdit;
        filter->setObjectName("filter");
        filter->setPlaceholderText(tr("Filter"));
        filter->setClearButtonEnabled(true);
        auto* props = makeTable({tr("Property"), tr("Value")}, int(d.properties.size()));
        props->setObjectName("properties");
        text << QString() << tr("Property\tValue");
        for (int i = 0; i < int(d.properties.size()); ++i) {
            const auto& [k, v] = d.properties[size_t(i)];
            props->setItem(i, 0, new QTableWidgetItem(k));
            auto* value = new QTableWidgetItem(v.simplified());  // some run over lines (Iris's description)
            value->setToolTip(v);
            props->setItem(i, 1, value);
            text << k + QLatin1Char('\t') + v.simplified();
        }
        props->resizeColumnToContents(0);
        connect(filter, &QLineEdit::textChanged, props, [props](const QString& f) {
            for (int i = 0; i < props->rowCount(); ++i)
                props->setRowHidden(i, !f.isEmpty() && !props->item(i, 0)->text().contains(f, Qt::CaseInsensitive) &&
                                           !props->item(i, 1)->text().contains(f, Qt::CaseInsensitive));
        });
        auto* l = new QVBoxLayout(page);
        l->addWidget(filter);
        l->addWidget(props);
        tabs->addTab(page, tr("Metadata (%1)").arg(d.properties.size()));
    }

    // ---- associated images ----
    for (const SlideDetails::Associated& a : d.associated) {
        const QByteArray type = a.type.toUtf8();
        QImage img = s.associatedImage(type.constData(), 1024);
        if (img.isNull()) continue;
        if (a.type == QLatin1String("label") && s.labelRotation())
            img = img.transformed(QTransform().rotate(s.labelRotation()));
        auto* page = new QWidget;
        auto* picture = new QLabel;
        picture->setAlignment(Qt::AlignCenter);
        picture->setPixmap(QPixmap::fromImage(img));
        auto* scroll = new QScrollArea;
        scroll->setWidget(picture);
        scroll->setWidgetResizable(true);
        auto* caption = new QLabel(tr("%1 × %2 px, %3").arg(a.size.width()).arg(a.size.height()).arg(a.compression));
        auto* l = new QVBoxLayout(page);
        l->addWidget(scroll, 1);
        l->addWidget(caption);
        tabs->addTab(page, tabName(a.type));
    }

    m_text = text.join(QLatin1Char('\n')) + QLatin1Char('\n');
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QPushButton* copy = buttons->addButton(tr("&Copy"), QDialogButtonBox::ActionRole);
    copy->setToolTip(tr("Copy all of it as text"));
    connect(copy, &QPushButton::clicked, this, [this] { QGuiApplication::clipboard()->setText(m_text); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tabs, 1);
    layout->addWidget(buttons);
    resize(channels ? 800 : 680, channels ? 720 : 640);
}
