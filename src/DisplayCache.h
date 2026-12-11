// DisplayCache: what the annotation tile painters draw for big area shapes.
//
// Painting a shape draws all of it into every 256-px annotation tile it
// touches, so a shape with hundreds of thousands of vertices (a wand pick of
// the glass, a tissue outline, an imported vendor annotation) costs seconds
// per tile. For area shapes past kMinVertices, this keeps, per zoom octave:
//   - a display copy, each ring simplified (Douglas-Peucker) to a quarter
//     of a screen pixel at the octave's scale (rings too small to see are
//     left out), and
//   - that copy cut into blocks of about four tiles, each block's fill
//     (clipped exactly to the block, so blocks never overlap) and border
//     (as open lines, so cut edges aren't stroked), built when a tile first
//     needs them.
// A tile then draws only the pieces of the blocks it meets. The stored shape
// is untouched: measurements, edits and exports use it.
//
// Entries are made by the painter threads (thread-safe) and dropped by the
// model whenever a shape changes or goes (under its write lock).
#pragma once

#include <QPolygonF>
#include <QRectF>

#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "Annotations.h"

class DisplayCache {
public:
    static constexpr int kMinVertices = 2000;
    // Off: every shape is drawn whole, as before (tests compare the two).
    static inline std::atomic<bool> enabled{true};

    struct Block {
        std::vector<QPolygonF> fill;   // closed rings, level-0 px; fill even-odd
        std::vector<QPolygonF> lines;  // the border's pieces, open, level-0 px
    };

    // Area shapes big enough to draw from the cache.
    static bool wants(const Feature& f);
    // The blocks of the shape's display copy at `scale` (logical px per
    // level-0 px) that meet `rect` (level-0 px).
    std::vector<std::shared_ptr<const Block>> blocks(FeatureId id, const Feature& f, double scale, const QRectF& rect);
    void drop(FeatureId id);
    void clear();

    struct Lod;  // one octave's display copy (DisplayCache.cpp)

private:
    std::shared_ptr<Lod> lod(FeatureId id, const Feature& f, int octave);
    std::mutex m_mu;
    std::unordered_map<FeatureId, std::vector<std::shared_ptr<Lod>>> m_lods;
    unsigned long long m_clock = 0;  // for keeping the octaves used last
};
