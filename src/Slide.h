// Slide: an open whole-slide image, read through libopentile (opentile-go).
#pragma once

#include <QByteArray>
#include <QImage>
#include <QString>
#include <QVector>

#include <atomic>
#include <cstdint>
#include <memory>

struct LevelInfo {
    int width = 0, height = 0;    // level size in pixels
    int tileW = 0, tileH = 0;     // tile size
    int gridW = 0, gridH = 0;     // tiles per axis (the stitched grid when `stitched`)
    double downsample = 1.0;      // level-0 width / this level's width
    // Stored tiles overlap (BIF frames, bordered DZI/SZI): read display tiles
    // with ot_tile_stitched, which composites/crops them into a clean grid.
    bool stitched = false;
};

class Slide {
public:
    // Opens `path`; returns nullptr and sets `error` on failure.
    static std::unique_ptr<Slide> open(const QString& path, QString* error);
    ~Slide();
    Slide(const Slide&) = delete;
    Slide& operator=(const Slide&) = delete;

    const QString& path() const { return m_path; }
    const QVector<LevelInfo>& levels() const { return m_levels; }
    QSizeF size() const { return QSizeF(m_levels[0].width, m_levels[0].height); }
    // The level for the always-loaded backdrop and the navigator thumbnail:
    // the coarsest one at least 512 px on its long side (or level 0). DZI
    // pyramids run down to 1×1, and BIF's smallest levels show frame gaps.
    int overviewLevel() const;
    double magnification() const { return m_magnification; }
    double mppX() const { return m_mppX; }
    double mppY() const { return m_mppY; }
    // Hamamatsu NDPI only: the image center's offset from the slide center,
    // in nm (tags 65422 and 65423), which NDPA annotations are relative to.
    // False when the slide has none.
    bool slideCenterOffsetNm(double* x, double* y) const {
        if (!m_hasOffset) return false;
        *x = m_offsetXnm;
        *y = m_offsetYnm;
        return true;
    }
    const QByteArray& iccProfile() const { return m_icc; }

    // Decodes tile (x, y) of `level` to RGBA8 at the level's full tile size.
    // Thread-safe. Returns a null image and sets `error` on failure.
    QImage decodeTile(int level, int x, int y, QString* error = nullptr) const;

    // The pixels of `rect` (in `level`'s own pixel coordinates; parts
    // outside the slide are white) in RGBA8, color-managed when that's on.
    // Thread-safe. Null (and `error` set) on failure.
    QImage readRegion(int level, const QRect& rect, QString* error = nullptr) const;

    // Small pictures of the whole slide for the slide gallery, fitted into
    // maxSide x maxSide, in RGBA8. Null when the slide has none.
    // The slide's thumbnail: the stored one, or else overviewImage.
    // (Not ot_thumbnail, which takes minutes on legacy iScan BIF.)
    QImage thumbnailImage(int maxSide, const std::atomic<bool>* cancel = nullptr) const;
    // The overview level, composed from its tiles and fitted into maxSide.
    // Null if `cancel` was set meanwhile.
    QImage overviewImage(int maxSide, const std::atomic<bool>* cancel = nullptr) const;
    // An associated image by type ("label", "overview", "macro", ...).
    QImage associatedImage(const char* type, int maxSide) const;

    // ICC color management (slide profile -> sRGB, lcms2) for subsequent
    // decodes. Returns true if it is now active.
    bool setColorManagement(bool enable);
    bool colorManaged() const { return m_colorManaged; }

private:
    Slide() = default;
    void readSlideCenterOffset();
    uint64_t m_handle = 0;  // ot_slide; 0 = none
    QString m_path;
    QVector<LevelInfo> m_levels;
    double m_magnification = 0, m_mppX = 0, m_mppY = 0;
    bool m_hasOffset = false;
    double m_offsetXnm = 0, m_offsetYnm = 0;
    QByteArray m_icc;
    bool m_cmAvailable = false;              // lcms2 in the library and a profile in the slide
    std::atomic<bool> m_colorManaged{false};  // read by decode threads
};

QString lastOpentileError();
