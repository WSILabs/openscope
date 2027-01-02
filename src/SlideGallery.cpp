#include "SlideGallery.h"

#include <QDir>
#include <QClipboard>
#include <QDirIterator>
#include <QGuiApplication>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMainWindow>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QTransform>
#include <QVariantAnimation>
#include <QHoverEvent>
#include <QFile>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMouseEvent>
#include <QConicalGradient>
#include <QPainter>
#include <QPointer>
#include <QProcess>
#include <QSettings>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QThreadPool>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>

#include "AppPaths.h"
#include "Autosave.h"
#include "ChannelsPanel.h"
#include "LabelOrientation.h"
#include "ViewRotation.h"
#include "Icons.h"
#include "Slide.h"

namespace slidefolder {

namespace {
// What File > Open offers, less .dcm (DICOM slides are found per series).
const QStringList kSlideSuffixes = {"svs", "ndpi", "tif", "tiff", "bif", "scn", "dzi", "szi", "iris", "mrxs"};

// Folders that belong to a slide file beside them: a DZI's tiles
// (name_files), exported associated images (name_associated) and a MIRAX
// slide's data (name, beside name.mrxs).
bool isSlidePart(const QFileInfo& fi) {
    const QString n = fi.fileName();
    if (n.endsWith(QLatin1String("_files")) || n.endsWith(QLatin1String("_associated"))) return true;
    // A MIRAX slide's data folder (Slidedat.ini and its data files), beside
    // its .mrxs: the slide is listed once, as the .mrxs.
    return QFileInfo::exists(fi.dir().filePath(n + QLatin1String(".mrxs")));
}

void collect(const QString& dir, bool recursive, bool top, QStringList* out) {
    const QStringList dicom = dicomSlides(dir);
    // A subfolder that is one DICOM slide is listed as the folder; its
    // subfolders aren't searched.
    if (!top && dicom.size() == 1 && dicom.first() == dir) {
        out->append(dir);
        return;
    }
    if (!(top && dicom.size() == 1)) *out += dicom;  // several series: one entry each
    const QFileInfoList entries = QDir(dir).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo& fi : entries) {
        if (fi.isDir()) {
            if (isSlidePart(fi)) continue;
            const QStringList sub = dicomSlides(fi.absoluteFilePath());
            if (!sub.isEmpty()) *out += sub;
            else if (recursive) collect(fi.absoluteFilePath(), true, false, out);
        } else if (kSlideSuffixes.contains(fi.suffix().toLower())) {
            out->append(fi.absoluteFilePath());
        }
    }
}

// Natural order, ignoring case: "case2" before "case10". (QCollator's
// numeric mode needs ICU, which not every Qt build has: Linux builds
// without it compare digits as text.)
bool naturalLess(const QString& a, const QString& b) {
    qsizetype i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (a[i].isDigit() && b[j].isDigit()) {
            qsizetype ie = i, je = j;
            while (ie < a.size() && a[ie].isDigit()) ++ie;
            while (je < b.size() && b[je].isDigit()) ++je;
            // Compare the numbers by value: skip leading zeros, then the
            // longer is larger, else digit by digit.
            qsizetype is = i, js = j;
            while (is + 1 < ie && a[is] == QLatin1Char('0')) ++is;
            while (js + 1 < je && b[js] == QLatin1Char('0')) ++js;
            if (ie - is != je - js) return ie - is < je - js;
            for (qsizetype k = 0; k < ie - is; ++k)
                if (a[is + k] != b[js + k]) return a[is + k] < b[js + k];
            i = ie;
            j = je;
            continue;
        }
        const QChar ca = a[i].toCaseFolded(), cb = b[j].toCaseFolded();
        if (ca != cb) return ca < cb;
        ++i;
        ++j;
    }
    if (a.size() - i != b.size() - j) return a.size() - i < b.size() - j;
    return a < b;  // equal but for case or zeros: a stable, total order
}

}  // namespace

QStringList dicomSlides(const QString& dir) {
    const QList<DicomSeries> series = Slide::dicomSeries(dir);
    if (series.isEmpty()) return {};
    if (series.size() == 1) return {QDir(dir).absolutePath()};
    QStringList out;
    for (const DicomSeries& d : series) out << QFileInfo(d.openPath).absoluteFilePath();
    std::sort(out.begin(), out.end());
    return out;
}

bool isSlideFolder(const QString& dir) {
    const QStringList d = dicomSlides(dir);
    return d.size() == 1 && d.first() == QDir(dir).absolutePath();
}

