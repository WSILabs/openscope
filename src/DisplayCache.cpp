#include "DisplayCache.h"

#include <algorithm>
#include <cmath>

#include "Geometry.h"
#include "clipper2/clipper.h"

// Clipper2 directly, not wsiannotations' clipToRect: blocks are cut while
// drawing, and clipToRect (a general intersection on 1/256 px doubles, so it
// normalizes each polygon) took 27-37x as long as RectClip on the
// displayCache test's shape (36 ms against 1 ms per 1024 px block). Here each
// simplified ring is cut on its own, on 1/16 px integers, and filled even-odd.
namespace C = Clipper2Lib;

namespace {
constexpr double kUnits = 16;     // display copies in 1/16 level-0 px
constexpr size_t kKeepOctaves = 3;  // per shape
constexpr double kBlockPx = 1024;   // a block's side in logical px at its octave's scale

QPolygonF toPoly(const C::Path64& p) {
    QPolygonF out;
    out.reserve(qsizetype(p.size()));
    for (const C::Point64& q : p) out.append(QPointF(double(q.x) / kUnits, double(q.y) / kUnits));
    return out;
}
}  // namespace

struct DisplayCache::Lod {
    int octave = 0;
    double block = 0;  // block side, level-0 px
    C::Paths64 rings;  // simplified, implicitly closed (fill)
    C::Paths64 loops;  // the same, first point repeated (border lines)
    std::vector<C::Rect64> bounds;  // of each ring
    unsigned long long used = 0;
    std::mutex mu;
    std::unordered_map<qint64, std::shared_ptr<const Block>> blocks;

    std::shared_ptr<const Block> blockAt(int bx, int by) {
        const qint64 key = (qint64(bx) << 32) ^ qint64(quint32(by));
        {
            std::lock_guard<std::mutex> g(mu);
            if (auto it = blocks.find(key); it != blocks.end()) return it->second;
        }
        // Built outside the lock; two threads may race to build the same
        // block, and the first one in wins.
        const C::Rect64 r(std::llround(bx * block * kUnits), std::llround(by * block * kUnits),
                          std::llround((bx + 1) * block * kUnits), std::llround((by + 1) * block * kUnits));
        C::Paths64 fillIn, lineIn;
        for (size_t i = 0; i < rings.size(); ++i)
            if (r.Intersects(bounds[i])) {
                fillIn.push_back(rings[i]);
                lineIn.push_back(loops[i]);
            }
        auto b = std::make_shared<Block>();
        if (!fillIn.empty()) {
            for (const C::Path64& p : C::RectClip(r, fillIn))
                if (p.size() >= 3) b->fill.push_back(toPoly(p));
            for (const C::Path64& p : C::RectClipLines(r, lineIn))
                if (p.size() >= 2) b->lines.push_back(toPoly(p));
        }
        std::lock_guard<std::mutex> g(mu);
        return blocks.emplace(key, std::move(b)).first->second;
    }
};

bool DisplayCache::wants(const Feature& f) {
    if (!enabled || f.kind() != Feature::Kind::Area) return false;
    qsizetype n = 0;
    for (const auto& part : f.parts)
        for (const QPolygonF& ring : part) {
            n += ring.size();
            if (n > kMinVertices) return true;
        }
    return false;
}

std::shared_ptr<DisplayCache::Lod> DisplayCache::lod(FeatureId id, const Feature& f, int octave) {
    {
        std::lock_guard<std::mutex> g(m_mu);
        for (const auto& l : m_lods[id])
            if (l->octave == octave) {
                l->used = ++m_clock;
                return l;
            }
    }
    // Simplified to a quarter of a screen pixel at twice the octave's scale
    // (its most zoomed-in end); rings smaller than half a pixel are left out.
    const double scale = std::ldexp(1.0, octave);
    const double tol = 0.25 / scale, tiny = 0.5 / scale;
    auto l = std::make_shared<Lod>();
    l->octave = octave;
    l->block = kBlockPx / scale;
    for (const auto& part : f.parts)
        for (const QPolygonF& ring : part) {
            const QRectF rb = ring.boundingRect();
            if (rb.width() < tiny && rb.height() < tiny) continue;
            const QPolygonF s = geom::simplifyRing(ring, tol);
            if (s.size() < 3) continue;
            C::Path64 p;
            p.reserve(size_t(s.size()) + 1);
            for (const QPointF& q : s) p.emplace_back(std::llround(q.x() * kUnits), std::llround(q.y() * kUnits));
            l->bounds.push_back(C::GetBounds(p));
            l->rings.push_back(p);
            p.push_back(p.front());
            l->loops.push_back(std::move(p));
        }
    std::lock_guard<std::mutex> g(m_mu);
    auto& list = m_lods[id];
    for (const auto& other : list)  // built meanwhile by another thread
        if (other->octave == octave) return other;
    l->used = ++m_clock;
    list.push_back(l);
    if (list.size() > kKeepOctaves) {
        auto oldest = std::min_element(list.begin(), list.end(), [](const auto& a, const auto& b) { return a->used < b->used; });
        list.erase(oldest);
    }
    return l;
}

std::vector<std::shared_ptr<const DisplayCache::Block>> DisplayCache::blocks(FeatureId id, const Feature& f, double scale, const QRectF& rect) {
    std::vector<std::shared_ptr<const Block>> out;
    if (scale <= 0) return out;
    const int octave = int(std::floor(std::log2(scale)));
    const std::shared_ptr<Lod> l = lod(id, f, octave);
    const QRectF r = rect.intersected(f.bounds.adjusted(-1, -1, 1, 1));
    if (r.isEmpty()) return out;
    const int x0 = int(std::floor(r.left() / l->block)), x1 = int(std::floor(r.right() / l->block));
    const int y0 = int(std::floor(r.top() / l->block)), y1 = int(std::floor(r.bottom() / l->block));
    for (int by = y0; by <= y1; ++by)
        for (int bx = x0; bx <= x1; ++bx) out.push_back(l->blockAt(bx, by));
    return out;
}

void DisplayCache::drop(FeatureId id) {
    std::lock_guard<std::mutex> g(m_mu);
    m_lods.erase(id);
}

void DisplayCache::clear() {
    std::lock_guard<std::mutex> g(m_mu);
    m_lods.clear();
}
