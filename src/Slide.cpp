#include "Slide.h"

#include <opentile.h>

#include <QJsonArray>
#include <QPainter>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

// Slides are read from their first pyramid (multi-pyramid formats such as
// Leica SCN or OME-TIFF series aren't offered yet).
static constexpr int32_t kPyramid = 0;

QString lastOpentileError() {
    size_t n = 0;
    ot_last_error(nullptr, 0, &n);  // size query
    QByteArray buf(qsizetype(n) + 1, '\0');
    if (n == 0 || ot_last_error(buf.data(), size_t(buf.size()), &n) != OT_OK)
        return QStringLiteral("libopentile error %1").arg(ot_last_error_code());
    return QString::fromUtf8(buf.constData(), qsizetype(n));
}

// NDPI tags 65422 and 65423 (SLONG, nm), from level 0's IFD. libopentile
// doesn't report them yet (WSILabs/opentile-go#142), and its tag JSON
// decodes only unsigned types, so the value comes from the raw bytes (NDPI
// is always little-endian).
void Slide::readSlideCenterOffset() {
    size_t n = 0;
    if (ot_tiff_tags_json(m_handle, kPyramid, 0, nullptr, 0, &n) != OT_OK || n == 0) return;  // size query
    QByteArray buf(qsizetype(n) + 1, '\0');  // and the terminating NUL
    if (ot_tiff_tags_json(m_handle, kPyramid, 0, buf.data(), size_t(buf.size()), &n) != OT_OK) return;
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
    ot_slide h = 0;
    if (ot_open(p.constData(), nullptr, &h) != OT_OK) {
        if (error) *error = lastOpentileError();
        return nullptr;
    }
    s->m_handle = h;
    s->m_path = path;
    ot_slide_info si{};
    si.struct_size = sizeof si;
    ot_pyramid_info pi{};
    pi.struct_size = sizeof pi;
    if (ot_slide_info_get(h, &si) != OT_OK || ot_pyramid_info_get(h, kPyramid, &pi) != OT_OK) {
        if (error) *error = lastOpentileError();
        return nullptr;
    }
    if (pi.level_count < 1) {
        if (error) *error = QStringLiteral("slide has no levels");
        return nullptr;
    }
    s->m_magnification = si.magnification;
    s->m_mppX = si.mpp_x;
    s->m_mppY = si.mpp_y;
    if (si.format == OT_FORMAT_NDPI) s->readSlideCenterOffset();
    if (si.icc_size > 0) {
        s->m_icc.resize(qsizetype(si.icc_size));
        size_t n = 0;
        if (ot_icc_profile(h, reinterpret_cast<uint8_t*>(s->m_icc.data()), size_t(s->m_icc.size()), &n) != OT_OK)
            s->m_icc.clear();
        else
            s->m_icc.resize(qsizetype(n));
    }
    int32_t cmAvailable = 0;
    s->m_cmLibrary = ot_color_management_available(&cmAvailable) == OT_OK && cmAvailable;
    s->m_cmAvailable = s->m_cmLibrary && !s->m_icc.isEmpty();
#if OT_API_VERSION_MAJOR > 1 || OT_API_VERSION_MINOR >= 1
    // Since API 1.1 an OT_DECODE_SRGB read fails (OT_ERR_UNSUPPORTED) when
    // lcms2 can't use the slide's profile, so only offer color management
    // when ot_srgb_check says those reads will succeed.
    if (s->m_cmAvailable && ot_srgb_check(h) != OT_OK) s->m_cmAvailable = false;
#endif
    for (int32_t i = 0; i < pi.level_count; ++i) {
        ot_level_info li{};
        li.struct_size = sizeof li;
        if (ot_level_info_get(h, kPyramid, i, &li) != OT_OK) {
            if (error) *error = lastOpentileError();
            return nullptr;
        }
        LevelInfo l;
        l.width = li.width;
        l.height = li.height;
        l.tileW = li.tile_w;
        l.tileH = li.tile_h;
        // Overlapping tiles (BIF, bordered DZI/SZI) aren't a clean partition of
        // the level; the stitched grid is, with tiles of the stored tile size.
        l.stitched = li.overlap_mode != OT_OVERLAP_NONE;
        l.gridW = l.stitched ? li.stitched_grid_w : li.grid_w;
        l.gridH = l.stitched ? li.stitched_grid_h : li.grid_h;
        s->m_levels.push_back(l);
    }
    const double w0 = s->m_levels[0].width;
    for (auto& l : s->m_levels) l.downsample = w0 / l.width;
    return s;
}

int Slide::overviewLevel() const {
    for (int i = int(m_levels.size()) - 1; i > 0; --i)
        if (std::max(m_levels[i].width, m_levels[i].height) >= 512) return i;
    return 0;
}

Slide::~Slide() {
    if (m_handle) ot_close(m_handle);
}

