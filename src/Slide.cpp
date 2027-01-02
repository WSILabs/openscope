#include "Slide.h"

#include "ImageSource.h"

#include <wsireader.h>

#include <QColorSpace>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QPainter>
#include <QTransform>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>

#include <algorithm>
#include <cmath>

// Slides are read from their default plane: pyramid 0, channel 0, the
// nominal focal plane (multi-pyramid formats such as Leica SCN or OME-TIFF
// series, fluorescence channels and Z-stacks aren't offered yet).

QString lastReaderError() {
    size_t n = 0;
    wr_last_error(nullptr, 0, &n);  // size query
    QByteArray buf(qsizetype(n) + 1, '\0');
    if (n == 0 || wr_last_error(buf.data(), size_t(buf.size()), &n) != WR_OK)
        return QStringLiteral("libwsireader error %1").arg(wr_last_error_code());
    return QString::fromUtf8(buf.constData(), qsizetype(n));
}

QList<DicomSeries> Slide::dicomSeries(const QString& path) {
    const QByteArray p = path.toUtf8();
    size_t n = 0;
    if (wr_dicom_list_series(p.constData(), nullptr, 0, &n) != WR_OK || n == 0) return {};  // size query
    QByteArray buf(qsizetype(n) + 1, '\0');  // and the terminating NUL
    if (wr_dicom_list_series(p.constData(), buf.data(), size_t(buf.size()), &n) != WR_OK) return {};
    buf.resize(qsizetype(n));
    QList<DicomSeries> out;
    for (const QJsonValue& v : QJsonDocument::fromJson(buf).object().value(QLatin1String("series")).toArray()) {
        const QJsonObject o = v.toObject();
        DicomSeries s;
        s.uid = o.value(QLatin1String("series_uid")).toString();
        s.containerId = o.value(QLatin1String("container_identifier")).toString().trimmed();
        s.description = o.value(QLatin1String("series_description")).toString().trimmed();
        s.openPath = QDir::fromNativeSeparators(o.value(QLatin1String("open_path")).toString());
        s.dominant = o.value(QLatin1String("dominant")).toBool();
        if (!s.openPath.isEmpty()) out << s;
    }
    return out;
}

// NDPI tags 65422 and 65423 (SLONG, nm), from level 0's IFD. libwsireader
// doesn't report them yet (WSILabs/wsireader#142), and its tag JSON
// decodes only unsigned types, so the value comes from the raw bytes (NDPI
// is always little-endian).
void Slide::readSlideCenterOffset() {
    const wr_level lv = m_levels[0].handle;
    size_t n = 0;
    if (wr_tiff_tags_json(lv, nullptr, 0, &n) != WR_OK || n == 0) return;  // size query
    QByteArray buf(qsizetype(n) + 1, '\0');  // and the terminating NUL
    if (wr_tiff_tags_json(lv, buf.data(), size_t(buf.size()), &n) != WR_OK) return;
    buf.resize(qsizetype(n));
    bool hasX = false, hasY = false;
    for (const QJsonValue& v : QJsonDocument::fromJson(buf).array()) {
        const QJsonObject t = v.toObject();
        const int number = t.value(QLatin1String("number")).toInt();
        if (number != 65422 && number != 65423) continue;
        const QByteArray raw = QByteArray::fromBase64(t.value(QLatin1String("raw_b64")).toString().toLatin1());
        if (t.value(QLatin1String("type")).toInt() != 9 || raw.size() != 4) continue;  // one SLONG
        const auto* b = reinterpret_cast<const uint8_t*>(raw.constData());
        const int32_t value = int32_t(uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24);
        if (number == 65422) {
            m_offsetXnm = value;
            hasX = true;
        } else {
            m_offsetYnm = value;
            hasY = true;
        }
    }
    m_hasOffset = hasX && hasY;
}

namespace {
std::atomic<int> g_openCount{0};
}

int Slide::openCount() { return g_openCount.load(); }

namespace {
// A string from a wsireader (dst, capacity, out_len) call: a size query
// (dst NULL), then the read; out_len leaves out the NUL.
QString readerString(int (*get)(char*, size_t, size_t*)) {
    size_t n = 0;
    if (get(nullptr, 0, &n) != WR_OK || n == 0) return {};
    QByteArray b(qsizetype(n + 1), '\0');
    if (get(b.data(), size_t(b.size()), &n) != WR_OK) return {};
    b.truncate(qsizetype(n));
    return QString::fromUtf8(b);
}
}  // namespace

QString Slide::indexCacheFolder() {
    const QString dir = readerString(wr_dicom_index_cache_default_dir);
    return dir.isEmpty() ? QString() : QDir::cleanPath(dir);
}

bool Slide::setIndexCacheOnDisk(bool on, QString* error) {
    const QByteArray dir = on ? indexCacheFolder().toUtf8() : QByteArray();
    if (on && dir.isEmpty()) {
        if (error) *error = QStringLiteral("no per-user cache folder");
        return false;
    }
    if (wr_dicom_index_cache_dir_set(dir.constData()) != WR_OK) {
        if (error) *error = lastReaderError();
        return false;
    }
    return true;
}

