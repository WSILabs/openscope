#include "SlideGallery.h"

#include <QCollator>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMainWindow>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QVariantAnimation>
#include <QHoverEvent>
#include <QFile>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QProcess>
#include <QSettings>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QThreadPool>
#include <QVBoxLayout>

#include <algorithm>

#include "Autosave.h"
#include "Icons.h"
#include "Slide.h"

namespace slidefolder {

namespace {
// What File > Open offers, less .dcm (DICOM slides are found per series).
const QStringList kSlideSuffixes = {"svs", "ndpi", "tif", "tiff", "bif", "scn", "dzi", "szi", "iris"};

QFileInfoList dicomFiles(const QString& dir) {
    QFileInfoList files = QDir(dir).entryInfoList({QStringLiteral("*.dcm")}, QDir::Files, QDir::Name | QDir::IgnoreCase);
    return files;
}

// Folders that belong to a slide file beside them: a DZI's tiles
// (name_files) and exported associated images (name_associated).
bool isSlidePart(const QFileInfo& fi) {
    const QString n = fi.fileName();
    return n.endsWith(QLatin1String("_files")) || n.endsWith(QLatin1String("_associated"));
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

// A little-endian DICOM element reader over the start of a file.
struct DicomReader {
    const uchar* d;
    qsizetype n;
    qsizetype pos = 0;
    bool implicitVr = false;

    bool has(qsizetype k) const { return pos + k <= n; }
    quint16 u16() {
        const quint16 v = quint16(d[pos] | d[pos + 1] << 8);
        pos += 2;
        return v;
    }
    quint32 u32() {
        const quint32 v = quint32(d[pos]) | quint32(d[pos + 1]) << 8 | quint32(d[pos + 2]) << 16 | quint32(d[pos + 3]) << 24;
        pos += 4;
        return v;
    }
    // An element's tag and value length (0xFFFFFFFF: undefined).
    bool header(quint16* g, quint16* e, quint32* len, bool explicitVr) {
        if (!has(8)) return false;
        *g = u16();
        *e = u16();
        if (*g == 0xFFFE || !explicitVr) {  // items and delimiters have no VR
            *len = u32();
            return true;
        }
        const char vr[2] = {char(d[pos]), char(d[pos + 1])};
        pos += 2;
        static const char* kLong[] = {"OB", "OD", "OF", "OL", "OV", "OW", "SQ", "SV", "UC", "UN", "UR", "UT", "UV"};
        bool isLong = false;
        for (const char* l : kLong) isLong |= vr[0] == l[0] && vr[1] == l[1];
        if (isLong) {
            if (!has(6)) return false;
            pos += 2;
            *len = u32();
        } else {
            if (!has(2)) return false;
            *len = u16();
        }
        return true;
    }
    bool skip(quint32 len) {
        if (!has(qsizetype(len))) return false;
        pos += qsizetype(len);
        return true;
    }
    // After an undefined-length sequence's header: skip to its end.
    bool skipSequence() {
        for (;;) {
            quint16 g, e;
            quint32 len;
            if (!header(&g, &e, &len, false)) return false;
            if (g == 0xFFFE && e == 0xE0DD) return true;      // sequence delimiter
            if (g != 0xFFFE || e != 0xE000) return false;     // not an item
            if (len == 0xFFFFFFFF ? !skipItem() : !skip(len)) return false;
        }
    }
    bool skipItem() {
        for (;;) {
            quint16 g, e;
            quint32 len;
            if (!header(&g, &e, &len, !implicitVr)) return false;
            if (g == 0xFFFE && e == 0xE00D) return true;  // item delimiter
            if (len == 0xFFFFFFFF ? !skipSequence() : !skip(len)) return false;
        }
    }
};

QString dicomString(const uchar* p, quint32 len) {
    QString s = QString::fromUtf8(reinterpret_cast<const char*>(p), qsizetype(len));
    while (!s.isEmpty() && (s.back() == QChar(0) || s.back().isSpace())) s.chop(1);
    return s.trimmed();
}
}  // namespace

bool readDicomInfo(const QString& path, DicomInfo* out) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QByteArray buf = f.read(512 * 1024);
    if (buf.size() < 132 || buf.mid(128, 4) != "DICM") return false;
    DicomReader r{reinterpret_cast<const uchar*>(buf.constData()), buf.size(), 132};
    // File meta information: always explicit VR little endian.
    QString transferSyntax;
    for (;;) {
        if (!r.has(4) || (r.d[r.pos] | r.d[r.pos + 1] << 8) != 0x0002) break;
        quint16 g, e;
        quint32 len;
        if (!r.header(&g, &e, &len, true) || len == 0xFFFFFFFF || !r.has(len)) return false;
        if (e == 0x0010) transferSyntax = dicomString(r.d + r.pos, len);
        r.pos += len;
    }
    if (transferSyntax == QLatin1String("1.2.840.10008.1.2")) r.implicitVr = true;
    else if (transferSyntax == QLatin1String("1.2.840.10008.1.2.2") || transferSyntax.startsWith(QLatin1String("1.2.840.10008.1.2.1.99")))
        return false;  // big endian, deflated
    DicomInfo info;
    for (;;) {
        quint16 g, e;
        quint32 len;
        if (!r.header(&g, &e, &len, !r.implicitVr) || g > 0x0040) break;
        if (len == 0xFFFFFFFF) {
            if (!r.skipSequence()) break;
            continue;
        }
        if (!r.has(len)) break;
        const uchar* v = r.d + r.pos;
        if (g == 0x0008 && e == 0x0016) info.sopClassUid = dicomString(v, len);
        else if (g == 0x0008 && e == 0x103E) info.seriesDescription = dicomString(v, len);
        else if (g == 0x0020 && e == 0x000E) info.seriesUid = dicomString(v, len);
        else if (g == 0x0040 && e == 0x0512) info.containerId = dicomString(v, len);
        r.pos += len;
    }
    if (info.seriesUid.isEmpty()) return false;
    *out = info;
    return true;
}

bool isWsmInstance(const DicomInfo& info) {
    return info.sopClassUid == QLatin1String("1.2.840.10008.5.1.4.1.1.77.1.6");
}

QStringList dicomSlides(const QString& dir) {
    const QFileInfoList files = dicomFiles(dir);
    if (files.isEmpty()) return {};
    QStringList order;            // series, first seen
    QHash<QString, QString> first;  // series -> its first file
    for (const QFileInfo& fi : files) {
        DicomInfo info;
        if (!readDicomInfo(fi.absoluteFilePath(), &info) || !isWsmInstance(info)) continue;
        if (!first.contains(info.seriesUid)) {
            first.insert(info.seriesUid, fi.absoluteFilePath());
            order << info.seriesUid;
        }
    }
    if (order.size() == 1) return {QDir(dir).absolutePath()};
    QStringList out;
    for (const QString& uid : order) out << first.value(uid);
    return out;
}

bool isSlideFolder(const QString& dir) {
    const QStringList d = dicomSlides(dir);
    return d.size() == 1 && d.first() == QDir(dir).absolutePath();
}

QStringList slidesIn(const QString& dir, bool recursive) {
    QStringList out;
    collect(QDir(dir).absolutePath(), recursive, true, &out);
    QCollator c;
    c.setNumericMode(true);
    c.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(out.begin(), out.end(), [&c](const QString& a, const QString& b) { return c.compare(a, b) < 0; });
    out.removeDuplicates();
    return out;
}

}  // namespace slidefolder