QStringList slidesIn(const QString& dir, bool recursive) {
    QStringList out;
    collect(QDir(dir).absolutePath(), recursive, true, &out);
    std::sort(out.begin(), out.end(), naturalLess);
    out.removeDuplicates();
    return out;
}

}  // namespace slidefolder

namespace {

// The slide's label, at most maxSide, turned so its text reads upright: by
// the format's rule, or, with Preferences > Slides > Label orientation set to
// detect, by what the detector finds when it's sure enough (else the format's
// rule). Detection reads the label larger (kDetectSide), as small copies make
// it less sure and sometimes wrong.
QImage uprightLabel(const Slide& s, int maxSide) {
    const bool detect = QSettings().value("labels/orientation").toString() == QLatin1String("detect");
    QImage label = s.associatedImage("label", detect ? std::max(maxSide, labelorientation::kDetectSide) : maxSide);
    if (label.isNull()) return label;
    int rot = s.labelRotation();
    if (detect) {
        const labelorientation::Result r = labelorientation::detect(label);
        if (r.confidence >= labelorientation::kMinConfidence) rot = r.rotation;
        if (std::max(label.width(), label.height()) > maxSide)
            label = label.scaled(maxSide, maxSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    return rot ? label.transformed(QTransform().rotate(rot)) : label;
}

enum Role {
    PathRole = Qt::UserRole + 1,
    ThumbRole,   // QImage
    LabelRole,   // QImage
    StateRole,   // State
    CountRole,   // int: saved annotations (-1: none saved)
    CurrentRole, // bool: the slide shown
    NameRole,    // QString: a DICOM series' own name, before telling duplicates apart
    IccRole,     // bool: the slide has an ICC profile
    IndexRole,   // SlideGallery::IndexState: finding where its tiles are
    PictureRole  // bool: a plain picture (no label): its thumbnail fills the card
};
enum State { Pending, Loaded, Failed };

// The card's parts, in device-independent pixels.
constexpr int kPad = 6, kGap = 6, kBox = 96, kThumbW = 160, kNameH = 18;
constexpr int kCardW = kPad + kBox + kGap + kThumbW + kPad;
constexpr int kCardH = kPad + kBox + 4 + kNameH + kPad;
// Pictures are read at twice the box size, for high-DPI screens.
constexpr int kReadLabel = 2 * kBox, kReadThumb = 2 * kThumbW;
constexpr int kReadPicture = 2 * (kBox + kGap + kThumbW);

QString normPath(const QString& p) {
    return p.isEmpty() ? QString() : QDir::cleanPath(QFileInfo(p).absoluteFilePath());
}

// The card's close button (top right, shown on hover), in view coordinates.
QRect closeRect(const QRect& card) {
    return QRect(card.right() - 2 - 22, card.top() + 4, 20, 20);
}

class CardDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return {kCardW, kCardH}; }

    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& idx) const override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        p->setRenderHint(QPainter::SmoothPixmapTransform);
        const QRectF card = QRectF(opt.rect).adjusted(2, 2, -2, -2);
        const QPalette& pal = opt.palette;
        // The selection follows the shown slide (setCurrent), so only that
        // is marked: a highlight border and a tint.
        const bool hover = opt.state & QStyle::State_MouseOver;
        const bool current = idx.data(CurrentRole).toBool();
        QColor bg = hover ? pal.color(QPalette::AlternateBase) : pal.color(QPalette::Base);
        if (current) {
            const QColor tint = pal.color(QPalette::Highlight);
            bg = QColor::fromRgbF(bg.redF() * 0.75 + tint.redF() * 0.25, bg.greenF() * 0.75 + tint.greenF() * 0.25,
                                  bg.blueF() * 0.75 + tint.blueF() * 0.25);
        }
        p->setPen(current ? QPen(pal.color(QPalette::Highlight), 2.5) : QPen(pal.color(QPalette::Mid), 1));
        p->setBrush(bg);
        p->drawRoundedRect(card, 5, 5);