qint64 Slide::indexCacheBytes() {
    const QString dir = indexCacheFolder();
    if (dir.isEmpty()) return 0;
    qint64 bytes = 0;
    for (const QFileInfo& f : QDir(dir).entryInfoList(QDir::Files | QDir::Hidden)) bytes += f.size();
    return bytes;
}

void Slide::clearIndexCache() {
    // wsireader clears the folder in effect: point it at ours for the clear
    // if the disk cache is off.
    const bool off = readerString(wr_dicom_index_cache_dir_get).isEmpty();
    if (off) setIndexCacheOnDisk(true);
    wr_dicom_index_cache_clear();
    if (off) setIndexCacheOnDisk(false);
}

std::unique_ptr<Slide> Slide::open(const QString& path, QString* error) {
    ++g_openCount;
    std::unique_ptr<Slide> s(new Slide);
    QByteArray p = path.toUtf8();
    wr_slide h = 0;
    if (wr_open(p.constData(), nullptr, &h) != WR_OK) {
        const QString readerError = lastReaderError();
        // Not a whole-slide image: a plain picture?
        QString imageError;
        if (std::unique_ptr<ImageSource> image = ImageSource::openPlain(path, &imageError)) {
            s->m_path = path;
            s->openImage(std::move(image));
            return s;
        }
        if (error) *error = imageError.isEmpty() ? readerError : imageError;
        return nullptr;
    }
    s->m_handle = h;
    s->m_path = path;
    wr_slide_info si{};
    si.struct_size = sizeof si;
    wr_plane plane = 0;
    wr_plane_info pi{};
    pi.struct_size = sizeof pi;
    if (wr_slide_info_get(h, &si) != WR_OK || wr_default_plane(h, &plane) != WR_OK || wr_plane_info_get(plane, &pi) != WR_OK) {
        if (error) *error = lastReaderError();
        return nullptr;
    }
    if (pi.level_count < 1) {
        if (error) *error = QStringLiteral("slide has no levels");
        return nullptr;
    }
    s->m_format = si.format;
    s->m_magnification = si.magnification;
    s->m_mppX = si.mpp_x;
    s->m_mppY = si.mpp_y;
    if (si.format == WR_FORMAT_MRXS) {
        s->m_mirax = true;
        s->m_defaultRotation = 90;
        size_t n = 0;
        if (wr_metadata_json(h, nullptr, 0, &n) == WR_OK && n > 0) {  // size query
            QByteArray buf(qsizetype(n) + 1, '\0');
            if (wr_metadata_json(h, buf.data(), size_t(buf.size()), &n) == WR_OK) {
                buf.resize(qsizetype(n));
                const QJsonValue v = QJsonDocument::fromJson(buf).object().value(QLatin1String("properties")).toObject().value(
                    QLatin1String("mrxs.GENERAL.VIMSLIDE_SLIDE_ROTATION"));
                bool ok = false;
                const int deg = v.isDouble() ? v.toInt() : v.toString().trimmed().toInt(&ok);
                if (v.isDouble() || ok) s->m_defaultRotation = ((deg % 360) + 360) % 360 / 90 * 90;
            }
        }
    }
    if (si.icc_size > 0) {
        s->m_icc.resize(qsizetype(si.icc_size));
        size_t n = 0;
        if (wr_icc_profile(h, reinterpret_cast<uint8_t*>(s->m_icc.data()), size_t(s->m_icc.size()), &n) != WR_OK)
            s->m_icc.clear();
        else
            s->m_icc.resize(qsizetype(n));
    }
    int32_t cmAvailable = 0;
    s->m_cmLibrary = wr_color_management_available(&cmAvailable) == WR_OK && cmAvailable;
    s->m_cmAvailable = s->m_cmLibrary && !s->m_icc.isEmpty();  // checked when first turned on
    for (int32_t i = 0; i < pi.level_count; ++i) {
        wr_level lv = 0;
        wr_level_info li{};
        li.struct_size = sizeof li;
        if (wr_level_get(plane, i, &lv) != WR_OK || wr_level_info_get(lv, &li) != WR_OK) {
            if (error) *error = lastReaderError();
            return nullptr;
        }
        LevelInfo l;
        l.width = li.width;
        l.height = li.height;
        l.tileW = li.tile_w;
        l.tileH = li.tile_h;
        // Overlapping tiles (BIF, bordered DZI/SZI) aren't a clean partition of
        // the level; the stitched grid is, with tiles of the stored tile size.
        l.stitched = li.overlap_mode != WR_OVERLAP_NONE;
        l.gridW = l.stitched ? li.stitched_grid_w : li.grid_w;
        l.gridH = l.stitched ? li.stitched_grid_h : li.grid_h;
        l.handle = lv;
        s->m_levels.push_back(l);
    }
    const double w0 = s->m_levels[0].width;
    for (auto& l : s->m_levels) l.downsample = w0 / l.width;
    if (si.format == WR_FORMAT_NDPI) s->readSlideCenterOffset();
    // A gray default plane: a fluorescence slide, one plane per channel.
    if (pi.samples == 1 && !s->openChannels(error)) return nullptr;
    return s;
}