namespace {

enum Role {
    PathRole = Qt::UserRole + 1,
    ThumbRole,   // QImage
    LabelRole,   // QImage
    StateRole,   // State
    CountRole,   // int: saved annotations (-1: none saved)
    CurrentRole, // bool: the slide shown
    NameRole     // QString: a DICOM series' own name, before telling duplicates apart
};
enum State { Pending, Loaded, Failed };

// The card's parts, in device-independent pixels.
constexpr int kPad = 6, kGap = 6, kBox = 96, kThumbW = 160, kNameH = 18;
constexpr int kCardW = kPad + kBox + kGap + kThumbW + kPad;
constexpr int kCardH = kPad + kBox + 4 + kNameH + kPad;
// Pictures are read at twice the box size, for high-DPI screens.
constexpr int kReadLabel = 2 * kBox, kReadThumb = 2 * kThumbW;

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
        const QRectF thumbBox(labelBox.right() + kGap, labelBox.top(), kThumbW, kBox);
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
        drawFit(labelBox, idx.data(LabelRole).value<QImage>(), state == Loaded ? QObject::tr("no label") : none);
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
            menu.addAction(tr("&Close"), this, [this, path] { emit closeRequested(path); });
            menu.addAction(tr("Show in &Folder"), this, [path] {
                QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), QDir::toNativeSeparators(path)});
            });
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

int SlideGallery::addSlides(const QStringList& paths) {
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
        load(path);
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
    *m_cancel = true;  // loads under the old setting are dropped
    m_pool->clear();
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    for (int r = 0; r < m_model->rowCount(); ++r) load(m_model->item(r)->data(PathRole).toString());
}

