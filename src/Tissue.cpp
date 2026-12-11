#include "Tissue.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <thread>

#include "Slide.h"
#include "Wand.h"

namespace tissue {

namespace {

int threadCount() { return std::clamp(int(std::thread::hardware_concurrency()), 1, 16); }

// Runs f(y0, y1) over bands of rows on several threads.
template <typename F>
void parallelRows(int h, F f) {
    const int n = threadCount();
    if (n == 1 || h < 64) {
        f(0, h);
        return;
    }
    std::vector<std::thread> pool;
    for (int i = 0; i < n; ++i) pool.emplace_back(f, h * i / n, h * (i + 1) / n);
    for (std::thread& t : pool) t.join();
}

// Grows the set pixels of `m` by a (2r+1)-px square (dilation).
std::vector<uint8_t> dilate(const std::vector<uint8_t>& m, int w, int h, int r) {
    std::vector<uint8_t> rows(m.size()), out(m.size());
    std::vector<int> sum;
    for (int y = 0; y < h; ++y) {  // along rows, by running sums
        sum.assign(size_t(w) + 1, 0);
        const uint8_t* in = &m[size_t(y) * w];
        for (int x = 0; x < w; ++x) sum[size_t(x) + 1] = sum[size_t(x)] + (in[x] ? 1 : 0);
        for (int x = 0; x < w; ++x)
            rows[size_t(y) * w + x] = sum[size_t(std::min(w, x + r + 1))] - sum[size_t(std::max(0, x - r))] > 0;
    }
    for (int x = 0; x < w; ++x) {  // then down columns
        sum.assign(size_t(h) + 1, 0);
        for (int y = 0; y < h; ++y) sum[size_t(y) + 1] = sum[size_t(y)] + rows[size_t(y) * w + x];
        for (int y = 0; y < h; ++y)
            out[size_t(y) * w + x] = sum[size_t(std::min(h, y + r + 1))] - sum[size_t(std::max(0, y - r))] > 0;
    }
    return out;
}

std::vector<uint8_t> inverted(const std::vector<uint8_t>& m) {
    std::vector<uint8_t> out(m.size());
    for (size_t i = 0; i < m.size(); ++i) out[i] = m[i] ? 0 : 1;
    return out;
}

// Sets to `fill` every 4-connected region of pixels equal to `value` that is
// smaller than `minSize` px (and, with `interiorOnly`, doesn't touch the
// image's edge: a hole rather than the glass around the tissue).
void dropSmall(std::vector<uint8_t>& m, int w, int h, uint8_t value, int minSize, bool interiorOnly) {
    if (minSize <= 1) return;
    std::vector<uint8_t> seen(m.size(), 0);
    std::vector<int> stack, region;
    for (int start = 0; start < w * h; ++start) {
        if (m[size_t(start)] != value || seen[size_t(start)]) continue;
        region.clear();
        bool edge = false;
        seen[size_t(start)] = 1;
        stack.push_back(start);
        while (!stack.empty()) {
            const int i = stack.back();
            stack.pop_back();
            region.push_back(i);
            const int x = i % w, y = i / w;
            if (x == 0 || y == 0 || x == w - 1 || y == h - 1) edge = true;
            const int nb[4] = {x > 0 ? i - 1 : -1, x + 1 < w ? i + 1 : -1, y > 0 ? i - w : -1, y + 1 < h ? i + w : -1};
            for (int j : nb)
                if (j >= 0 && m[size_t(j)] == value && !seen[size_t(j)]) {
                    seen[size_t(j)] = 1;
                    stack.push_back(j);
                }
        }
        if (int(region.size()) < minSize && !(interiorOnly && edge))
            for (int i : region) m[size_t(i)] = value ? 0 : 1;
    }
}

}  // namespace

QImage slideImage(const Slide& s, int longSide, const std::atomic<bool>* cancel) {
    const QVector<LevelInfo>& levels = s.levels();
    if (levels.isEmpty()) return {};
    int level = 0;
    for (int i = int(levels.size()) - 1; i >= 0; --i)
        if (std::max(levels[i].width, levels[i].height) >= longSide) {
            level = i;
            break;
        }
    const LevelInfo& l = levels[level];
    QImage img(l.width, l.height, QImage::Format_RGBA8888);
    if (img.isNull()) return {};
    img.fill(Qt::white);
    // Tiles don't overlap in the level's grid, so threads copy into
    // disjoint parts of the image.
    std::atomic<int> next{0};
    const int tiles = l.gridW * l.gridH;
    auto work = [&] {
        for (int t; (t = next++) < tiles;) {
            if (cancel && *cancel) return;
            const int tx = t % l.gridW, ty = t / l.gridW;
            QImage tile = s.decodeTile(level, tx, ty);
            if (tile.isNull()) continue;
            if (tile.format() != QImage::Format_RGBA8888) tile = tile.convertToFormat(QImage::Format_RGBA8888);
            const int x0 = tx * l.tileW, y0 = ty * l.tileH;
            const int cw = std::min(tile.width(), l.width - x0), ch = std::min(tile.height(), l.height - y0);
            for (int y = 0; y < ch; ++y) std::memcpy(img.scanLine(y0 + y) + size_t(x0) * 4, tile.constScanLine(y), size_t(cw) * 4);
        }
    };
    {
        std::vector<std::thread> pool;
        for (int i = 0; i < threadCount(); ++i) pool.emplace_back(work);
        for (std::thread& t : pool) t.join();
    }
    if (cancel && *cancel) return {};
    if (std::max(img.width(), img.height()) > longSide)
        img = img.scaled(longSide, longSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return img;
}

Scores score(const QImage& src) {
    const QImage img = src.format() == QImage::Format_RGBA8888 ? src : src.convertToFormat(QImage::Format_RGBA8888);
    Scores sc;
    sc.w = img.width();
    sc.h = img.height();
    const size_t n = size_t(sc.w) * sc.h;
    if (!n) return sc;
    std::vector<std::array<float, 3>> lab(n);
    std::vector<uint8_t> fill(n, 0);  // pure white or black: outside the scanned area
    parallelRows(sc.h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const uchar* row = img.constScanLine(y);
            for (int x = 0; x < sc.w; ++x) {
                const uchar* p = row + 4 * x;
                const size_t i = size_t(y) * sc.w + x;
                wand::toLab(p[0], p[1], p[2], &lab[i][0], &lab[i][1], &lab[i][2]);
                fill[i] = (p[0] == 255 && p[1] == 255 && p[2] == 255) || (p[0] == 0 && p[1] == 0 && p[2] == 0);
            }
        }
    });