bool Slide::openImage(std::unique_ptr<ImageSource> image) {
    m_image = std::move(image);
    m_mppX = m_image->mppX();
    m_mppY = m_image->mppY();
    m_icc = m_image->iccProfile();
    // Qt converts its colors (QColorSpace), not lcms2.
    m_cmLibrary = true;
    m_cmAvailable = m_image->colorSpace().isValid() && m_image->colorSpace() != QColorSpace(QColorSpace::SRgb);
    m_cmChecked = true;
    constexpr int kTile = 512;
    for (const QImage& img : m_image->levels()) {
        LevelInfo l;
        l.width = img.width();
        l.height = img.height();
        l.tileW = l.tileH = kTile;
        l.gridW = (l.width + kTile - 1) / kTile;
        l.gridH = (l.height + kTile - 1) / kTile;
        l.downsample = double(m_image->levels()[0].width()) / l.width;
        m_levels.push_back(l);
    }
    m_indexed = true;
    return true;
}

namespace {

QString formatName(int format) {
    switch (format) {
    case WR_FORMAT_SVS: return QStringLiteral("Aperio SVS");
    case WR_FORMAT_NDPI: return QStringLiteral("Hamamatsu NDPI");
    case WR_FORMAT_PHILIPS_TIFF: return QStringLiteral("Philips TIFF");
    case WR_FORMAT_OME_TIFF: return QStringLiteral("OME-TIFF");
    case WR_FORMAT_BIF: return QStringLiteral("Ventana BIF");
    case WR_FORMAT_IFE: return QStringLiteral("Iris (IFE)");
    case WR_FORMAT_GENERIC_TIFF: return QStringLiteral("Tiled TIFF");
    case WR_FORMAT_LEICA_SCN: return QStringLiteral("Leica SCN");
    case WR_FORMAT_SZI: return QStringLiteral("SZI");
    case WR_FORMAT_COG_WSI: return QStringLiteral("COG-WSI (GeoTIFF)");
    case WR_FORMAT_DICOM: return QStringLiteral("DICOM WSI");
    case WR_FORMAT_DZI: return QStringLiteral("Deep Zoom (DZI)");
    case WR_FORMAT_MRXS: return QStringLiteral("3DHISTECH MIRAX (MRXS)");
    default: return QStringLiteral("unknown");
    }
}

// The metadata JSON's compression names ("jpeg", "jp2k", ...) as people
// know them.
QString compressionName(const QString& c) {
    static const std::pair<const char*, const char*> names[] = {
        {"none", "uncompressed"}, {"jpeg", "JPEG"}, {"jp2k", "JPEG 2000"}, {"lzw", "LZW"}, {"avif", "AVIF"},
        {"iris", "Iris"}, {"deflate", "Deflate"}, {"webp", "WebP"}, {"jpegxl", "JPEG XL"}, {"htj2k", "HTJ2K"},
        {"png", "PNG"}, {"bmp", "BMP"}};
    for (const auto& [key, name] : names)
        if (c == QLatin1String(key)) return QString::fromLatin1(name);
    return c.isEmpty() ? QStringLiteral("unknown") : c;
}

QString jsonText(const QJsonValue& v) {
    if (v.isString()) return v.toString();
    if (v.isDouble()) return QString::number(v.toDouble(), 'g', 15);
    if (v.isBool()) return v.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    if (v.isArray()) return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
    if (v.isObject()) return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
    return {};
}

}  // namespace

