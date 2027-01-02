// Slide: an open whole-slide image, read through libwsireader (wsireader),
// or a plain picture (ImageSource) shown as a one-level slide.
#pragma once

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

class ImageSource;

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

// One fluorescence channel: a gray plane of the slide's (first) pyramid.
struct ChannelInfo {
    QString name;        // from the file; "" when it gives none
    int bits = 8;        // bits per stored sample: 8 or 16
    int bitsStored = 8;  // significant bits (e.g. 12 of 16)
    QColor fileColor;    // the display color the file gives; invalid if none
    // What the file says about it (filters, wavelengths, exposure...), as
    // wsireader reports it ("leica.excitation_filter", "dicom.illumination_wavelength_nm").
    std::vector<std::pair<QString, QString>> properties;
};

// How a channel shows in the composite, as wsireader's wr_channel_display:
// a sample x maps to v = clamp((x - start) / (end - start), 0, 1) (or, when
// end <= start, 1 at or above end, else 0), which adds v * color.
struct ChannelDisplay {
    int channel = 0;
    QColor color;
    bool visible = true;
    double start = 0, end = 255;  // display window, in stored sample units
    double min = 0, max = 255;    // data range (what a window slider spans)
    bool operator==(const ChannelDisplay& o) const {
        return channel == o.channel && color == o.color && visible == o.visible && start == o.start && end == o.end && min == o.min && max == o.max;
    }
};

// How visible channels combine: added per component (saturating; OMERO's
// sum) or the largest per component ("lighten").
enum class ChannelCombine { Add, Max };

// A DICOM whole-slide series, as libwsireader lists it.
struct DicomSeries {
    QString uid;
    QString containerId;  // (0040,0512): the slide's identifier, often its barcode
    QString description;  // (0008,103E)
    QString openPath;     // a file that opens this series
    bool dominant = false;  // the series opening the folder shows
};

// What the file says about a slide, beyond what drawing it needs: for Slide
// Info. Read on demand (Slide::details).
struct SlideDetails {
    QString format;       // e.g. "Aperio SVS"
    QString manufacturer, model, serial;  // the scanner's; "" when not given
    QStringList software;
    QString acquired;     // when it was scanned, ISO 8601 as reported; "" if unknown
    QString description;  // the TIFF image description, as stored; "" if none
    std::vector<std::pair<QString, QString>> properties;  // the vendor's, by key
    QStringList levelCompression;  // per level, e.g. "JPEG"
    std::vector<double> focalPlanes;  // each one's offset from the nominal plane, µm
    int nominalFocalPlane = 0;
    struct Associated {
        QString type;  // "label", "overview", "thumbnail", "macro", ...
        QSize size;
        QString compression;
    };
    std::vector<Associated> associated;
    QStringList files;  // the files the slide is read from, absolute
    int samples = 3, bits = 8;  // per pixel of the default plane: 3 x 8 RGB
    // A plain picture (Slide::isPlainImage): the resolution its file states,
    // in dots per inch (0: none), taken as its scale only when fine enough.
    double fileDpi = 0;
};

class Slide {
public:
    // Opens `path`; returns nullptr and sets `error` on failure.
    static std::unique_ptr<Slide> open(const QString& path, QString* error);
    // How many times open() has been called (tests: a slide opened once).
    static int openCount();
    // wsireader's cache of DICOM frame indexes (see indexLevels) on disk, in
    // its per-user folder (indexCacheFolder), shared with other wsireader
    // tools: a slide walked once is never walked again. Off unless turned on
    // here; the memory cache is always on. False (and `error`) when the
    // folder can't be created.
    static bool setIndexCacheOnDisk(bool on, QString* error = nullptr);
    static QString indexCacheFolder();
    // The bytes of its files in that folder.
    static qint64 indexCacheBytes();
    // Empties the cache, in memory and in the folder (also with the disk
    // cache off). Open slides keep their indexes.
    static void clearIndexCache();
    // The DICOM whole-slide series among the files directly in folder `path`
    // (found by their DICM preamble, whatever their names), or, for one
    // DICOM file, its own series. Empty if there are none or `path` isn't
    // DICOM. Reads only headers.
    static QList<DicomSeries> dicomSeries(const QString& path);
    ~Slide();
    Slide(const Slide&) = delete;
    Slide& operator=(const Slide&) = delete;

    const QString& path() const { return m_path; }
    // A plain picture (PNG, JPEG, TIFF, ...), not a whole-slide image: one
    // level from the file, with smaller copies made at open; no associated
    // images.
    bool isPlainImage() const { return m_image != nullptr; }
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
    // Format, scanner, description, vendor properties, compression, focal
    // planes, associated images and files: what Slide Info shows.
    SlideDetails details() const;

    // Decodes tile (x, y) of `level` to RGBA8 at the level's full tile size.
    // For a fluorescence slide, the composite of its channels as they're
    // shown (display()). Thread-safe. Returns a null image and sets `error`
    // on failure.
    QImage decodeTile(int level, int x, int y, QString* error = nullptr) const;