    // The glass: the commonest lightness among the bright pixels (by half an
    // L unit), averaged over the pixels near it.
    constexpr int kBins = 200;
    std::array<int, kBins + 1> hist{};
    for (size_t i = 0; i < n; ++i)
        if (!fill[i] && lab[i][0] >= 50) ++hist[size_t(std::clamp(int(lab[i][0] * 2), 0, kBins))];
    const int peak = int(std::max_element(hist.begin(), hist.end()) - hist.begin());
    if (hist[size_t(peak)] > 0) {
        const float L = peak / 2.0f;
        double sl = 0, sa = 0, sb = 0;
        long long cnt = 0;
        for (size_t i = 0; i < n; ++i)
            if (!fill[i] && std::abs(lab[i][0] - L) <= 1.0f) {
                sl += lab[i][0];
                sa += lab[i][1];
                sb += lab[i][2];
                ++cnt;
            }
        sc.glassL = float(sl / cnt);
        sc.glassA = float(sa / cnt);
        sc.glassB = float(sb / cnt);
    }

    sc.de.resize(n);
    for (size_t i = 0; i < n; ++i) {
        if (fill[i]) {
            sc.de[i] = 0;  // counts as glass
            continue;
        }
        // Tissue absorbs light: only darker than the glass counts, so brighter
        // glass (an unscanned margin, uneven lighting) isn't tissue.
        const float dl = std::max(0.0f, sc.glassL - lab[i][0]), da = lab[i][1] - sc.glassA, db = lab[i][2] - sc.glassB;
        sc.de[i] = std::sqrt(dl * dl + da * da + db * db);
    }

    // The automatic threshold: where the glass's peak in the histogram of
    // scores ends (the triangle method: the bin farthest below the line from
    // the peak to the end of the tail). Splitting the histogram in two
    // (Otsu) doesn't work here: on a slide with plenty of tissue it splits
    // strong stain from pale, and the septa that show where fat is fall on
    // the glass's side.
    constexpr int kBinsPerDe = 4, kDeBins = 100 * kBinsPerDe;  // 0-100 ΔE
    std::vector<double> dh(kDeBins, 0);
    double total = 0;
    for (size_t i = 0; i < n; ++i)
        if (!fill[i]) {
            dh[size_t(std::clamp(int(sc.de[i] * kBinsPerDe), 0, kDeBins - 1))] += 1;
            total += 1;
        }
    if (total > 0) {
        const int peak = int(std::max_element(dh.begin(), dh.end()) - dh.begin());
        // The tail's end: the 99.5th percentile, so a few outliers (pen,
        // dust) don't stretch the line.
        int end = kDeBins - 1;
        for (double above = 0; end > peak; --end) {
            above += dh[size_t(end)];
            if (above > total * 0.005) break;
        }
        int best = peak;
        double bestBelow = 0;
        for (int b = peak + 1; b < end; ++b) {
            const double t = double(b - peak) / (end - peak);
            const double line = dh[size_t(peak)] + t * (dh[size_t(end)] - dh[size_t(peak)]);
            // Vertical gap, scaled to the perpendicular distance's ranking
            // (the same for every bin, so the gap alone ranks them).
            const double below = line - dh[size_t(b)];
            if (below > bestBelow) {
                bestBelow = below;
                best = b;
            }
        }
        sc.autoThreshold = std::clamp((best + 1.0) / kBinsPerDe, 2.0, 30.0);
    }
    return sc;
}

std::vector<uint8_t> mask(const Scores& sc, const Params& p) {
    const int w = sc.w, h = sc.h;
    std::vector<uint8_t> m(size_t(w) * h);
    const float t = float(p.threshold > 0 ? p.threshold : sc.autoThreshold);
    for (size_t i = 0; i < m.size(); ++i) m[i] = sc.de[i] > t;
    if (p.closeRadius > 0 && w > 0 && h > 0) {  // closing: grow, then shrink back
        m = dilate(m, w, h, p.closeRadius);
        m = inverted(dilate(inverted(m), w, h, p.closeRadius));
    }
    dropSmall(m, w, h, 1, p.minPiece, false);
    dropSmall(m, w, h, 0, p.fillAllHoles ? w * h + 1 : p.minHole, true);
    return m;
}

geom::MultiPolygon outline(const std::vector<uint8_t>& m, int w, int h, QSizeF slideSize, bool background) {
    // Smoothed to about a picture pixel, as the wand's outlines are.
    geom::MultiPolygon mp = wand::outline(background ? inverted(m) : m, w, h, 0, 0.75);
    const double sx = slideSize.width() / w, sy = slideSize.height() / h;
    for (geom::Polygon& poly : mp)
        for (QPolygonF& ring : poly)
            for (QPointF& q : ring) q = QPointF(q.x() * sx, q.y() * sy);
    return mp;
}

}  // namespace tissue