SlideDetails Slide::details() const {
    SlideDetails d;
    if (m_image) {
        d.format = m_image->formatName();
        d.properties = m_image->properties();
        d.levelCompression << m_image->compression();  // one level: the file's
        d.files << QFileInfo(m_path).absoluteFilePath();
        d.samples = m_image->samples();
        d.fileDpi = m_image->fileDpi();
        return d;
    }
    d.format = formatName(m_format);
    QJsonObject meta;
    size_t n = 0;
    if (wr_metadata_json(m_handle, nullptr, 0, &n) == WR_OK && n > 0) {  // size query
        QByteArray buf(qsizetype(n) + 1, '\0');
        if (wr_metadata_json(m_handle, buf.data(), size_t(buf.size()), &n) == WR_OK) {
            buf.resize(qsizetype(n));
            meta = QJsonDocument::fromJson(buf).object();
        }
    }
    const QJsonObject scanner = meta.value(QLatin1String("scanner")).toObject();
    d.manufacturer = scanner.value(QLatin1String("manufacturer")).toString().trimmed();
    d.model = scanner.value(QLatin1String("model")).toString().trimmed();
    d.serial = scanner.value(QLatin1String("serial")).toString().trimmed();
    for (const QJsonValue& v : scanner.value(QLatin1String("software")).toArray())
        if (!v.toString().trimmed().isEmpty()) d.software << v.toString().trimmed();
    if (d.software.isEmpty() && !meta.value(QLatin1String("writer")).toString().trimmed().isEmpty())
        d.software << meta.value(QLatin1String("writer")).toString().trimmed();
    d.acquired = meta.value(QLatin1String("acquisition_datetime")).toString();
    d.description = meta.value(QLatin1String("image_description")).toString();
    const QJsonObject props = meta.value(QLatin1String("properties")).toObject();
    for (auto it = props.begin(); it != props.end(); ++it) d.properties.push_back({it.key(), jsonText(it.value())});
    std::sort(d.properties.begin(), d.properties.end());

    const QJsonArray pyramids = meta.value(QLatin1String("pyramids")).toArray();
    const QJsonObject p0 = pyramids.isEmpty() ? QJsonObject() : pyramids.at(0).toObject();
    const QJsonArray levels = p0.isEmpty() ? meta.value(QLatin1String("levels")).toArray() : p0.value(QLatin1String("levels")).toArray();
    for (const QJsonValue& v : levels) d.levelCompression << compressionName(v.toObject().value(QLatin1String("compression")).toString());
    for (const QJsonValue& v : p0.value(QLatin1String("focal_planes")).toArray())
        d.focalPlanes.push_back(v.toObject().value(QLatin1String("offset_microns")).toDouble());
    d.nominalFocalPlane = p0.value(QLatin1String("nominal_focal_plane")).toInt();

    for (const QJsonValue& v : meta.value(QLatin1String("associated_images")).toArray()) {
        const QJsonObject o = v.toObject();
        const QJsonArray size = o.value(QLatin1String("size")).toArray();
        d.associated.push_back({o.value(QLatin1String("type")).toString(), QSize(size.at(0).toInt(), size.at(1).toInt()),
                                compressionName(o.value(QLatin1String("compression")).toString())});
    }

    // Source paths are relative to the path opened (its folder, for a file).
    const QFileInfo opened(m_path);
    const QDir base(opened.isDir() ? opened.absoluteFilePath() : opened.absolutePath());
    int32_t count = 0;
    if (wr_source_count(m_handle, &count) == WR_OK)
        for (int32_t i = 0; i < count; ++i) {
            size_t len = 0;
            if (wr_source_path(m_handle, i, nullptr, 0, &len) != WR_OK) continue;
            QByteArray buf(qsizetype(len) + 1, '\0');
            if (wr_source_path(m_handle, i, buf.data(), size_t(buf.size()), &len) != WR_OK) continue;
            buf.resize(qsizetype(len));
            d.files << QDir::cleanPath(base.absoluteFilePath(QString::fromUtf8(buf)));
        }
    if (d.files.isEmpty() && opened.isFile()) d.files << opened.absoluteFilePath();

    if (isFluorescence()) {
        d.samples = 1;
        d.bits = m_channels[0].bits;
    }
    return d;
}

bool Slide::openChannels(QString* error) {
    auto fail = [&] {
        if (error) *error = lastReaderError();
        m_channels.clear();
        return false;
    };
    wr_pyramid_info yi{};
    yi.struct_size = sizeof yi;
    if (wr_pyramid_info_get(m_handle, 0, &yi) != WR_OK) return fail();
    m_z = yi.nominal_focal_plane;
    for (int32_t c = 0; c < yi.channel_count; ++c) {
        wr_channel_info ci{};
        ci.struct_size = sizeof ci;
        wr_plane plane = 0;
        wr_plane_info pi{};
        pi.struct_size = sizeof pi;
        if (wr_channel_info_get(m_handle, 0, c, &ci) != WR_OK || wr_plane_get(m_handle, 0, c, m_z, &plane) != WR_OK ||
            wr_plane_info_get(plane, &pi) != WR_OK)
            return fail();
        if (pi.samples != 1 || (pi.bits != 8 && pi.bits != 16) || pi.level_count != int32_t(m_levels.size())) {
            if (error) *error = QStringLiteral("channel %1 isn't an 8- or 16-bit gray plane like the others").arg(c);
            m_channels.clear();
            return false;
        }
        ChannelInfo info;
        info.name = QString::fromUtf8(ci.name, qsizetype(qstrnlen(ci.name, sizeof ci.name)));
        if (ci.has_color) info.fileColor = QColor(ci.color_rgb[0], ci.color_rgb[1], ci.color_rgb[2]);
        info.bits = pi.bits;
        info.bitsStored = ci.bits_stored > 0 ? ci.bits_stored : pi.bits;
        std::vector<uint64_t> levels;
        for (int32_t i = 0; i < pi.level_count; ++i) {
            wr_level lv = 0;
            if (wr_level_get(plane, i, &lv) != WR_OK) return fail();
            levels.push_back(lv);
        }
        m_channels.push_back(info);
        m_channelLevels.push_back(std::move(levels));
    }
    // Each channel's properties and full name, from the metadata JSON.
    size_t len = 0;
    if (wr_metadata_json(m_handle, nullptr, 0, &len) == WR_OK && len > 0) {
        QByteArray buf(qsizetype(len) + 1, '\0');
        if (wr_metadata_json(m_handle, buf.data(), size_t(buf.size()), &len) == WR_OK) {
            buf.resize(qsizetype(len));
            const QJsonArray pyramids = QJsonDocument::fromJson(buf).object().value(QLatin1String("pyramids")).toArray();
            const QJsonArray chans = pyramids.isEmpty() ? QJsonArray() : pyramids.at(0).toObject().value(QLatin1String("channels")).toArray();
            for (qsizetype c = 0; c < chans.size() && c < qsizetype(m_channels.size()); ++c) {
                const QJsonObject o = chans.at(c).toObject();
                const QString full = o.value(QLatin1String("name")).toString();
                if (!full.isEmpty()) m_channels[size_t(c)].name = full;  // the C struct cuts at 63 bytes
                const QJsonObject props = o.value(QLatin1String("properties")).toObject();
                for (auto it = props.begin(); it != props.end(); ++it)
                    m_channels[size_t(c)].properties.push_back({it.key(), it.value().toVariant().toString()});
            }
        }
    }
    int32_t n = 0;
    if (wr_display_defaults(m_handle, 0, m_z, nullptr, 0, &n) != WR_OK || n != int32_t(m_channels.size())) return fail();
    std::vector<wr_channel_display> d(static_cast<size_t>(n));
    for (auto& e : d) e.struct_size = sizeof e;
    if (wr_display_defaults(m_handle, 0, m_z, d.data(), n, &n) != WR_OK) return fail();
    for (const wr_channel_display& e : d) {
        ChannelDisplay cd;
        cd.channel = e.channel;
        cd.color = QColor(e.color_rgb[0], e.color_rgb[1], e.color_rgb[2]);
        cd.visible = e.visible != 0;
        cd.start = e.start;
        cd.end = e.end;
        cd.min = e.min;
        cd.max = e.max;
        m_displayDefaults.push_back(cd);
    }
    m_display = m_displayDefaults;
    m_combine = defaultCombine();
    return true;
}

