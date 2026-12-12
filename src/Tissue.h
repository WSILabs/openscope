// Tissue finder: the tissue on a slide (or the glass around it) as polygons.
//
// Works on a small picture of the whole slide (about kLongSide px across),
// area-averaged from a picture kEdgeLongSide px across (the slide's smallest
// levels are compressed hard, and JPEG ringing around the tissue would
// otherwise score as tissue, block by block). The glass's color is estimated
// from the picture (the commonest bright color), each pixel is scored by how
// far its color is from the glass (CIE76 ΔE in CIELAB, as the magic wand
// measures, but counting lightness only when it's darker: tissue absorbs
// light), a pixel's score is capped at its neighborhood's (so lone pixels
// drop out), and pixels scoring over a threshold (by default, where the
// glass's own variation ends, at least 3 ΔE) are tissue.
// Gaps are bridged (closing), small specks dropped and holes filled. Then the
// border is found again on the larger picture (refine), so the outline
// follows the tissue to about one of its pixels (3-12 µm on most slides).
//
// Fat is the glass's color inside its cells; it's found by its septa, which
// score as tissue, with the cells then filled as holes. That needs the septa
// to show at the picture's resolution, and fat open to the glass at the
// tissue's edge can't be told from it.
#pragma once

#include <QImage>
#include <QSizeF>

#include <atomic>
#include <cstdint>
#include <vector>

#include "Geometry.h"

class Slide;

namespace tissue {

constexpr int kLongSide = 2048;      // standard detail
constexpr int kFineLongSide = 4096;  // fine detail: slower, keeps thinner septa
constexpr int kEdgeLongSide = 8192;  // the picture the border is refined on

// The whole slide, `longSide` px on its long side (less if the slide is
// smaller), area-averaged from the coarsest level at least that big (or a
// smaller one, when that level would be more than 3x bigger). Read a band of
// tiles at a time, tiles decoded in parallel, so memory is about the
// result's. RGBA8888, color-managed as the slide is. Null if `cancel` was
// set meanwhile or nothing could be read.
QImage slideImage(const Slide& s, int longSide = kLongSide, const std::atomic<bool>* cancel = nullptr);

// `img` shrunk by `factor` (each factor x factor block averaged; partial
// blocks at the right and bottom edges average what they have).
QImage shrink(const QImage& img, int factor);

struct Scores {
    int w = 0, h = 0;
    std::vector<float> de;  // per pixel: ΔE from the glass (darker or more colored), or less where smoothed
    float glassL = 100, glassA = 0, glassB = 0;  // the glass's color (Lab)
    double autoThreshold = 10;  // where the glass's peak in the scores ends
    // The larger picture's scores, for refine(): `scale` edge px per picture
    // px, ΔE x 4 (to 63.75), or less where smoothed. Empty without one.
    int scale = 1, ew = 0, eh = 0;
    std::vector<uint8_t> edgeDe;
};
// Scores every pixel of `picture` (RGBA8888 or RGB32) and, if given, of
// `edge`: the same slide `scale` times bigger (picture = shrink(edge, scale)).
Scores score(const QImage& picture, const QImage& edge = {}, int scale = 1);

struct Params {
    double threshold = 0;     // ΔE; 0 = Scores::autoThreshold
    int closeRadius = 1;      // px: gaps up to twice this wide are bridged first
    int minPiece = 0;         // px: tissue pieces smaller than this are dropped
    int minHole = 0;          // px: holes in tissue smaller than this are filled
    bool fillAllHoles = false;  // every hole: outer borders only
};
// The tissue mask (1 = tissue), sc.w x sc.h.
std::vector<uint8_t> mask(const Scores& sc, const Params& p);

// `mask` (from mask()) at the edge picture's size, sc.ew x sc.eh: within a
// few picture px of its border, tissue is what scores over the threshold on
// the edge picture (specks dropped); elsewhere it's as `mask` has it. Pieces
// and holes are then dropped and filled as mask() does. `mask` itself if
// there are no edge scores.
std::vector<uint8_t> refine(const Scores& sc, const std::vector<uint8_t>& mask, const Params& p);

// The outline of `mask` (or, with `background`, of what isn't tissue),
// scaled to level-0 px of a slide of `slideSize`; holes and pieces are what
// mask() left.
geom::MultiPolygon outline(const std::vector<uint8_t>& mask, int w, int h, QSizeF slideSize, bool background);

}  // namespace tissue