        const QRectF labelBox(card.left() + kPad - 2, card.top() + kPad - 2, kBox, kBox);
        // A picture has no label, and never will: its thumbnail takes both boxes.
        const bool picture = idx.data(PictureRole).toBool();
        const QRectF thumbBox = picture ? QRectF(labelBox.left(), labelBox.top(), kBox + kGap + kThumbW, kBox)
                                        : QRectF(labelBox.right() + kGap, labelBox.top(), kThumbW, kBox);
        const int state = idx.data(StateRole).toInt();
        auto drawFit = [&](const QRectF& box, const QImage& img, const QString& empty) {
            p->setPen(Qt::NoPen);
            p->setBrush(pal.color(QPalette::Window));
            p->drawRect(box);
            if (!img.isNull()) {
                QSizeF s = img.size().scaled(box.size().toSize(), Qt::KeepAspectRatio);
                QRectF r(QPointF(), s);
                r.moveCenter(box.center());
                p->drawImage(r, img);
            } else {
                p->setPen(pal.color(QPalette::PlaceholderText));
                p->drawText(box, Qt::AlignCenter | Qt::TextWordWrap, empty);
            }
        };
        const QString none = state == Pending ? QStringLiteral("…") : QString();
        if (!picture) drawFit(labelBox, idx.data(LabelRole).value<QImage>(), state == Loaded ? QObject::tr("no label") : none);
        drawFit(thumbBox, idx.data(ThumbRole).value<QImage>(),
                state == Failed ? QObject::tr("can't open") : state == Loaded ? QObject::tr("no thumbnail") : none);

        // Name, with the count of saved annotations at its right.
        QRectF nameBox(labelBox.left(), labelBox.bottom() + 4, thumbBox.right() - labelBox.left(), kNameH);
        const int saved = idx.data(CountRole).isValid() ? idx.data(CountRole).toInt() : -1;
        if (saved > 0) {
            QFont small = opt.font;
            small.setPointSizeF(small.pointSizeF() * 0.85);
            const QString n = QLocale().toString(saved);
            const int textW = QFontMetrics(small).horizontalAdvance(n);
            const QRectF pill(nameBox.right() - (textW + 26), nameBox.top() + 1, textW + 26, kNameH - 2);
            p->setPen(Qt::NoPen);
            p->setBrush(pal.color(QPalette::Window));
            p->drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);
            faIcon(QStringLiteral("draw-polygon")).paint(p, QRect(int(pill.left() + 6), int(pill.top() + 2), 12, 12));
            p->setFont(small);
            p->setPen(pal.color(QPalette::Text));
            p->drawText(pill.adjusted(21, 0, -5, 0), Qt::AlignLeft | Qt::AlignVCenter, n);
            nameBox.setRight(pill.left() - 4);
        }
        // Its tiles couldn't all be found (the file is damaged, or couldn't
        // be read then): a warning, and the tooltip says more.
        if (idx.data(IndexRole).toInt() == SlideGallery::IndexFailed) {
            const QRectF icon(nameBox.right() - 14, nameBox.center().y() - 7, 14, 14);
            paintFaIcon(p, icon, QStringLiteral("triangle-exclamation"), QColor(220, 140, 20));
            nameBox.setRight(icon.left() - 4);
        }
        // An ICC profile: the palette in full color when it's applied
        // (Color Management on), gray when it isn't.
        if (idx.data(IccRole).toBool()) {
            const QRectF icon(nameBox.right() - 14, nameBox.center().y() - 7, 14, 14);
            const bool applied = opt.widget && opt.widget->property("colorManaged").toBool();
            if (applied) {
                QConicalGradient rainbow(QPointF(7, 7), 90);
                const QColor stops[] = {QColor(230, 60, 60), QColor(240, 180, 40), QColor(70, 180, 80),
                                        QColor(50, 150, 230), QColor(160, 80, 210), QColor(230, 60, 60)};
                for (int i = 0; i < 6; ++i) rainbow.setColorAt(i / 5.0, stops[i]);
                paintFaIcon(p, icon, QStringLiteral("palette"), rainbow);
            } else {
                paintFaIcon(p, icon, QStringLiteral("palette"), pal.color(QPalette::Disabled, QPalette::Text));
            }
            nameBox.setRight(icon.left() - 4);
        }
        QFont f = opt.font;
        f.setBold(current);
        p->setFont(f);
        p->setPen(pal.color(state == Failed ? QPalette::PlaceholderText : QPalette::Text));
        const QString name = QFontMetrics(f).elidedText(idx.data(Qt::DisplayRole).toString(), Qt::ElideMiddle, int(nameBox.width()));
        p->drawText(nameBox, Qt::AlignLeft | Qt::AlignVCenter, name);

        // Close button, on hover.
        if (hover) {
            const QRectF c = closeRect(opt.rect);
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(0, 0, 0, 150));
            p->drawEllipse(c);
            p->setPen(QPen(Qt::white, 1.6, Qt::SolidLine, Qt::RoundCap));
            const QRectF x = c.adjusted(6.5, 6.5, -6.5, -6.5);
            p->drawLine(x.topLeft(), x.bottomRight());
            p->drawLine(x.topRight(), x.bottomLeft());
        }
        p->restore();
    }
};

}  // namespace