std::vector<ChannelDisplay> Slide::display() const {
    std::lock_guard<std::mutex> lk(m_displayMu);
    return m_display;
}

ChannelCombine Slide::combine() const {
    std::lock_guard<std::mutex> lk(m_displayMu);
    return m_combine;
}

void Slide::setDisplay(std::vector<ChannelDisplay> display, ChannelCombine combine) {
    std::lock_guard<std::mutex> lk(m_displayMu);
    m_display = std::move(display);
    m_combine = combine;
}

QImage Slide::decodeChannelTile(int channel, int level, int x, int y, QString* error) const {
    if (channel < 0 || channel >= int(m_channels.size()) || level < 0 || level >= m_levels.size()) return {};
    const LevelInfo& l = m_levels[level];
    const int bits = m_channels[size_t(channel)].bits;
    QImage img(l.tileW, l.tileH, bits == 16 ? QImage::Format_Grayscale16 : QImage::Format_Grayscale8);
    wr_decode_opts opts{};
    opts.struct_size = sizeof opts;
    opts.samples = 1;
    opts.bits = bits;
    wr_pixels out{};
    out.struct_size = sizeof out;
    out.data = img.bits();
    out.capacity = size_t(img.sizeInBytes());
    out.stride = int32_t(img.bytesPerLine());
    const wr_level lv = m_channelLevels[size_t(channel)][size_t(level)];
    const int st = l.stitched ? wr_tile_stitched(lv, x, y, &opts, &out) : wr_tile_decoded(lv, x, y, &opts, &out);
    if (st != WR_OK) {
        if (error) *error = lastReaderError();
        return {};
    }
    if (out.width != l.tileW || out.height != l.tileH) img = img.copy(0, 0, out.width, out.height);
    return img;
}

QImage Slide::readChannelRegion(int channel, int level, const QRect& rect, QString* error) const {
    if (channel < 0 || channel >= int(m_channels.size()) || level < 0 || level >= m_levels.size() || rect.isEmpty()) return {};
    const int bits = m_channels[size_t(channel)].bits;
    QImage img(rect.size(), bits == 16 ? QImage::Format_Grayscale16 : QImage::Format_Grayscale8);
    wr_decode_opts opts{};
    opts.struct_size = sizeof opts;
    opts.samples = 1;
    opts.bits = bits;
    wr_pixels out{};
    out.struct_size = sizeof out;
    out.data = img.bits();
    out.capacity = size_t(img.sizeInBytes());
    out.stride = int32_t(img.bytesPerLine());
    if (wr_read_region(m_channelLevels[size_t(channel)][size_t(level)], rect.x(), rect.y(), rect.width(), rect.height(), &opts, &out) != WR_OK) {
        if (error) *error = lastReaderError();
        return {};
    }
    return img;
}

