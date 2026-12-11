// Magic wand: the pixels that look like the clicked one, as polygons.
//
// Works on an RGBA image of the region on screen at the level being shown
// (the caller reads it), so the result's detail follows the zoom, as in
// QuPath. Color difference is CIE76 ΔE in CIELAB (sRGB, D65): about 2.3 is a
// just-noticeable difference.
#pragma once

#include <QImage>
#include <QPoint>

#include <cstdint>
#include <vector>

#include "Geometry.h"

namespace wand {

struct Params {
    double tolerance = 15;  // ΔE: how different a pixel may be from the sample
    int sample = 3;         // the sample is the mean of a sample x sample square (1 = the pixel)
    bool contiguous = true; // only pixels connected to the click (4-connected); else all alike in view
};

// sRGB (0-255) to CIELAB.
void toLab(uint8_t r, uint8_t g, uint8_t b, float* L, float* a, float* bb);

// The selected pixels (1) of `img` (RGBA8888 or RGB32) for a click at
// `seed`; `count` (optional) gets how many. Empty if the seed is outside.
std::vector<uint8_t> select(const QImage& img, QPoint seed, const Params& p, int* count = nullptr);

// The outline of a mask (w x h, row-major, nonzero = in), on pixel edges, in
// the mask's pixel coordinates: polygons with holes, built straight from the
// traced rings (no polygon clipping, which is very slow on thousands of
// pixel-step rings). Diagonal-only neighbors stay apart (4-connectivity).
// Holes and pieces smaller than `minArea` px are dropped. `smooth` > 0
// simplifies each ring (Douglas-Peucker, that many px), which also turns
// pixel steps into slopes; rings simplified apart may then touch, so
// normalize the result before using it as a shape (areaedit::apply does).
geom::MultiPolygon outline(const std::vector<uint8_t>& mask, int w, int h, double minArea = 0, double smooth = 0);

}  // namespace wand