SlideGallery::SlideGallery(QWidget* parent) : QWidget(parent) {
    m_title = new QLabel;
    m_title->setWordWrap(true);
    m_filter = new QLineEdit;
    m_filter->setPlaceholderText(tr("Filter by name"));
    m_filter->setClearButtonEnabled(true);

    m_model = new QStandardItemModel(this);
    m_proxy = new QSortFilterProxyModel(this);
    m_proxy->setSourceModel(m_model);
    m_proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    connect(m_filter, &QLineEdit::textChanged, m_proxy, &QSortFilterProxyModel::setFilterFixedString);

    m_list = new QListView;
    m_list->setModel(m_proxy);
    m_list->setItemDelegate(new CardDelegate(m_list));
    m_list->setViewMode(QListView::IconMode);
    m_list->setFlow(QListView::LeftToRight);
    m_list->setWrapping(true);
    m_list->setResizeMode(QListView::Adjust);
    m_list->setMovement(QListView::Static);
    m_list->setUniformItemSizes(true);
    m_list->setSpacing(2);
    m_list->setMouseTracking(true);
    m_list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    // One column of cards at a fixed width (panelWidth): never a horizontal
    // scroll bar, and the vertical one always there, so the width doesn't
    // change as slides are added.
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->viewport()->installEventFilter(this);
    m_list->viewport()->setAttribute(Qt::WA_Hover);
    connect(m_list, &QListView::clicked, this, [this](const QModelIndex& idx) {
        if (!idx.isValid()) return;
        const QString path = idx.data(PathRole).toString();
        if (closeRect(m_list->visualRect(idx)).contains(m_pressPos)) emit closeRequested(path);
        else emit openRequested(path);
    });
    connect(m_list, &QListView::activated, this, [this](const QModelIndex& idx) {  // Enter
        if (idx.isValid()) emit openRequested(idx.data(PathRole).toString());
    });
    connect(m_list, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        const QModelIndex idx = m_list->indexAt(pos);
        QMenu menu(this);
        if (idx.isValid()) {
            const QString path = idx.data(PathRole).toString();
            menu.addAction(tr("&Open"), this, [this, path] { emit openRequested(path); });
            menu.addAction(faIcon(QStringLiteral("circle-info")), tr("Slide &Info…"), this, [this, path] { emit infoRequested(path); });
            menu.addSeparator();
            menu.addAction(faIcon(QStringLiteral("copy")), tr("Copy &Path"), this,
                           [path] { QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(path)); });
            menu.addAction(faIcon(QStringLiteral("folder-open")), tr("Show in &Folder"), this,
                           [path] { apppaths::showInFileManager(path); });
            menu.addSeparator();
            menu.addAction(faIcon(QStringLiteral("xmark")), tr("&Close"), this, [this, path] { emit closeRequested(path); });
            QAction* others = menu.addAction(tr("Close &Others"), this, [this, path] { emit closeOthersRequested(path); });
            others->setEnabled(count() > 1);
            menu.addSeparator();
        }
        QAction* all = menu.addAction(tr("Close &All"), this, [this] { emit closeAllRequested(); });
        all->setEnabled(count() > 0);
        menu.exec(m_list->viewport()->mapToGlobal(pos));
    });

    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);
    lay->addWidget(m_title);
    lay->addWidget(m_filter);
    lay->addWidget(m_list, 1);

    m_pool = new QThreadPool(this);
    m_pool->setMaxThreadCount(std::clamp(QThread::idealThreadCount() / 2, 1, 4));
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    updateTitle();
}

SlideGallery::~SlideGallery() {
    *m_cancel = true;
    m_pool->clear();
    m_pool->waitForDone();
}

bool SlideGallery::eventFilter(QObject* o, QEvent* e) {
    if (o == m_list->viewport() && e->type() == QEvent::MouseButtonPress)
        m_pressPos = static_cast<QMouseEvent*>(e)->position().toPoint();
    return QWidget::eventFilter(o, e);
}

int SlideGallery::count() const {
    return m_model->rowCount();
}

int SlideGallery::panelWidth() const {
    const QMargins m = layout()->contentsMargins();
    const int scrollBar = m_list->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, m_list);
    // A card with the list's spacing either side, the list's frame, the
    // scroll bar, the panel's margins, and a pixel or two of slack.
    return m.left() + m.right() + 2 * m_list->frameWidth() + kCardW + 2 * m_list->spacing() + scrollBar + 2;
}

bool SlideGallery::contains(const QString& path) const {
    return m_items.contains(normPath(path).toLower());
}