std::vector<quint32> Slide::channelHistogram(int channel, double lo, double hi, int bins) const {
    const int level = overviewLevel();
    const LevelInfo& l = m_levels[level];
    const QImage img = readChannelRegion(channel, level, QRect(0, 0, l.width, l.height));
    if (img.isNull() || bins < 1 || !(hi > lo)) return {};
    std::vector<quint32> h(size_t(bins), 0);
    const double scale = bins / (hi - lo);
    const bool wide = img.format() == QImage::Format_Grayscale16;
    for (int y = 0; y < img.height(); ++y) {
        const uchar* row = img.constScanLine(y);
        for (int x = 0; x < img.width(); ++x) {
            const double v = wide ? reinterpret_cast<const quint16*>(row)[x] : row[x];
            const int b = int((v - lo) * scale);
            if (b >= 0 && b < bins) ++h[size_t(b)];
            else if (b >= bins && v <= hi) ++h[size_t(bins - 1)];
        }
    }
    return h;
}

QImage Slide::compositeRegion(const QRectF& src, QSize out, QString* error) const {
    if (out.isEmpty() || src.isEmpty()) return {};
    const std::vector<ChannelDisplay> d = display();
    std::vector<wr_channel_display> wd(d.size());
    for (size_t i = 0; i < d.size(); ++i) {
        wr_channel_display& e = wd[i];
        e.struct_size = sizeof e;
        e.channel = d[i].channel;
        e.color_rgb[0] = uint8_t(d[i].color.red());
        e.color_rgb[1] = uint8_t(d[i].color.green());
        e.color_rgb[2] = uint8_t(d[i].color.blue());
        e.visible = d[i].visible;
        e.start = d[i].start;
        e.end = d[i].end;
        e.min = d[i].min;
        e.max = d[i].max;
    }
    QImage rgb(out, QImage::Format_RGB888);
    wr_pixels px{};
    px.struct_size = sizeof px;
    px.data = rgb.bits();
    px.capacity = size_t(rgb.sizeInBytes());
    px.stride = int32_t(rgb.bytesPerLine());
    const int64_t x0 = int64_t(std::floor(src.left())), y0 = int64_t(std::floor(src.top()));
    const int64_t w = std::max<int64_t>(1, int64_t(std::ceil(src.right())) - x0), h = std::max<int64_t>(1, int64_t(std::ceil(src.bottom())) - y0);
    const int32_t mode = combine() == ChannelCombine::Max ? WR_COMBINE_MAX : WR_COMBINE_ADD;
    if (wr_render_composite(m_handle, 0, m_z, x0, y0, w, h, out.width(), out.height(), wd.data(), int32_t(wd.size()), mode, &px) != WR_OK) {
        if (error) *error = lastReaderError();
        return {};
    }
    return rgb.convertToFormat(QImage::Format_RGBA8888);
}

QImage Slide::compositeImage(int maxSide) const {
    if (!isFluorescence()) return {};
    const QSizeF s = size();
    const QSize out = s.scaled(maxSide, maxSide, Qt::KeepAspectRatio).toSize().expandedTo(QSize(1, 1));
    return compositeRegion(QRectF(QPointF(0, 0), s), out, nullptr);
}

int Slide::overviewLevel() const {
    for (int i = int(m_levels.size()) - 1; i > 0; --i)
        if (std::max(m_levels[i].width, m_levels[i].height) >= 512) return i;
    return 0;
}

Slide::~Slide() {
    if (m_handle) wr_close(m_handle);
}

// wsireader reads the flag as a plain int32 (an atomic store from another
// thread); std::atomic<int32_t> is that int32 here.
static_assert(sizeof(std::atomic<int32_t>) == sizeof(int32_t) && std::atomic<int32_t>::is_always_lock_free);

std::vector<uint64_t> Slide::allLevelHandles() const {
    if (m_image) return {};
    // Coarsest first: the levels a user zooms through first.
    std::vector<uint64_t> out;
    for (int i = int(m_levels.size()) - 1; i >= 0; --i) {
        if (isFluorescence()) {
            for (const std::vector<uint64_t>& channel : m_channelLevels)
                if (size_t(i) < channel.size()) out.push_back(channel[size_t(i)]);
        } else {
            out.push_back(m_levels[i].handle);
        }
    }
    return out;
}

bool Slide::indexLevels(const std::atomic<int32_t>* cancel) const {
    const auto* flag = reinterpret_cast<const volatile int32_t*>(cancel);
    for (uint64_t level : allLevelHandles()) {
        // Returns at once for a level that needs nothing (every format but
        // DICOM, and DICOM with an offset table). A failed level stays failed
        // (indexFailed); the others still get done.
        if (wr_level_index(level, flag) == WR_ERR_CANCELLED) return false;
    }
    m_indexed = true;
    return true;
}

bool Slide::needsIndexing() const {
    for (uint64_t level : allLevelHandles()) {
        int32_t state = WR_INDEX_NOT_NEEDED;
        if (wr_level_index_state(level, &state) == WR_OK && state == WR_INDEX_NEEDED) return true;
    }
    return false;
}

bool Slide::indexFailed() const {
    for (uint64_t level : allLevelHandles()) {
        int32_t state = WR_INDEX_NOT_NEEDED;
        if (wr_level_index_state(level, &state) == WR_OK && state == WR_INDEX_FAILED) return true;
    }
    return false;
}

