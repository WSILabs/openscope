#include "Snapshot.h"

#include <QDir>
#include <QFileInfo>
#include <QImageWriter>
#include <QPainter>
#include <QTransform>

#include <algorithm>
#include <cmath>

#include "AnnotationTools.h"
#include "Annotations.h"
#include "Slide.h"

namespace snapshot {

namespace {
bool sideways(int rotation) { return rotation == 90 || rotation == 270; }
}  // namespace

QSize turnedSize(const Request& r) { return sideways(r.rotation) ? r.size.transposed() : r.size; }

Request forView(QPointF center, double scale, QSizeF logical, int rotation, double dpr) {
    Request r;
    r.rotation = rotation;
    r.uiScale = dpr;
    // The window's sides along the slide's axes.
    const QSizeF along = sideways(rotation) ? logical.transposed() : logical;
    const QSizeF slide(along.width() / scale, along.height() / scale);
    r.slideRect = QRectF(center.x() - slide.width() / 2, center.y() - slide.height() / 2, slide.width(), slide.height());
    r.size = QSize(std::max(1, int(std::lround(along.width() * dpr))), std::max(1, int(std::lround(along.height() * dpr))));
    return r;
}

Request forWholeSlide(QSizeF slideSize, double downsample, int rotation, double dpr) {
    Request r;
    r.rotation = rotation;
    r.slideRect = QRectF(QPointF(0, 0), slideSize);
    r.size = QSize(std::max(1, int(slideSize.width() / downsample)), std::max(1, int(slideSize.height() / downsample)));
    // Strokes, labels and the scale bar as on a screen about 2,500 px across
    // showing all of it, so they stay visible when the picture is shown
    // whole (a 2 px line is lost in a 20,000 px picture).
    r.uiScale = std::max(dpr, std::max(r.size.width(), r.size.height()) / 2500.0);
    return r;
}

std::vector<double> wholeSlideDownsamples(QSizeF slideSize) {
    std::vector<double> out;
    for (double d = 1; d <= 4096; d *= 2) {
        const double w = slideSize.width() / d, h = slideSize.height() / d;
        if (std::max(w, h) < 512 && !out.empty()) break;
        if (w * h > double(kMaxPixels) || std::max(w, h) > kMaxSide) continue;
        out.push_back(d);
        if (std::max(w, h) < 512) break;
    }
    return out;
}

QImage render(const Slide& slide, const AnnotationModel* annotations, const Request& r, QString* error,
              const std::atomic<bool>* cancel, const std::function<void(int, int)>& progress) {
    if (r.size.isEmpty() || r.slideRect.isEmpty()) return {};
    const double scale = r.size.width() / r.slideRect.width();  // output px per level-0 px
    const bool fluorescence = slide.isFluorescence();
    const bool alpha = r.background == Background::Transparent;
    QImage img(r.size, alpha ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGB32);
    if (img.isNull()) {
        if (error) *error = QObject::tr("Not enough memory for a %1 × %2 px picture").arg(r.size.width()).arg(r.size.height());
        return {};
    }
    img.fill(backgroundColor(r.background));
    // The slide's own area in the picture: whatever the reader gives past
    // its edges, the background shows there.
    const QSizeF full = slide.size();
    const QRectF slideOut(-r.slideRect.x() * scale, -r.slideRect.y() * scale, full.width() * scale, full.height() * scale);

    // The coarsest level with at least the output's detail.
    const auto& levels = slide.levels();
    int level = 0;
    for (int i = 0; i < int(levels.size()); ++i)
        if (levels[i].downsample <= 1.0001 / scale) level = i;
    const double ds = levels[level].downsample;

    // In blocks, so a big picture never needs its whole level region at once.
    constexpr int kBlock = 1024;
    const int bx = (r.size.width() + kBlock - 1) / kBlock, by = (r.size.height() + kBlock - 1) / kBlock;
    const int total = bx * by + (annotations && r.annotations ? 1 : 0);
    int done = 0;
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.setClipRect(slideOut);
        for (int j = 0; j < by; ++j) {
            for (int i = 0; i < bx; ++i) {
                if (cancel && *cancel) return {};
                const QRect out = QRect(i * kBlock, j * kBlock, kBlock, kBlock) & QRect(QPoint(0, 0), r.size);
                if (!slideOut.intersects(QRectF(out))) {  // all background
                    if (progress) progress(++done, total);
                    continue;
                }
                const QRectF src(r.slideRect.x() + out.x() / scale, r.slideRect.y() + out.y() / scale, out.width() / scale,
                                 out.height() / scale);
                QString err;
                if (fluorescence) {
                    const QImage part = slide.compositeRegion(src, out.size(), &err);
                    if (part.isNull()) {
                        if (error) *error = err;
                        return {};
                    }
                    p.drawImage(out.topLeft(), part);
                } else {
                    // A couple of level px around it, so smoothing at the
                    // block's edges has its neighbors to blend with.
                    const QRectF lv(src.x() / ds, src.y() / ds, src.width() / ds, src.height() / ds);
                    const QRect read = lv.adjusted(-2, -2, 2, 2).toAlignedRect();
                    const QImage part = slide.readRegion(level, read, &err);
                    if (part.isNull()) {
                        if (error) *error = err;
                        return {};
                    }
                    p.drawImage(QRectF(out), part, lv.translated(-read.topLeft()));
                }
                if (progress) progress(++done, total);
            }
        }
        if (annotations && r.annotations) {
            if (cancel && *cancel) return {};
            p.setClipping(false);
            p.scale(r.uiScale, r.uiScale);
            paintAnnotations(p, *annotations, r.slideRect, scale / r.uiScale, r.rotation, false);
            if (progress) progress(++done, total);
        }
    }
    if (r.rotation) img = img.transformed(QTransform().rotate(r.rotation));
    if (r.scaleBar && slide.mppX() > 0) {
        QPainter p(&img);
        p.scale(r.uiScale, r.uiScale);
        paintScaleBar(p, slide.mppX() / scale * r.uiScale, QSizeF(img.size()) / r.uiScale, r.bar);
    }
    return img;
}