QStringList SlideGallery::slides() const {
    QStringList out;
    for (int r = 0; r < m_model->rowCount(); ++r) out << m_model->item(r)->data(PathRole).toString();
    return out;
}

void SlideGallery::updateTitle() {
    m_title->setText(count() ? tr("%n slide(s) open", nullptr, count())
                             : tr("No slides open. Open slides (Ctrl+O) or a folder of them (Ctrl+Shift+O), or drop them on the window."));
}

int SlideGallery::addSlides(const QStringList& paths, std::shared_ptr<const Slide> open) {
    int added = 0;
    for (const QString& p : paths) {
        const QString path = normPath(p);
        if (path.isEmpty() || m_items.contains(path.toLower())) continue;
        const QFileInfo fi(path);
        // One series of a folder of DICOM files: the folder for now, the
        // slide's name once its header is read.
        auto* item = new QStandardItem(fi.suffix().compare(QLatin1String("dcm"), Qt::CaseInsensitive) == 0
                                           ? QStringLiteral("%1 / %2").arg(fi.dir().dirName(), fi.fileName())
                                           : fi.fileName());
        item->setData(path, PathRole);
        item->setData(Pending, StateRole);
        item->setData(path.compare(m_current, Qt::CaseInsensitive) == 0, CurrentRole);
        item->setToolTip(QDir::toNativeSeparators(path));
        m_model->appendRow(item);
        m_items.insert(path.toLower(), item);
        load(path, open && normPath(open->path()).compare(path, Qt::CaseInsensitive) == 0 ? open : nullptr);
        ++added;
    }
    if (added) updateTitle();
    return added;
}

void SlideGallery::removeSlide(const QString& path) {
    QStandardItem* item = m_items.take(normPath(path).toLower());
    if (!item) return;
    m_model->removeRow(item->row());
    setCurrent(m_current);  // the view moved its selection to a neighbor
    updateTitle();
    // The card that slid under the mouse shows its hover look and ✕ now,
    // not at the next mouse move.
    QTimer::singleShot(0, this, &SlideGallery::refreshHover);
}

void SlideGallery::refreshHover() {
    QWidget* vp = m_list->viewport();
    const QPoint local = vp->mapFromGlobal(QCursor::pos());
    if (!vp->rect().contains(local)) return;
    QHoverEvent move(QEvent::HoverMove, local, QCursor::pos(), local);
    QCoreApplication::sendEvent(vp, &move);
    vp->update();
}

QString SlideGallery::displayName(const QString& path) const {
    const QStandardItem* item = m_items.value(normPath(path).toLower());
    return item ? item->text() : QFileInfo(path).fileName();
}

void SlideGallery::clear() {
    *m_cancel = true;  // results still on their way are dropped
    m_pool->clear();
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    m_model->clear();
    m_items.clear();
    updateTitle();
}

void SlideGallery::setColorManagement(bool on) {
    if (on == m_colorManaged) return;
    m_colorManaged = on;
    m_list->setProperty("colorManaged", on);  // the cards' ICC badges
    for (int r = 0; r < m_model->rowCount(); ++r) updateToolTip(m_model->item(r));
    m_list->viewport()->update();
    *m_cancel = true;  // loads under the old setting are dropped
    m_pool->clear();
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    for (int r = 0; r < m_model->rowCount(); ++r) load(m_model->item(r)->data(PathRole).toString());
}

void SlideGallery::reloadAll() {
    for (int r = 0; r < m_model->rowCount(); ++r) load(m_model->item(r)->data(PathRole).toString());
}

void SlideGallery::reload(const QString& slidePath) {
    if (m_items.contains(normPath(slidePath).toLower())) load(normPath(slidePath));
}

