// Tissue finder: the tissue on a slide (or the glass around it) as polygons.
//
// Works on a small picture of the whole slide (about kLongSide px across). The
// glass's color is estimated from the picture (the commonest bright color),
// each pixel is scored by how far its color is from the glass (CIE76 ΔE in
// CIELAB, as the magic wand measures, but counting lightness only when it's
// darker: tissue absorbs light), and pixels scoring over a threshold
// (by default, where the glass's own variation ends) are tissue. Gaps are
// bridged (closing), small specks dropped and holes filled, and the mask is
// outlined on pixel edges (wand::outline).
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

// The whole slide from the coarsest level at least `longSide` px on its long
// side (or the finest level, when none is), tiles decoded in parallel, scaled
// down to `longSide` if it's bigger. RGBA8888, color-managed as the slide is.
// Null if `cancel` was set meanwhile or nothing could be read.
QImage slideImage(const Slide& s, int longSide = kLongSide, const std::atomic<bool>* cancel = nullptr);

struct Scores {
    int w = 0, h = 0;
    std::vector<float> de;  // per pixel: ΔE from the glass (darker or more colored)
    float glassL = 100, glassA = 0, glassB = 0;  // the glass's color (Lab)
    double autoThreshold = 10;  // where the glass's peak in the scores ends
};
// Scores every pixel of `img` (RGBA8888 or RGB32).
Scores score(const QImage& img);

struct Params {
    double threshold = 0;     // ΔE; 0 = Scores::autoThreshold
    int closeRadius = 1;      // px: gaps up to twice this wide are bridged first
    int minPiece = 0;         // px: tissue pieces smaller than this are dropped
    int minHole = 0;          // px: holes in tissue smaller than this are filled
    bool fillAllHoles = false;  // every hole: outer borders only
};
// The tissue mask (1 = tissue), sc.w x sc.h.
std::vector<uint8_t> mask(const Scores& sc, const Params& p);

// The outline of `mask` (or, with `background`, of what isn't tissue),
// scaled to level-0 px of a slide of `slideSize`; holes and pieces are what
// mask() left.
geom::MultiPolygon outline(const std::vector<uint8_t>& mask, int w, int h, QSizeF slideSize, bool background);

}  // namespace tissue