QColor backgroundColor(Background b) {
    switch (b) {
    case Background::Dark: return QColor(28, 28, 28);  // SlideView's canvas
    case Background::Black: return Qt::black;
    case Background::Transparent: return Qt::transparent;
    case Background::White: break;
    }
    return Qt::white;
}

bool keepsAlpha(const QString& suffix) { return suffix.compare(QLatin1String("png"), Qt::CaseInsensitive) == 0; }

double autoLength(double umPerPx) {
    if (umPerPx <= 0) return 0;
    const double maxUm = 160 * umPerPx;
    const double p = std::pow(10.0, std::floor(std::log10(maxUm)));
    for (double m : {5.0, 2.0, 1.0})
        if (m * p <= maxUm) return m * p;
    return p;
}

QString lengthText(double um) {
    return um >= 1000 ? QStringLiteral("%1 mm").arg(um / 1000) : QStringLiteral("%1 µm").arg(um);
}

double umPerPx(const Slide& slide, const Request& r) {
    if (slide.mppX() <= 0 || r.size.isEmpty()) return 0;
    return slide.mppX() * r.slideRect.width() / r.size.width();
}

bool barFits(double lengthUm, double umPerPx, double widthPx) {
    return umPerPx > 0 && lengthUm > 0 && lengthUm / umPerPx + 2 * 20 <= widthPx;
}

bool paintScaleBar(QPainter& g, double umPerPx, QSizeF area, const ScaleBar& bar) {
    if (umPerPx <= 0) return false;
    const double len = bar.lengthUm > 0 ? bar.lengthUm : autoLength(umPerPx);
    if (!barFits(len, umPerPx, area.width())) return false;
    const double px = len / umPerPx;
    const BarStyle st = bar.style;
    const bool asShown = st == BarStyle::AsShown;
    const bool hasBox = asShown || st == BarStyle::WhiteBox || st == BarStyle::BlackBox;
    const bool hasText = st != BarStyle::BlackLine && st != BarStyle::WhiteLine;
    QColor fore(Qt::white), back(0, 0, 0, 140);
    if (st == BarStyle::BlackText || st == BarStyle::BlackLine || st == BarStyle::WhiteBox) fore = Qt::black;
    if (st == BarStyle::WhiteBox) back = Qt::white;
    else if (st == BarStyle::BlackBox) back = Qt::black;

    // Text above the bar; a box (if any) around both.
    const QString label = hasText ? lengthText(len) : QString();
    const double lineW = asShown ? 3 : 4;
    const double textW = hasText ? g.fontMetrics().horizontalAdvance(label) : 0;
    const double textH = hasText ? 18 : 0, gap = hasText ? 6 : 0;
    const double pad = hasBox ? 8 : 0, margin = hasBox ? 12 : 20;
    const QSizeF content(std::max(px, textW), textH + gap + lineW);
    const QSizeF outer(content.width() + 2 * pad, content.height() + 2 * pad);
    const bool right = bar.corner == Corner::BottomRight || bar.corner == Corner::TopRight;
    const bool top = bar.corner == Corner::TopLeft || bar.corner == Corner::TopRight;
    const QPointF at(right ? area.width() - margin - outer.width() : margin, top ? margin : area.height() - margin - outer.height());
    const QRectF in(at + QPointF(pad, pad), content);

    g.save();
    g.setRenderHint(QPainter::Antialiasing);
    if (hasBox) {
        g.setBrush(back);
        g.setPen(Qt::NoPen);
        g.drawRoundedRect(QRectF(at, outer), 4, 4);
    }
    // The app's keeps bar and length at the left; the others center them,
    // as figures do (a bar that's the wider one fills the width anyway).
    const double barX = asShown ? in.left() : in.left() + (in.width() - px) / 2;
    QPen pen(fore, lineW);
    pen.setCapStyle(Qt::FlatCap);  // exactly the length
    g.setPen(pen);
    const double y = in.bottom() - lineW / 2;
    g.drawLine(QPointF(barX, y), QPointF(barX + px, y));
    if (hasText) {
        g.setPen(fore);
        g.drawText(QRectF(in.left(), in.top(), in.width(), textH), (asShown ? Qt::AlignLeft : Qt::AlignHCenter) | Qt::AlignVCenter, label);
    }
    g.restore();
    return true;
}

bool save(const QImage& image, const QString& path, int jpegQuality, QString* error) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    const bool jpeg = suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg");
    QImageWriter w(path, jpeg ? QByteArray("jpeg") : suffix.toLatin1());
    if (jpeg) w.setQuality(jpegQuality);
    if (suffix == QLatin1String("png")) w.setCompression(6);
    if (w.write(jpeg ? image.convertToFormat(QImage::Format_RGB888) : image)) return true;
    if (error) *error = w.errorString();
    return false;
}

QString defaultPath(const QString& folder, const QString& slidePath, const QString& suffix) {
    const QFileInfo fi(slidePath);
    // A slide stored as a folder (DICOM, ...) is named by the folder.
    const QString stem = fi.isDir() ? fi.fileName() : fi.completeBaseName();
    const QDir dir(folder);
    for (int n = 1;; ++n) {
        const QString p = dir.filePath(QStringLiteral("%1_snapshot_%2.%3").arg(stem).arg(n, 3, 10, QLatin1Char('0')).arg(suffix));
        if (!QFileInfo::exists(p)) return p;
    }
}

}  // namespace snapshot