void SlideGallery::load(const QString& path, std::shared_ptr<const Slide> open) {
    auto cancel = m_cancel;
    QPointer<SlideGallery> self(this);
    const bool colorManaged = m_colorManaged;
    m_pool->start([self, cancel, path, colorManaged, open] {
        if (*cancel) return;
        QString err;
        QImage label, thumb;
        bool ok = false;
        bool icc = false;
        bool needsIndex = false;
        bool picture = false;
        const QString key = autosave::slideKey(path);
        // The slide on screen is read as it is: its color management and
        // channels are already the view's. Any other is opened here.
        std::shared_ptr<const Slide> s = open;
        if (!s) {
            if (std::unique_ptr<Slide> mine = Slide::open(path, &err)) {
                mine->setColorManagement(colorManaged);
                // A fluorescence slide: its channels as last shown (saved
                // per slide), else wsireader's defaults.
                if (mine->isFluorescence()) channelsettings::restore(key, *mine);
                s = std::move(mine);
            }
        }
        if (s) {
            ok = true;
            icc = !s->iccProfile().isEmpty();
            needsIndex = s->needsIndexing();  // reads nothing
            picture = s->isPlainImage();
            if (!*cancel && !picture) label = uprightLabel(*s, kReadLabel);
            if (!*cancel)
                thumb = s->isFluorescence() ? s->compositeImage(kReadThumb)
                                            : s->thumbnailImage(picture ? kReadPicture : kReadThumb, cancel.get());
            // Turned as the slide is shown (View > Rotate).
            const int rot = viewrotation::forSlide(key, s->defaultRotation());
            if (rot && !thumb.isNull()) thumb = thumb.transformed(QTransform().rotate(rot));
        }
        if (*cancel) return;
        const int saved = ok ? autosave::savedCount(key) : -1;
        QString name;  // one series of a folder of DICOM files: its identifier
        if (ok && QFileInfo(path).isFile()) {
            const QList<DicomSeries> series = Slide::dicomSeries(path);
            if (series.size() == 1) {
                const DicomSeries& d = series.first();
                const QString folder = QFileInfo(path).dir().dirName();
                name = !d.containerId.isEmpty() ? d.containerId
                       : !d.description.isEmpty() ? QStringLiteral("%1 / %2").arg(folder, d.description)
                                                  : QString();
            }
        }
        QMetaObject::invokeMethod(self, [self, cancel, path, ok, err, label, thumb, saved, name, icc, needsIndex, picture] {
            if (!self || *cancel) return;
            QStandardItem* item = self->m_items.value(path.toLower());
            if (!item) return;  // closed meanwhile
            item->setData(ok ? Loaded : Failed, StateRole);
            item->setData(label, LabelRole);
            item->setData(picture, PictureRole);
            item->setData(thumb, ThumbRole);
            item->setData(icc, IccRole);
            // A reload doesn't undo what indexing has found since.
            const int was = item->data(IndexRole).toInt();
            if (needsIndex && was != IndexDone && was != IndexFailed) {
                item->setData(IndexNeeded, IndexRole);
                emit self->indexNeeded(path);
            } else if (!needsIndex && was == IndexNeeded) {
                item->setData(IndexDone, IndexRole);
            }
            if (!name.isEmpty()) {
                // Identifiers aren't always unique (converters write
                // placeholders): tell same-named cards apart by file.
                QString text = name;
                for (int r = 0; r < self->m_model->rowCount(); ++r) {
                    QStandardItem* other = self->m_model->item(r);
                    if (other == item || other->data(NameRole).toString() != name) continue;
                    text = QStringLiteral("%1 · %2").arg(name, QFileInfo(path).completeBaseName());
                    if (other->text() == name)
                        other->setText(QStringLiteral("%1 · %2").arg(name, QFileInfo(other->data(PathRole).toString()).completeBaseName()));
                }
                item->setData(name, NameRole);
                item->setText(text);
            }
            if (!ok) item->setToolTip(QStringLiteral("%1\n%2").arg(QDir::toNativeSeparators(path), err));
            else self->setAnnotationCount(path, saved);
        }, Qt::QueuedConnection);
    });
}

void SlideGallery::setCurrent(const QString& slidePath) {
    m_current = normPath(slidePath);
    const QString key = m_current.toLower();
    QModelIndex shown;
    for (int r = 0; r < m_model->rowCount(); ++r) {
        QStandardItem* item = m_model->item(r);
        const bool cur = !key.isEmpty() && item->data(PathRole).toString().toLower() == key;
        if (item->data(CurrentRole).toBool() != cur) item->setData(cur, CurrentRole);
        if (cur) shown = m_proxy->mapFromSource(item->index());
    }
    if (shown.isValid()) {
        m_list->setCurrentIndex(shown);
        m_list->scrollTo(shown);
    } else {
        m_list->clearSelection();
    }
}

QString SlideGallery::neighbor(int step) const {
    const int n = m_proxy->rowCount();
    if (n == 0 || step == 0) return {};
    int at = -1;
    for (int r = 0; r < n; ++r)
        if (m_proxy->index(r, 0).data(CurrentRole).toBool()) {
            at = r;
            break;
        }
    const int to = at < 0 ? (step > 0 ? 0 : n - 1) : at + step;
    if (to < 0 || to >= n) return {};
    return m_proxy->index(to, 0).data(PathRole).toString();
}

