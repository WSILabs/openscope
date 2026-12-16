// Slide: an open whole-slide image, read through libwsireader (wsireader).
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
    // with wr_tile_stitched, which composites/crops them into a clean grid.
    bool stitched = false;
    uint64_t handle = 0;  // wr_level (owned by the slide, valid until wr_close)
};

// A DICOM whole-slide series, as libwsireader lists it.
struct DicomSeries {
    QString uid;
    QString containerId;  // (0040,0512): the slide's identifier, often its barcode
    QString description;  // (0008,103E)
    QString openPath;     // a file that opens this series
    bool dominant = false;  // the series opening the folder shows
};

class Slide {
public:
    // Opens `path`; returns nullptr and sets `error` on failure.
    static std::unique_ptr<Slide> open(const QString& path, QString* error);
    // The DICOM whole-slide series among the files directly in folder `path`
    // (found by their DICM preamble, whatever their names), or, for one
    // DICOM file, its own series. Empty if there are none or `path` isn't
    // DICOM. Reads only headers.
    static QList<DicomSeries> dicomSeries(const QString& path);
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
    // How the slide is shown by default, in degrees clockwise (0, 90, 180 or
    // 270). The pixels are read as stored; this is a viewing choice. MIRAX
    // slides are stored turned a quarter turn from how they're read: their
    // VIMSLIDE_SLIDE_ROTATION when the file has one, else 90.
    int defaultRotation() const { return m_defaultRotation; }
    // The format's rule for the label image: the clockwise turn that makes
    // its text lines horizontal and upright (MIRAX stores it upside down:
    // 180). associatedImage returns labels as stored.
    int labelRotation() const { return m_mirax ? 180 : 0; }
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
    // The slide's thumbnail: the stored one (storedThumbnail) when it will
    // do, else rendered from the pyramid (wr_thumbnail), else overviewImage.
    // Color-managed with the slide's profile when that's on.
    QImage thumbnailImage(int maxSide, const std::atomic<bool>* cancel = nullptr) const;
    // The thumbnail image the scanner stored with the slide, fitted into
    // maxSide. Null unless it is at least maxSide on its long side, has the
    // pyramid's shape (so it covers the whole slide) and needs no color
    // conversion it can't get (with color management on, one no profile
    // describes is left to the pyramid; an Aperio thumbnail uses the slide's).
    // Reading it takes milliseconds, where rendering from the pyramid decodes
    // a whole small level.
    QImage storedThumbnail(int maxSide) const;
    // The overview level, composed from its tiles and fitted into maxSide.
    // Null if `cancel` was set meanwhile.
    QImage overviewImage(int maxSide, const std::atomic<bool>* cancel = nullptr) const;
    // An associated image by type ("label", "overview", "macro", ...). With
    // color management on, converted to sRGB only when a profile describes
    // the image: its own (DICOM), or the slide's for a thumbnail built from
    // the pyramid (Aperio SVS; wsireader reports that only where it's
    // certain). The slide's profile never applies to a label or macro camera.
    QImage associatedImage(const char* type, int maxSide) const;

    // ICC color management (-> sRGB, lcms2) for subsequent decodes. Returns
    // true if it is now active for the pyramid (the slide has a profile).
    bool setColorManagement(bool enable);
    bool colorManaged() const { return m_colorManaged; }

private:
    Slide() = default;
    void readSlideCenterOffset();
    uint64_t m_handle = 0;  // wr_slide; 0 = none
    QString m_path;
    QVector<LevelInfo> m_levels;
    double m_magnification = 0, m_mppX = 0, m_mppY = 0;
    int m_defaultRotation = 0;
    bool m_mirax = false;  // its label is stored upside down
    bool m_hasOffset = false;
    double m_offsetXnm = 0, m_offsetYnm = 0;
    QByteArray m_icc;
    bool m_cmLibrary = false;                // lcms2 in the library
    bool m_cmAvailable = false;              // ... and a profile in the slide
    bool m_cmChecked = false;                // wr_srgb_check has run (on first use)
    std::atomic<bool> m_colorManaged{false};  // pyramid decodes; read by decode threads
    std::atomic<bool> m_cmWanted{false};      // associated images (their own profiles)
};

QString lastReaderError();
