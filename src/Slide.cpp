#include "Slide.h"

#include <opentile.h>

QString lastOpentileError() {
    char buf[1024];
    size_t n = ot_last_error(buf, sizeof buf);
    return QString::fromUtf8(buf, int(qMin(n, sizeof buf - 1)));
}

std::unique_ptr<Slide> Slide::open(const QString& path, QString* error) {
    std::unique_ptr<Slide> s(new Slide);
    QByteArray p = path.toUtf8();
    if (ot_open(p.data(), &s->m_handle) != OT_OK) {
        if (error) *error = lastOpentileError();
        s->m_handle = 0;
        return nullptr;
    }
    s->m_path = path;
    ot_slide_info_t si{};
    if (ot_slide_info(s->m_handle, &si) != OT_OK || si.level_count < 1) {
        if (error) *error = si.level_count < 1 ? QStringLiteral("slide has no levels") : lastOpentileError();
        return nullptr;
    }
    s->m_magnification = si.magnification;
    s->m_mppX = si.mpp_x;
    s->m_mppY = si.mpp_y;
    if (si.icc_size > 0) {
        s->m_icc.resize(si.icc_size);
        if (ot_icc_profile(s->m_handle, reinterpret_cast<uint8_t*>(s->m_icc.data()), size_t(s->m_icc.size())) != OT_OK)
            s->m_icc.clear();
    }
    for (int i = 0; i < si.level_count; ++i) {
        ot_level_info_t li{};
        if (ot_level_info(s->m_handle, i, &li) != OT_OK) {
            if (error) *error = lastOpentileError();
            return nullptr;
        }
        if (li.overlapping) {
            if (error) *error = QStringLiteral("level %1 is stitched/overlapping (e.g. BIF); not supported yet").arg(i);
            return nullptr;
        }
        LevelInfo l;
        l.width = li.width;
        l.height = li.height;
        l.tileW = li.tile_w;
        l.tileH = li.tile_h;
        l.gridW = li.grid_w;
        l.gridH = li.grid_h;
        s->m_levels.push_back(l);
    }
    const double w0 = s->m_levels[0].width;
    for (auto& l : s->m_levels) l.downsample = w0 / l.width;
    return s;
}

Slide::~Slide() {
    if (m_handle) ot_close(m_handle);
}

QImage Slide::decodeTile(int level, int x, int y, QString* error) const {
    const LevelInfo& l = m_levels[level];
    QImage img(l.tileW, l.tileH, QImage::Format_RGBA8888);
    int32_t w = 0, h = 0;
    // QImage rows are 32-bit aligned; RGBA8 rows are already tightly packed.
    if (ot_decode_tile_rgba(m_handle, level, x, y, img.bits(), size_t(img.sizeInBytes()), &w, &h) != OT_OK) {
        if (error) *error = lastOpentileError();
        return {};
    }
    if (w != l.tileW || h != l.tileH) img = img.copy(0, 0, w, h);
    return img;
}

bool Slide::setColorManagement(bool enable) {
    m_colorManaged = ot_set_color_management(m_handle, enable ? 1 : 0) == 1;
    return m_colorManaged;
}
