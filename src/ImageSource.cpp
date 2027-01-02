#include "ImageSource.h"

#include <QFileInfo>
#include <QImageReader>
#include <QObject>

#include <algorithm>
#include <cmath>

namespace {

// Dots per meter -> µm per pixel, when the file's resolution is a real one.
// Most pictures carry a made-up one: 72 or 96 dpi by default, 150-600 from
// cameras and document scanners. Below 1,000 dpi (25.4 µm a pixel) it isn't
// taken as a scale: a microscope export is far finer, and a wrong scale bar
// is worse than none.
double micronsPerPixel(int dotsPerMeter) {
    if (dotsPerMeter <= 0) return 0;
    const double mpp = 1e6 / dotsPerMeter;
    return mpp <= 25.4 ? mpp : 0;
}

QString compressionOf(const QByteArray& format) {
    if (format == "png") return QStringLiteral("PNG");
    if (format == "jpeg" || format == "jpg") return QStringLiteral("JPEG");
    if (format == "tiff" || format == "tif") return QStringLiteral("TIFF");
    if (format == "bmp") return QStringLiteral("uncompressed");
    if (format == "gif") return QStringLiteral("GIF");
    if (format == "webp") return QStringLiteral("WebP");
    return QString::fromLatin1(format).toUpper();
}

}  // namespace

QStringList ImageSource::plainSuffixes() {
    QStringList out;
    const QList<QByteArray> have = QImageReader::supportedImageFormats();
    for (const char* s : {"png", "jpg", "jpeg", "tif", "tiff", "bmp", "gif", "webp"})
        if (have.contains(QByteArray(s)) || (qstrcmp(s, "jpg") == 0 && have.contains("jpeg")) ||
            (qstrcmp(s, "tif") == 0 && have.contains("tiff")))
            out << QLatin1String(s);
    return out;
}

std::unique_ptr<ImageSource> ImageSource::openPlain(const QString& path, QString* error) {
    if (error) error->clear();
    if (!QFileInfo(path).isFile()) return nullptr;
    QImageReader reader(path);
    reader.setDecideFormatFromContent(true);
    const QByteArray format = reader.format();
    if (format.isEmpty() || format == "svg" || format == "svgz" || format == "ico") return nullptr;  // not a picture of this kind
    const QSize size = reader.size();
    if (size.isValid() && qint64(size.width()) * size.height() > kMaxPixels) {
        if (error)
            *error = QObject::tr("%1 × %2 pixels is too big to open as one picture; convert it to a slide format with wsitools")
                         .arg(size.width())
                         .arg(size.height());
        return nullptr;
    }
    // Its text (a PNG's tEXt, a JPEG's comment, ...), before the pixels: after
    // them the reader has gone past it.
    std::vector<std::pair<QString, QString>> text;
    for (const QString& key : reader.textKeys())
        if (!key.isEmpty()) text.push_back({key, reader.text(key)});
    std::sort(text.begin(), text.end());
    reader.setAutoTransform(true);  // a photo's EXIF orientation
    // Qt refuses pictures over 256 MB by default; exports are bigger.
    const int limit = QImageReader::allocationLimit();
    QImageReader::setAllocationLimit(int(kMaxPixels * 8 / (1024 * 1024)) + 1);
    QImage img = reader.read();
    QImageReader::setAllocationLimit(limit);
    if (img.isNull()) {
        if (error) *error = reader.errorString();
        return nullptr;
    }
    std::unique_ptr<ImageSource> s(new ImageSource);
    s->m_colorSpace = img.colorSpace();
    if (s->m_colorSpace.isValid()) s->m_icc = s->m_colorSpace.iccProfile();
    s->m_mppX = micronsPerPixel(img.dotsPerMeterX());
    s->m_mppY = micronsPerPixel(img.dotsPerMeterY());
    if (!s->m_mppX || !s->m_mppY) s->m_mppX = s->m_mppY = 0;
    if (img.dotsPerMeterX() > 0) s->m_dpi = img.dotsPerMeterX() * 0.0254;
    s->m_compression = compressionOf(format);
    s->m_format = QObject::tr("%1 image").arg(format == "jpeg" ? QStringLiteral("JPEG") : QString::fromLatin1(format).toUpper());
    s->m_properties = std::move(text);
    // Kept compactly: gray as gray, no alpha channel unless it has one.
    if (img.hasAlphaChannel()) {
        img.convertTo(QImage::Format_RGBA8888);
        s->m_samples = 4;
    } else if (img.isGrayscale()) {
        img.convertTo(QImage::Format_Grayscale8);
        s->m_samples = 1;
    } else {
        img.convertTo(QImage::Format_RGB888);
    }
    s->buildLevels(std::move(img));
    return s;
}

void ImageSource::buildLevels(QImage level0) {
    m_levels.clear();
    m_levels.push_back(std::move(level0));
    while (std::max(m_levels.back().width(), m_levels.back().height()) > 512) {
        const QImage& prev = m_levels.back();
        m_levels.push_back(prev.scaled((prev.width() + 1) / 2, (prev.height() + 1) / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    }
}

QImage ImageSource::read(int level, const QRect& rect, bool srgb) const {
    if (level < 0 || level >= int(m_levels.size())) return {};
    const QImage& src = m_levels[size_t(level)];
    const QRect r = rect.intersected(src.rect());
    if (r.isEmpty()) return {};
    QImage out = src.copy(r).convertToFormat(QImage::Format_RGBA8888);
    if (srgb && m_colorSpace.isValid() && m_colorSpace != QColorSpace(QColorSpace::SRgb)) {
        out.setColorSpace(m_colorSpace);
        out.convertToColorSpace(QColorSpace(QColorSpace::SRgb));
    }
    out.setColorSpace(QColorSpace());  // as the slide's tiles: plain pixels
    return out;
}
