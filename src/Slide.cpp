#include "Slide.h"

#include <wsireader.h>

#include <QDir>
#include <QJsonArray>
#include <QPainter>
#include <QTransform>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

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

std::unique_ptr<Slide> Slide::open(const QString& path, QString* error) {
    std::unique_ptr<Slide> s(new Slide);
    QByteArray p = path.toUtf8();
    wr_slide h = 0;
    if (wr_open(p.constData(), nullptr, &h) != WR_OK) {
        if (error) *error = lastReaderError();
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
    return s;
}

int Slide::overviewLevel() const {
    for (int i = int(m_levels.size()) - 1; i > 0; --i)
        if (std::max(m_levels[i].width, m_levels[i].height) >= 512) return i;
    return 0;
}

Slide::~Slide() {
    if (m_handle) wr_close(m_handle);
}

QImage Slide::decodeTile(int level, int x, int y, QString* error) const {
    const LevelInfo& l = m_levels[level];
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
    if (enable && m_cmAvailable && !m_cmChecked) {
        m_cmChecked = true;
        if (wr_srgb_check(m_handle) != WR_OK) m_cmAvailable = false;
    }
    m_colorManaged = enable && m_cmAvailable;
    m_cmWanted = enable && m_cmLibrary;
    return m_colorManaged;
}

QImage Slide::readRegion(int level, const QRect& rect, QString* error) const {
    if (rect.isEmpty() || level < 0 || level >= m_levels.size()) return {};
    QImage img(rect.size(), QImage::Format_RGBA8888);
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