void SlideGallery::setThumbnail(const QString& slidePath, const QImage& image) {
    QStandardItem* item = m_items.value(normPath(slidePath).toLower());
    if (!item || item->data(StateRole).toInt() == Failed || image.isNull()) return;
    item->setData(image, ThumbRole);
}

void SlideGallery::setAnnotationCount(const QString& slidePath, int count) {
    QStandardItem* item = m_items.value(normPath(slidePath).toLower());
    if (!item) return;
    item->setData(count, CountRole);
    updateToolTip(item);
}

void SlideGallery::updateToolTip(QStandardItem* item) {
    if (item->data(StateRole).toInt() == Failed) return;  // it says why the slide can't open
    QStringList lines{QDir::toNativeSeparators(item->data(PathRole).toString())};
    const int count = item->data(CountRole).isValid() ? item->data(CountRole).toInt() : -1;
    if (count > 0) lines << tr("%n annotation(s) saved", nullptr, count);
    if (item->data(IccRole).toBool())
        lines << (m_colorManaged ? tr("ICC profile: applied") : tr("ICC profile: not applied (View > Color Management is off)"));
    if (item->data(IndexRole).toInt() == IndexFailed)
        lines << tr("Couldn't find where all its tiles are: the file may be damaged, or couldn't be read then. "
                    "Some tiles may not load; close and reopen it to try again.");
    item->setToolTip(lines.join(QLatin1Char('\n')));
}

bool SlideGallery::isPicture(const QString& path) const {
    const QStandardItem* item = m_items.value(normPath(path).toLower());
    return item && item->data(PictureRole).toBool();
}

QImage SlideGallery::thumbnail(const QString& path) const {
    const QStandardItem* item = m_items.value(normPath(path).toLower());
    return item ? item->data(ThumbRole).value<QImage>() : QImage();
}

SlideGallery::IndexState SlideGallery::indexState(const QString& slidePath) const {
    const QStandardItem* item = m_items.value(normPath(slidePath).toLower());
    return item ? IndexState(item->data(IndexRole).toInt()) : IndexNotNeeded;
}

void SlideGallery::setIndexState(const QString& slidePath, IndexState state) {
    QStandardItem* item = m_items.value(normPath(slidePath).toLower());
    if (!item || item->data(IndexRole).toInt() == state) return;
    item->setData(state, IndexRole);
    updateToolTip(item);
}

QStringList SlideGallery::slidesToIndex() const {
    // Outward from the shown card in the listed order: the next, the one
    // before, the one after that, ...
    QStringList listed;
    int at = -1;
    for (int r = 0; r < m_proxy->rowCount(); ++r) {
        const QModelIndex i = m_proxy->index(r, 0);
        if (i.data(CurrentRole).toBool()) at = int(listed.size());
        listed << i.data(PathRole).toString();
    }
    // Cards the filter hides come last.
    for (int r = 0; r < m_model->rowCount(); ++r) {
        const QString p = m_model->item(r)->data(PathRole).toString();
        if (!listed.contains(p)) listed << p;
    }
    QStringList order;
    if (at < 0) {
        order = listed;
    } else {
        order << listed[at];
        for (int d = 1; d < listed.size(); ++d) {
            if (at + d < listed.size()) order << listed[at + d];
            if (at - d >= 0) order << listed[at - d];
        }
    }
    QStringList out;
    for (const QString& p : order)
        if (indexState(p) == IndexNeeded) out << p;
    return out;
}

// ---- GalleryDock -----------------------------------------------------------

namespace {
constexpr int kStripW = 28;

// The collapsed panel: a strip with the panel's name running down it.
// Clicking anywhere on it slides the panel back out.
class GalleryStrip : public QWidget {
public:
    std::function<void()> expand;
    explicit GalleryStrip(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedWidth(kStripW);
        setCursor(Qt::PointingHandCursor);
        setToolTip(tr("Show the Gallery"));
        setAttribute(Qt::WA_Hover);
    }
    static QString tr(const char* s) { return QCoreApplication::translate("GalleryDock", s); }

protected:
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && expand) expand();
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), palette().color(underMouse() ? QPalette::AlternateBase : QPalette::Base));
        p.setPen(palette().color(QPalette::Mid));
        p.drawLine(width() - 1, 0, width() - 1, height());
        p.setPen(palette().color(QPalette::Text));
        // » at the top, then "Gallery" reading downward.
        p.drawText(QRect(0, 6, width(), 18), Qt::AlignCenter, QStringLiteral("»"));
        p.translate(width() / 2.0 + p.fontMetrics().ascent() / 2.0 - 2, 30);
        p.rotate(90);
        p.drawText(0, 0, tr("Gallery"));
    }
    bool event(QEvent* e) override {
        if (e->type() == QEvent::HoverEnter || e->type() == QEvent::HoverLeave) update();
        return QWidget::event(e);
    }
};
}  // namespace