QImage Slide::decodeTile(int level, int x, int y, QString* error) const {
    const LevelInfo& l = m_levels[level];
    if (m_image) {
        QImage t = m_image->read(level, QRect(x * l.tileW, y * l.tileH, l.tileW, l.tileH), m_colorManaged.load(std::memory_order_relaxed));
        if (t.isNull() && error) *error = QStringLiteral("no tile %1,%2 in level %3").arg(x).arg(y).arg(level);
        return t;
    }
    if (isFluorescence()) {
        const int w = std::min(l.tileW, l.width - x * l.tileW), h = std::min(l.tileH, l.height - y * l.tileH);
        const double d = l.downsample;
        return compositeRegion(QRectF(x * l.tileW * d, y * l.tileH * d, w * d, h * d), QSize(w, h), error);
    }
    QImage img(l.tileW, l.tileH, QImage::Format_RGBA8888);
    wr_decode_opts opts{};
    opts.struct_size = sizeof opts;
    opts.samples = 4;  // RGBA, 8 bits
    opts.bits = 8;
    opts.flags = m_colorManaged.load(std::memory_order_relaxed) ? WR_DECODE_SRGB : 0u;
    wr_pixels out{};
    out.struct_size = sizeof out;
    out.data = img.bits();
    out.capacity = size_t(img.sizeInBytes());
    out.stride = int32_t(img.bytesPerLine());
    const int st = l.stitched ? wr_tile_stitched(l.handle, x, y, &opts, &out)
                              : wr_tile_decoded(l.handle, x, y, &opts, &out);
    if (st != WR_OK) {
        if (error) *error = lastReaderError();
        return {};
    }
    if (out.width != l.tileW || out.height != l.tileH) img = img.copy(0, 0, out.width, out.height);
    return img;
}

bool Slide::setColorManagement(bool enable) {
    // Per decode (WR_DECODE_SRGB); active only with lcms2 in the library and
    // a profile in the slide.
    // Since API 1.1 an WR_DECODE_SRGB read fails (WR_ERR_UNSUPPORTED) when
    // lcms2 can't use the slide's profile, so only turn it on when
    // wr_srgb_check says those reads will succeed. The check takes 130-190
    // ms, so it waits until color management is wanted, not every open.
    if (enable && m_cmAvailable && !m_cmChecked && m_handle) {
        m_cmChecked = true;
        if (wr_srgb_check(m_handle) != WR_OK) m_cmAvailable = false;
    }
    m_colorManaged = enable && m_cmAvailable;
    m_cmWanted = enable && m_cmLibrary;
    return m_colorManaged;
}

QImage Slide::readRegion(int level, const QRect& rect, QString* error) const {
    if (rect.isEmpty() || level < 0 || level >= m_levels.size()) return {};
    if (isFluorescence()) {
        const double d = m_levels[level].downsample;
        return compositeRegion(QRectF(rect.x() * d, rect.y() * d, rect.width() * d, rect.height() * d), rect.size(), error);
    }
    QImage img(rect.size(), QImage::Format_RGBA8888);
    if (m_image) {  // white outside the picture, as a slide's region
        img.fill(Qt::white);
        const QImage part = m_image->read(level, rect, m_colorManaged.load(std::memory_order_relaxed));
        if (!part.isNull()) {
            QPainter p(&img);
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.drawImage(rect.intersected(QRect(0, 0, m_levels[level].width, m_levels[level].height)).topLeft() - rect.topLeft(), part);
        }
        return img;
    }
    wr_decode_opts opts{};
    opts.struct_size = sizeof opts;
    opts.samples = 4;  // RGBA, 8 bits
    opts.bits = 8;
    opts.flags = m_colorManaged.load(std::memory_order_relaxed) ? WR_DECODE_SRGB : 0u;
    wr_pixels out{};
    out.struct_size = sizeof out;
    out.data = img.bits();
    out.capacity = size_t(img.sizeInBytes());
    out.stride = int32_t(img.bytesPerLine());
    if (wr_read_region(m_levels[level].handle, rect.x(), rect.y(), rect.width(), rect.height(), &opts, &out) != WR_OK) {
        if (error) *error = lastReaderError();
        return {};
    }
    return img;
}

namespace {
// Runs a libwsireader image call twice: a size query, then the decode into a
// QImage of that size.
template <typename Call>
QImage decodeImage(uint32_t flags, Call call) {
    wr_decode_opts opts{};
    opts.struct_size = sizeof opts;
    opts.samples = 4;  // RGBA, 8 bits
    opts.bits = 8;
    opts.flags = flags;
    wr_pixels q{};
    q.struct_size = sizeof q;
    call(&opts, &q);  // size query: fills width and height
    if (q.width <= 0 || q.height <= 0) return {};
    QImage img(q.width, q.height, QImage::Format_RGBA8888);
    wr_pixels out{};
    out.struct_size = sizeof out;
    out.data = img.bits();
    out.capacity = size_t(img.sizeInBytes());
    out.stride = int32_t(img.bytesPerLine());
    if (call(&opts, &out) != WR_OK) return {};
    return img;
}
}  // namespace