    // The pixels of `rect` (in `level`'s own pixel coordinates; parts
    // outside the slide are white, black on a fluorescence slide) in RGBA8,
    // color-managed when that's on; a fluorescence slide's composite as
    // shown. Thread-safe. Null (and `error` set) on failure.
    QImage readRegion(int level, const QRect& rect, QString* error = nullptr) const;

    // Finds where every level's tiles are in the file now, coarsest level
    // first, so that zooming in never waits for it. Only DICOM levels with
    // no offset table need this; wsireader otherwise does it on the level's
    // first tile read (0.6 s for 116,000 frames, 40 s for a 9 GB file on a
    // USB disk). wsireader keeps what it finds after the slide is closed (in
    // memory, and on disk when its cache folder is set), and does each level
    // once, also when a tile read does it at the same time. Setting `cancel`
    // nonzero from another thread stops it within milliseconds; a level
    // stopped partway starts over next time. Returns false when stopped.
    // Thread-safe; slow, so call it off the GUI thread.
    bool indexLevels(const std::atomic<int32_t>* cancel = nullptr) const;
    // indexLevels has finished (tests).
    bool levelsIndexed() const { return m_indexed; }
    // Some level still needs indexing / indexing one failed (the file is
    // damaged, or couldn't be read then; its tiles fail until the slide is
    // reopened). Both read nothing.
    bool needsIndexing() const;
    bool indexFailed() const;

    // ---- fluorescence channels ----
    // A fluorescence slide: its pyramid's planes are gray channels (8- or
    // 16-bit) rather than one RGB plane. Brightfield slides have none.
    bool isFluorescence() const { return !m_channels.empty(); }
    const std::vector<ChannelInfo>& channels() const { return m_channels; }
    // Tile (x, y) of `level` of one channel, as stored: Grayscale8 or
    // Grayscale16 (Qt's native-endian uint16, the file's units) at the
    // level's full tile size, 0 outside the image. Thread-safe.
    QImage decodeChannelTile(int channel, int level, int x, int y, QString* error = nullptr) const;
    // The samples of `rect` (in `level`'s pixels; 0 outside the image) of one
    // channel, as stored (Grayscale8 / Grayscale16). Thread-safe.
    QImage readChannelRegion(int channel, int level, const QRect& rect, QString* error = nullptr) const;
    // How the channel's samples spread over [lo, hi] in `bins` equal bins,
    // from the overview level (overviewLevel()). Empty on failure.
    std::vector<quint32> channelHistogram(int channel, double lo, double hi, int bins) const;
    // wsireader's defaults: the file's color (else a fixed palette), the
    // window from the 0.1st to the 99.9th percentile of the coarsest level,
    // every channel visible. Add for up to 7 channels, Max beyond (adding
    // many turns everything white), as wsireader's thumbnail does.
    const std::vector<ChannelDisplay>& displayDefaults() const { return m_displayDefaults; }
    ChannelCombine defaultCombine() const { return m_channels.size() <= 7 ? ChannelCombine::Add : ChannelCombine::Max; }
    // How the channels are shown now (the view and the composite reads).
    // Thread-safe.
    std::vector<ChannelDisplay> display() const;
    ChannelCombine combine() const;
    void setDisplay(std::vector<ChannelDisplay> display, ChannelCombine combine);
    // The composite as shown, of the whole slide, fitted into maxSide (RGBA8).
    QImage compositeImage(int maxSide) const;
    // ... of the level-0 rect `src`, resampled to `out` (RGBA8), as
    // wsireader renders it (wr_render_composite). Black outside the image.
    QImage compositeRegion(const QRectF& src, QSize out, QString* error = nullptr) const;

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
    bool openChannels(QString* error);
    // Every level handle: the channels' on a fluorescence slide, coarsest first.
    std::vector<uint64_t> allLevelHandles() const;

    std::vector<ChannelInfo> m_channels;
    std::vector<std::vector<uint64_t>> m_channelLevels;  // [channel][level]: wr_level
    int m_z = 0;  // the focal plane shown: the nominal one
    std::vector<ChannelDisplay> m_displayDefaults;
    mutable std::mutex m_displayMu;
    std::vector<ChannelDisplay> m_display;
    ChannelCombine m_combine = ChannelCombine::Add;
    uint64_t m_handle = 0;  // wr_slide; 0 = none
    std::unique_ptr<ImageSource> m_image;  // or this, for a plain picture
    bool openImage(std::unique_ptr<ImageSource> image);
    QString m_path;
    QVector<LevelInfo> m_levels;
    double m_magnification = 0, m_mppX = 0, m_mppY = 0;
    int m_defaultRotation = 0;
    bool m_mirax = false;  // its label is stored upside down
    int m_format = 0;  // WR_FORMAT_*
    bool m_hasOffset = false;
    double m_offsetXnm = 0, m_offsetYnm = 0;
    QByteArray m_icc;
    bool m_cmLibrary = false;                // lcms2 in the library
    bool m_cmAvailable = false;              // ... and a profile in the slide
    bool m_cmChecked = false;                // wr_srgb_check has run (on first use)
    std::atomic<bool> m_colorManaged{false};  // pyramid decodes; read by decode threads
    mutable std::atomic<bool> m_indexed{false};  // indexLevels has finished
    std::atomic<bool> m_cmWanted{false};      // associated images (their own profiles)
};

QString lastReaderError();