GalleryDock::GalleryDock(QMainWindow* window) : QDockWidget(tr("Gallery"), window), m_window(window) {
    setObjectName("gallery");
    m_gallery = new SlideGallery;
    auto* strip = new GalleryStrip;
    strip->expand = [this] { setCollapsed(false); };
    m_strip = strip;
    m_stack = new QStackedWidget;
    m_stack->addWidget(m_gallery);
    m_stack->addWidget(m_strip);
    setWidget(m_stack);

    m_collapseAct = new QAction(tr("Collapse &Gallery"), this);
    m_collapseAct->setCheckable(true);
    m_collapseAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_B));
    connect(m_collapseAct, &QAction::triggered, this, [this](bool on) { setCollapsed(on); });

    // Title bar: the name, then collapse («) and close (×).
    m_titleBar = new QWidget;
    auto* tl = new QHBoxLayout(m_titleBar);
    tl->setContentsMargins(6, 2, 2, 2);
    tl->setSpacing(0);
    tl->addWidget(new QLabel(tr("Gallery")));
    tl->addStretch();
    auto* collapse = new QToolButton;
    collapse->setText(QStringLiteral("«"));
    collapse->setAutoRaise(true);
    collapse->setToolTip(tr("Collapse to the edge (Ctrl+B)"));
    connect(collapse, &QToolButton::clicked, this, [this] { setCollapsed(true); });
    tl->addWidget(collapse);
    auto* close = new QToolButton;
    close->setText(QStringLiteral("×"));
    close->setAutoRaise(true);
    close->setToolTip(tr("Hide the Gallery (View > Gallery)"));
    connect(close, &QToolButton::clicked, this, &QWidget::hide);
    tl->addWidget(close);
    m_noTitleBar = new QWidget;
    setTitleBarWidget(m_titleBar);

    m_stack->setFixedWidth(m_gallery->panelWidth());
    if (QSettings().value("gallery/collapsed", false).toBool()) setCollapsed(true, false);
}

void GalleryDock::animateWidth(int from, int to, std::function<void()> done) {
    if (m_anim) m_anim->stop();
    m_anim = new QVariantAnimation(this);
    m_anim->setDuration(160);
    m_anim->setEasingCurve(QEasingCurve::OutCubic);
    m_anim->setStartValue(from);
    m_anim->setEndValue(to);
    connect(m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        m_window->resizeDocks({this}, {v.toInt()}, Qt::Horizontal);
    });
    connect(m_anim, &QVariantAnimation::finished, this, [this, done] {
        m_anim->deleteLater();
        m_anim = nullptr;
        done();
    });
    m_anim->start();
}

void GalleryDock::setCollapsed(bool c, bool animate) {
    m_collapseAct->setChecked(c);
    if (c == m_collapsed) return;
    m_collapsed = c;
    QSettings st;
    st.setValue("gallery/collapsed", c);
    if (c) {
        if (isFloating()) setFloating(false);  // collapses against the window's edge
        m_gallery->setMinimumWidth(1);  // so the dock can shrink past the panel's own minimum
        m_stack->setMinimumWidth(0);    // and past its fixed width, while it slides
        m_stack->setMaximumWidth(QWIDGETSIZE_MAX);
        auto finish = [this] {
            m_stack->setCurrentWidget(m_strip);
            m_stack->setFixedWidth(kStripW);
            setTitleBarWidget(m_noTitleBar);
            if (m_window->dockWidgetArea(this) != Qt::NoDockWidgetArea)  // not yet added at startup
                m_window->resizeDocks({this}, {kStripW}, Qt::Horizontal);
        };
        if (animate && isVisible()) animateWidth(width(), kStripW, finish);
        else finish();
    } else {
        const int to = m_gallery->panelWidth();
        m_stack->setMinimumWidth(0);
        m_stack->setMaximumWidth(QWIDGETSIZE_MAX);
        m_stack->setCurrentWidget(m_gallery);
        setTitleBarWidget(m_titleBar);
        auto finish = [this, to] {
            m_gallery->setMinimumWidth(0);
            m_stack->setFixedWidth(to);
            if (m_window->dockWidgetArea(this) != Qt::NoDockWidgetArea)
                m_window->resizeDocks({this}, {to}, Qt::Horizontal);
        };
        if (animate && isVisible()) animateWidth(kStripW, to, finish);
        else finish();
    }
}