QImage Slide::thumbnailImage(int maxSide, const std::atomic<bool>* cancel) const {
    if (m_image) {  // its smallest copy that's big enough
        for (int i = int(m_levels.size()) - 1; i >= 0; --i)
            if (std::max(m_levels[i].width, m_levels[i].height) >= maxSide || i == 0) {
                QImage img = m_image->read(i, QRect(0, 0, m_levels[i].width, m_levels[i].height), m_colorManaged.load(std::memory_order_relaxed));
                return std::max(img.width(), img.height()) > maxSide ? img.scaled(maxSide, maxSide, Qt::KeepAspectRatio, Qt::SmoothTransformation) : img;
            }
    }
    if (QImage stored = storedThumbnail(maxSide); !stored.isNull()) return stored;
    const uint32_t flags = m_colorManaged.load(std::memory_order_relaxed) ? WR_DECODE_SRGB : 0u;
    QImage img = decodeImage(flags, [&](const wr_decode_opts* o, wr_pixels* out) {
        return wr_thumbnail(m_handle, maxSide, maxSide, o, out);
    });
    if (img.isNull() && !(cancel && *cancel)) img = overviewImage(maxSide, cancel);
    return img;
}

QImage Slide::overviewImage(int maxSide, const std::atomic<bool>* cancel) const {
    const int top = overviewLevel();
    const LevelInfo& l = m_levels[top];
    QImage img(l.width, l.height, QImage::Format_RGBA8888);
    img.fill(Qt::white);
    {
        QPainter p(&img);
        for (int y = 0; y < l.gridH; ++y)
            for (int x = 0; x < l.gridW; ++x) {
                if (cancel && *cancel) return {};
                QImage t = decodeTile(top, x, y);
                if (!t.isNull()) p.drawImage(x * l.tileW, y * l.tileH, t);
            }
    }
    return img.scaled(maxSide, maxSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

QImage Slide::storedThumbnail(int maxSide) const {
    if (isFluorescence() || m_image) return {};  // the channels' composite stands for it
    wr_slide_info si{};
    si.struct_size = sizeof si;
    if (wr_slide_info_get(m_handle, &si) != WR_OK) return {};
    for (int32_t i = 0; i < si.associated_count; ++i) {
        wr_associated_info ai{};
        ai.struct_size = sizeof ai;
        if (wr_associated_info_get(m_handle, i, &ai) != WR_OK || qstrcmp(ai.type, "thumbnail") != 0) continue;
        if (std::max(ai.width, ai.height) < maxSide || ai.width <= 0 || ai.height <= 0) return {};
        // The pyramid's shape, within a pixel of the thumbnail's rounding.
        const double w0 = m_levels[0].width, h0 = m_levels[0].height;
        if (std::abs(ai.height - ai.width * h0 / w0) > 1.5 && std::abs(ai.width - ai.height * w0 / h0) > 1.5) return {};
        // With color management on, it must be one a profile describes: its
        // own, or the slide's (an Aperio thumbnail, built from the pyramid).
        if (m_colorManaged.load(std::memory_order_relaxed) && ai.color_source != WR_COLOR_SOURCE_OWN && ai.color_source != WR_COLOR_SOURCE_SLIDE)
            return {};
        return associatedImage("thumbnail", maxSide);
    }
    return {};
}

QImage Slide::associatedImage(const char* type, int maxSide) const {
    if (m_image) return {};
    wr_slide_info si{};
    si.struct_size = sizeof si;
    if (wr_slide_info_get(m_handle, &si) != WR_OK) return {};
    for (int32_t i = 0; i < si.associated_count; ++i) {
        wr_associated_info ai{};
        ai.struct_size = sizeof ai;
        if (wr_associated_info_get(m_handle, i, &ai) != WR_OK || qstrcmp(ai.type, type) != 0) continue;
        // Converted only when a profile describes it: its own (with color
        // management wanted), or the slide's for one built from the pyramid
        // (wsireader says so only where that's certain: an Aperio thumbnail),
        // like the pyramid itself. One lcms2 can't use is shown as stored.
        const bool own = ai.color_source == WR_COLOR_SOURCE_OWN && m_cmWanted.load(std::memory_order_relaxed);
        const bool slide = ai.color_source == WR_COLOR_SOURCE_SLIDE && m_colorManaged.load(std::memory_order_relaxed);
        const bool convert = (own || slide) && wr_associated_srgb_check(m_handle, i) == WR_OK;
        QImage img = decodeImage(convert ? WR_DECODE_SRGB : 0u, [&](const wr_decode_opts* o, wr_pixels* out) {
            return wr_associated_decode(m_handle, i, o, out);
        });
        if (!img.isNull() && std::max(img.width(), img.height()) > maxSide)
            img = img.scaled(maxSide, maxSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return img;
    }
    return {};
}
