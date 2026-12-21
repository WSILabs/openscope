// Snapshot: the view, or the whole slide, as a flat image (PNG, JPEG, BMP),
// with or without the annotations and a scale bar. Rendered on the CPU from
// the slide's levels (as the view shows them: color management, fluorescence
// channels, rotation), so it can be larger than the screen.
#pragma once

#include <QColor>
#include <QImage>
#include <QRectF>
#include <QSize>
#include <QString>

#include <atomic>
#include <functional>
#include <vector>

class Slide;
class AnnotationModel;
class QPainter;

namespace snapshot {

// How the scale bar is drawn. For publications and talks a picture often
// needs a style of its own: the plain lines leave room to put one's own
// label (or styling) over it.
enum class BarStyle {
    AsShown,        // the app's: translucent dark box, white bar and length
    BlackText,      // black bar with its length above, no box (as in most papers)
    WhiteText,      // white bar with its length above, no box
    WhiteBox,       // opaque white box, black bar and length
    BlackBox,       // opaque black box, white bar and length
    BlackLine,      // a black bar alone, no box or length
    WhiteLine,      // a white bar alone
};
enum class Corner { BottomLeft, BottomRight, TopLeft, TopRight };
// What fills the picture where there's no slide (the view past its edges).
enum class Background {
    White,
    Dark,         // the canvas's dark gray, as in OpenScope
    Black,
    Transparent,  // PNG only (JPEG and BMP have no alpha)
};
// The background's color (transparent for Transparent).
QColor backgroundColor(Background b);
// Whether a file with this suffix keeps transparency (png).
bool keepsAlpha(const QString& suffix);
struct ScaleBar {
    BarStyle style = BarStyle::AsShown;
    double lengthUm = 0;  // 0: a "nice" length (autoLength)
    Corner corner = Corner::BottomLeft;
};

// A "nice" length (1, 2 or 5 x 10^k um) up to ~160 px at umPerPx.
double autoLength(double umPerPx);
// "500 µm", "2 mm".
QString lengthText(double um);

struct Request {
    QRectF slideRect;      // level-0 px, the slide's own axes
    QSize size;            // output px of slideRect before turning
    int rotation = 0;      // the view's, degrees clockwise (0, 90, 180, 270)
    bool annotations = true;
    bool scaleBar = false;
    ScaleBar bar;
    Background background = Background::White;
    // Output px per screen px (the display's device pixel ratio for the
    // view), so strokes, labels and the scale bar look as they do on screen.
    double uiScale = 1;
};

// The output's size once turned.
QSize turnedSize(const Request& r);

// The view's request: what a window of `logical` px shows, centered on
// (cx, cy) at `scale` logical px per level-0 px, turned `rotation`, at
// device pixel ratio `dpr`.
Request forView(QPointF center, double scale, QSizeF logical, int rotation, double dpr);

// The whole slide at 1/`downsample` of level 0.
Request forWholeSlide(QSizeF slideSize, double downsample, int rotation, double dpr);

// Whole-slide sizes to offer: 1/2^k of level 0 from the largest that fits
// kMaxPixels (and kMaxSide) down to about 512 px on the long side.
constexpr qint64 kMaxPixels = 200'000'000;
constexpr int kMaxSide = 32'000;
std::vector<double> wholeSlideDownsamples(QSizeF slideSize);

// Renders it. `progress(done, total)` runs on the calling thread between
// strips; `cancel` stops it (null image, no error). Thread-safe for the
// slide and the model (it takes the model's read lock while painting).
QImage render(const Slide& slide, const AnnotationModel* annotations, const Request& r, QString* error = nullptr,
              const std::atomic<bool>* cancel = nullptr, const std::function<void(int, int)>& progress = {});

// The output's µm per px (0 when the slide doesn't say).
double umPerPx(const Slide& slide, const Request& r);

// A scale bar in a corner of `area` (painter px, `umPerPx` each).
// False (and nothing drawn) when it wouldn't fit.
bool paintScaleBar(QPainter& g, double umPerPx, QSizeF area, const ScaleBar& bar = {});
// Whether a bar of `lengthUm` fits a picture `widthPx` wide at umPerPx
// (painter px), with its margins.
bool barFits(double lengthUm, double umPerPx, double widthPx);

// Writes it; the format comes from the suffix (png, jpg/jpeg, bmp).
bool save(const QImage& image, const QString& path, int jpegQuality, QString* error);

// "<folder>/<slide stem>_snapshot_NNN.<suffix>", the first that doesn't exist.
QString defaultPath(const QString& folder, const QString& slidePath, const QString& suffix);

}  // namespace snapshot
