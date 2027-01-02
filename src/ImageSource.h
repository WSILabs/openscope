// ImageSource: a picture that isn't a whole-slide image (a PNG, JPEG, TIFF,
// BMP or GIF; later other DICOM images), shown as a one-level slide: Slide
// opens one when wsireader can't read the file, and reads its levels and
// tiles from here. The picture is decoded once, at open, and kept with
// halved copies down to 512 px, the pyramid the view draws from.
#pragma once

#include <QByteArray>
#include <QColorSpace>
#include <QImage>
#include <QString>
#include <QStringList>

#include <memory>
#include <utility>
#include <vector>

class ImageSource {
public:
    virtual ~ImageSource() = default;

    // A plain image file Qt can read (by its contents, not its name), or
    // nullptr with `error` set: not one (error empty), or one that failed.
    static std::unique_ptr<ImageSource> openPlain(const QString& path, QString* error);
    // The file names it takes (File > Open, the gallery): "png", "jpg", ...
    static QStringList plainSuffixes();
    // Bigger than this (pixels) isn't opened: a pyramid format is the way.
    static constexpr qint64 kMaxPixels = 600'000'000;

    // Level 0 first; each half the one before, down to 512 px or less.
    const std::vector<QImage>& levels() const { return m_levels; }
    double mppX() const { return m_mppX; }  // 0: not known
    double mppY() const { return m_mppY; }
    const QByteArray& iccProfile() const { return m_icc; }
    // Its colors, when the file says (an ICC profile, a PNG's sRGB or gAMA
    // chunks); invalid when it doesn't.
    const QColorSpace& colorSpace() const { return m_colorSpace; }
    QString formatName() const { return m_format; }     // "PNG image", ...
    QString compression() const { return m_compression; }  // "PNG", "JPEG", ...
    int samples() const { return m_samples; }  // 1 gray, 3 RGB, 4 RGBA (8 bits each)
    double fileDpi() const { return m_dpi; }    // as the file states it; 0: none
    std::vector<std::pair<QString, QString>> properties() const { return m_properties; }

    // `rect` of `level` (in its pixels; clipped to it), RGBA8; in sRGB when
    // `srgb` and the picture has a color space that isn't sRGB.
    QImage read(int level, const QRect& rect, bool srgb) const;

protected:
    std::vector<QImage> m_levels;
    double m_mppX = 0, m_mppY = 0;
    double m_dpi = 0;
    int m_samples = 3;
    QByteArray m_icc;
    QColorSpace m_colorSpace;
    QString m_format, m_compression;
    std::vector<std::pair<QString, QString>> m_properties;

    // Fills m_levels from level 0.
    void buildLevels(QImage level0);
};