QImage Slide::decodeTile(int level, int x, int y, QString* error) const {
    const LevelInfo& l = m_levels[level];
    QImage img(l.tileW, l.tileH, QImage::Format_RGBA8888);
    ot_decode_opts opts{};
    opts.struct_size = sizeof opts;
    opts.pixel_format = OT_PIXEL_RGBA8;
    opts.flags = m_colorManaged.load(std::memory_order_relaxed) ? OT_DECODE_SRGB : 0u;
    ot_image out{};
    out.struct_size = sizeof out;
    out.data = img.bits();
    out.capacity = size_t(img.sizeInBytes());
    out.stride = int32_t(img.bytesPerLine());
    const int st = l.stitched ? ot_tile_stitched(m_handle, kPyramid, level, x, y, &opts, &out)
                              : ot_tile_decoded(m_handle, kPyramid, level, x, y, &opts, &out);
    if (st != OT_OK) {
        if (error) *error = lastOpentileError();
        return {};
    }
    if (out.width != l.tileW || out.height != l.tileH) img = img.copy(0, 0, out.width, out.height);
    return img;
}

bool Slide::setColorManagement(bool enable) {
    // Per decode (OT_DECODE_SRGB); active only with lcms2 in the library and
    // a profile in the slide.
    m_colorManaged = enable && m_cmAvailable;
    m_cmWanted = enable && m_cmLibrary;
    return m_colorManaged;
}

QImage Slide::readRegion(int level, const QRect& rect, QString* error) const {
    if (rect.isEmpty() || level < 0 || level >= m_levels.size()) return {};
    QImage img(rect.size(), QImage::Format_RGBA8888);
    ot_decode_opts opts{};
    opts.struct_size = sizeof opts;
    opts.pixel_format = OT_PIXEL_RGBA8;
    opts.flags = m_colorManaged.load(std::memory_order_relaxed) ? OT_DECODE_SRGB : 0u;
    ot_image out{};
    out.struct_size = sizeof out;
    out.data = img.bits();
    out.capacity = size_t(img.sizeInBytes());
    out.stride = int32_t(img.bytesPerLine());
    if (ot_read_region(m_handle, kPyramid, level, rect.x(), rect.y(), rect.width(), rect.height(), &opts, &out) != OT_OK) {
        if (error) *error = lastOpentileError();
        return {};
    }
    return img;
}

namespace {
// Runs a libopentile image call twice: a size query, then the decode into a
// QImage of that size.
template <typename Call>
QImage decodeImage(uint32_t flags, Call call) {
    ot_decode_opts opts{};
    opts.struct_size = sizeof opts;
    opts.pixel_format = OT_PIXEL_RGBA8;
    opts.flags = flags;
    ot_image q{};
    q.struct_size = sizeof q;
    call(&opts, &q);  // size query: fills width and height
    if (q.width <= 0 || q.height <= 0) return {};
    QImage img(q.width, q.height, QImage::Format_RGBA8888);
    ot_image out{};
    out.struct_size = sizeof out;
    out.data = img.bits();
    out.capacity = size_t(img.sizeInBytes());
    out.stride = int32_t(img.bytesPerLine());
    if (call(&opts, &out) != OT_OK) return {};
    return img;
}
}  // namespace

QImage Slide::thumbnailImage(int maxSide, const std::atomic<bool>* cancel) const {
    const uint32_t flags = m_colorManaged.load(std::memory_order_relaxed) ? OT_DECODE_SRGB : 0u;
    QImage img = decodeImage(flags, [&](const ot_decode_opts* o, ot_image* out) {
        return ot_thumbnail(m_handle, maxSide, maxSide, o, out);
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

QImage Slide::associatedImage(const char* type, int maxSide) const {
    ot_slide_info si{};
    si.struct_size = sizeof si;
    if (ot_slide_info_get(m_handle, &si) != OT_OK) return {};
    for (int32_t i = 0; i < si.associated_count; ++i) {
        ot_associated_info ai{};
        ai.struct_size = sizeof ai;
        if (ot_associated_info_get(m_handle, i, &ai) != OT_OK || qstrcmp(ai.type, type) != 0) continue;
        // Only an image with its own profile is converted; one lcms2 can't
        // use is shown as stored.
        const bool convert = m_cmWanted.load(std::memory_order_relaxed) && ai.color_source == OT_COLOR_SOURCE_OWN &&
                             ot_associated_srgb_check(m_handle, i) == OT_OK;
        QImage img = decodeImage(convert ? OT_DECODE_SRGB : 0u, [&](const ot_decode_opts* o, ot_image* out) {
            return ot_associated_decode(m_handle, i, o, out);
        });
        if (!img.isNull() && std::max(img.width(), img.height()) > maxSide)
            img = img.scaled(maxSide, maxSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return img;
    }
    return {};
}