void SlideGallery::load(const QString& path) {
    auto cancel = m_cancel;
    QPointer<SlideGallery> self(this);
    const bool colorManaged = m_colorManaged;
    m_pool->start([self, cancel, path, colorManaged] {
        if (*cancel) return;
        QString err;
        QImage label, thumb;
        bool ok = false;
        if (std::unique_ptr<Slide> s = Slide::open(path, &err)) {
            ok = true;
            s->setColorManagement(colorManaged);
            if (!*cancel) label = s->associatedImage("label", kReadLabel);
            if (!*cancel) thumb = s->thumbnailImage(kReadThumb, cancel.get());
        }
        if (*cancel) return;
        const int saved = ok ? autosave::savedCount(autosave::slideKey(path)) : -1;
        QString name;  // one series of a folder of DICOM files: its identifier
        slidefolder::DicomInfo info;
        if (path.endsWith(QLatin1String(".dcm"), Qt::CaseInsensitive) && slidefolder::readDicomInfo(path, &info)) {
            const QString folder = QFileInfo(path).dir().dirName();
            name = !info.containerId.isEmpty()        ? info.containerId
                   : !info.seriesDescription.isEmpty() ? QStringLiteral("%1 / %2").arg(folder, info.seriesDescription)
                                                       : QString();
        }
        QMetaObject::invokeMethod(self, [self, cancel, path, ok, err, label, thumb, saved, name] {
            if (!self || *cancel) return;
            QStandardItem* item = self->m_items.value(path.toLower());
            if (!item) return;  // closed meanwhile
            item->setData(ok ? Loaded : Failed, StateRole);
            item->setData(label, LabelRole);
            item->setData(thumb, ThumbRole);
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

void SlideGallery::setAnnotationCount(const QString& slidePath, int count) {
    QStandardItem* item = m_items.value(normPath(slidePath).toLower());
    if (!item) return;
    item->setData(count, CountRole);
    const QString path = QDir::toNativeSeparators(item->data(PathRole).toString());
    item->setToolTip(count > 0 ? tr("%1\n%n annotation(s) saved", nullptr, count).arg(path) : path);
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
        setToolTip(tr("Show the Slides panel"));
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
        // » at the top, then "Slides" reading downward.
        p.drawText(QRect(0, 6, width(), 18), Qt::AlignCenter, QStringLiteral("»"));
        p.translate(width() / 2.0 + p.fontMetrics().ascent() / 2.0 - 2, 30);
        p.rotate(90);
        p.drawText(0, 0, tr("Slides"));
    }
    bool event(QEvent* e) override {
        if (e->type() == QEvent::HoverEnter || e->type() == QEvent::HoverLeave) update();
        return QWidget::event(e);
    }
};
}  // namespace

GalleryDock::GalleryDock(QMainWindow* window) : QDockWidget(tr("Slides"), window), m_window(window) {
    setObjectName("gallery");
    m_gallery = new SlideGallery;
    auto* strip = new GalleryStrip;
    strip->expand = [this] { setCollapsed(false); };
    m_strip = strip;
    m_stack = new QStackedWidget;
    m_stack->addWidget(m_gallery);
    m_stack->addWidget(m_strip);
    setWidget(m_stack);

    m_collapseAct = new QAction(tr("Collapse &Slides Panel"), this);
    m_collapseAct->setCheckable(true);
    m_collapseAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_B));
    connect(m_collapseAct, &QAction::triggered, this, [this](bool on) { setCollapsed(on); });

    // Title bar: the name, then collapse («) and close (×).
    m_titleBar = new QWidget;
    auto* tl = new QHBoxLayout(m_titleBar);
    tl->setContentsMargins(6, 2, 2, 2);
    tl->setSpacing(0);
    tl->addWidget(new QLabel(tr("Slides")));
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
    close->setToolTip(tr("Hide the Slides panel (View > Slides)"));
    connect(close, &QToolButton::clicked, this, &QWidget::hide);
    tl->addWidget(close);
    m_noTitleBar = new QWidget;
    setTitleBarWidget(m_titleBar);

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
        st.setValue("gallery/width", width());
        m_gallery->setMinimumWidth(1);  // so the dock can shrink past the panel's own minimum
        auto finish = [this] {
            m_stack->setCurrentWidget(m_strip);
            m_stack->setMaximumWidth(kStripW);
            setTitleBarWidget(m_noTitleBar);
            if (m_window->dockWidgetArea(this) != Qt::NoDockWidgetArea)  // not yet added at startup
                m_window->resizeDocks({this}, {kStripW}, Qt::Horizontal);
        };
        if (animate && isVisible()) animateWidth(width(), kStripW, finish);
        else finish();
    } else {
        const int to = std::max(st.value("gallery/width", kDefaultWidth).toInt(), 200);
        m_stack->setMaximumWidth(QWIDGETSIZE_MAX);
        m_stack->setCurrentWidget(m_gallery);
        setTitleBarWidget(m_titleBar);
        auto finish = [this, to] {
            m_gallery->setMinimumWidth(0);
            if (m_window->dockWidgetArea(this) != Qt::NoDockWidgetArea)
                m_window->resizeDocks({this}, {to}, Qt::Horizontal);
        };
        if (animate && isVisible()) animateWidth(kStripW, to, finish);
        else finish();
    }
}
