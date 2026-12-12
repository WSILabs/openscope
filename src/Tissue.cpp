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

constexpr double kMinAutoThreshold = 3;
constexpr int kRefineBand = 3;  // picture px each side of the border that refine() redoes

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

// ΔE from the glass, counting lightness only when darker: tissue absorbs
// light, so brighter glass (an unscanned margin, uneven lighting) isn't tissue.
inline float glassDistance(float L, float a, float b, float gL, float ga, float gb) {
    const float dl = std::max(0.0f, gL - L), da = a - ga, db = b - gb;
    return std::sqrt(dl * dl + da * da + db * db);
}

inline bool isFill(const uchar* p) {  // pure white or black: outside the scanned area
    return (p[0] == 255 && p[1] == 255 && p[2] == 255) || (p[0] == 0 && p[1] == 0 && p[2] == 0);
}

inline void put(float& out, float v) { out = v; }
inline void put(uint8_t& out, float v) { out = uint8_t(std::clamp(std::lround(v), 0L, 255L)); }

// Smooths `v` (w x h) with a separable binomial kernel `k` (odd length,
// weights summing to `norm`); edges repeat the border pixel. T is float, or
// uint8_t (rounded).
template <typename T>
void binomialBlur(std::vector<T>& v, int w, int h, const std::vector<int>& k, int norm) {
    const int r = int(k.size()) / 2;
    std::vector<T> tmp(v.size());
    parallelRows(h, [&](int y0, int y1) {  // along rows
        for (int y = y0; y < y1; ++y) {
            const T* in = &v[size_t(y) * w];
            T* out = &tmp[size_t(y) * w];
            for (int x = 0; x < w; ++x) {
                float sum = 0;
                for (int j = -r; j <= r; ++j) sum += float(k[size_t(j + r)]) * float(in[std::clamp(x + j, 0, w - 1)]);
                put(out[x], sum / norm);
            }
        }
    });
    parallelRows(h, [&](int y0, int y1) {  // then down columns, a row at a time
        std::vector<float> acc(size_t(w), 0.0f);
        for (int y = y0; y < y1; ++y) {
            std::fill(acc.begin(), acc.end(), 0.0f);
            for (int j = -r; j <= r; ++j) {
                const T* in = &tmp[size_t(std::clamp(y + j, 0, h - 1)) * w];
                const float kw = float(k[size_t(j + r)]);
                for (int x = 0; x < w; ++x) acc[size_t(x)] += kw * float(in[x]);
            }
            T* dst = &v[size_t(y) * w];
            for (int x = 0; x < w; ++x) put(dst[x], acc[size_t(x)] / norm);
        }
    });
}

// Each score becomes the lesser of itself and its smoothed value, so a pixel
// counts as tissue only if it and its neighborhood both score over the
// threshold: lone noisy pixels and the JPEG ringing left in the glass beside
// the tissue drop out, and (unlike smoothing alone) strong edges don't spread
// outward.
template <typename T>
void keepSmoothed(std::vector<T>& v, int w, int h, const std::vector<int>& k, int norm) {
    std::vector<T> smooth = v;
    binomialBlur(smooth, w, h, k, norm);
    for (size_t i = 0; i < v.size(); ++i) v[i] = std::min(v[i], smooth[i]);
}

}  // namespace

QImage slideImage(const Slide& s, int longSide, const std::atomic<bool>* cancel) {
    const QVector<LevelInfo>& levels = s.levels();
    if (levels.isEmpty() || longSide < 1) return {};
    auto longOf = [&](int i) { return std::max(levels[i].width, levels[i].height); };
    // The coarsest level at least longSide px (levels run finest first)...
    int level = 0;
    for (int i = int(levels.size()) - 1; i >= 0; --i)
        if (longOf(i) >= longSide) {
            level = i;
            break;
        }
    // ...unless it's far bigger and the next coarser one is nearly enough.
    if (longOf(level) > 3 * longSide && level + 1 < int(levels.size()) && longOf(level + 1) * 5 >= longSide * 3) ++level;
    const LevelInfo& l = levels[level];
    if (l.width < 1 || l.height < 1 || l.tileW < 1 || l.tileH < 1) return {};
    const double k = std::min(1.0, double(longSide) / std::max(l.width, l.height));
    const int ow = std::max(1, int(std::lround(l.width * k))), oh = std::max(1, int(std::lround(l.height * k)));
    QImage out(ow, oh, QImage::Format_RGBA8888);
    if (out.isNull()) return {};
    // Output pixel x covers level pixels [x0(x), x0(x + 1)).
    std::vector<int> xs(size_t(ow) + 1), ys(size_t(oh) + 1);
    for (int x = 0; x <= ow; ++x) xs[size_t(x)] = std::min(l.width, int(int64_t(x) * l.width / ow));
    for (int y = 0; y <= oh; ++y) ys[size_t(y)] = std::min(l.height, int(int64_t(y) * l.height / oh));

    // A band of whole tile rows at a time; output rows straddling the band's
    // end wait for the next band, whose buffer starts with the rows they need.
    std::vector<uint8_t> band;  // level rows [bandY0, bandY1), RGBA, unread = white
    int bandY0 = 0, nextOut = 0;
    for (int ty = 0; ty < l.gridH && nextOut < oh; ++ty) {
        const int rowY0 = ty * l.tileH, rowY1 = std::min(l.height, rowY0 + l.tileH);
        const int keepFrom = ys[size_t(nextOut)];  // rows still needed from the last band
        std::vector<uint8_t> buf(size_t(rowY1 - keepFrom) * l.width * 4, 255);
        if (keepFrom < rowY0)
            std::memcpy(buf.data(), band.data() + size_t(keepFrom - bandY0) * l.width * 4, size_t(rowY0 - keepFrom) * l.width * 4);
        band = std::move(buf);
        bandY0 = keepFrom;
        // Tiles in a row don't overlap, so threads copy into disjoint parts.
        std::atomic<int> next{0};
        auto work = [&] {
            for (int tx; (tx = next++) < l.gridW;) {
                if (cancel && *cancel) return;
                QImage tile = s.decodeTile(level, tx, ty);
                if (tile.isNull()) continue;
                if (tile.format() != QImage::Format_RGBA8888) tile = tile.convertToFormat(QImage::Format_RGBA8888);
                const int x0 = tx * l.tileW;
                const int cw = std::min(tile.width(), l.width - x0), ch = std::min(tile.height(), rowY1 - rowY0);
                for (int y = 0; y < ch; ++y)
                    std::memcpy(band.data() + (size_t(rowY0 - bandY0 + y) * l.width + x0) * 4, tile.constScanLine(y), size_t(cw) * 4);
            }
        };
        {
            std::vector<std::thread> pool;
            for (int i = 0; i < std::min(threadCount(), l.gridW); ++i) pool.emplace_back(work);
            for (std::thread& t : pool) t.join();
        }
        if (cancel && *cancel) return {};
        // The output rows whose level rows are all in hand.
        int last = nextOut;
        while (last < oh && (ys[size_t(last) + 1] <= rowY1 || ty == l.gridH - 1)) ++last;
        parallelRows(last - nextOut, [&](int r0, int r1) {
            for (int oy = nextOut + r0; oy < nextOut + r1; ++oy) {
                const int sy0 = ys[size_t(oy)], sy1 = std::max(sy0 + 1, ys[size_t(oy) + 1]);
                uchar* dst = out.scanLine(oy);
                for (int ox = 0; ox < ow; ++ox) {
                    const int sx0 = xs[size_t(ox)], sx1 = std::max(sx0 + 1, xs[size_t(ox) + 1]);
                    uint32_t sum[4] = {0, 0, 0, 0};
                    for (int sy = sy0; sy < std::min(sy1, rowY1); ++sy) {
                        const uint8_t* p = band.data() + (size_t(sy - bandY0) * l.width + sx0) * 4;
                        for (int sx = sx0; sx < std::min(sx1, l.width); ++sx, p += 4)
                            for (int c = 0; c < 4; ++c) sum[c] += p[c];
                    }
                    const uint32_t n = uint32_t(std::min(sy1, rowY1) - sy0) * uint32_t(std::min(sx1, l.width) - sx0);
                    for (int c = 0; c < 4; ++c) dst[ox * 4 + c] = uint8_t(n ? (sum[c] + n / 2) / n : 255);
                }
            }
        });
        nextOut = last;
    }
    return out;
}

QImage shrink(const QImage& src, int f) {
    if (f <= 1 || src.isNull()) return src.convertToFormat(QImage::Format_RGBA8888);
    const QImage img = src.format() == QImage::Format_RGBA8888 ? src : src.convertToFormat(QImage::Format_RGBA8888);
    const int w = (img.width() + f - 1) / f, h = (img.height() + f - 1) / f;
    QImage out(w, h, QImage::Format_RGBA8888);
    parallelRows(h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const int sy1 = std::min(img.height(), (y + 1) * f);
            for (int x = 0; x < w; ++x) {
                const int sx1 = std::min(img.width(), (x + 1) * f);
                uint32_t sum[4] = {0, 0, 0, 0};
                for (int sy = y * f; sy < sy1; ++sy) {
                    const uchar* p = img.constScanLine(sy) + size_t(x) * f * 4;
                    for (int sx = x * f; sx < sx1; ++sx, p += 4)
                        for (int c = 0; c < 4; ++c) sum[c] += p[c];
                }
                const uint32_t n = uint32_t(sy1 - y * f) * uint32_t(sx1 - x * f);
                for (int c = 0; c < 4; ++c) out.scanLine(y)[x * 4 + c] = uint8_t((sum[c] + n / 2) / n);
            }
        }
    });
    return out;
}

Scores score(const QImage& picture, const QImage& edgePicture, int scale) {
    const QImage img = picture.format() == QImage::Format_RGBA8888 ? picture : picture.convertToFormat(QImage::Format_RGBA8888);
    Scores sc;
    sc.w = img.width();
    sc.h = img.height();
    const size_t n = size_t(sc.w) * sc.h;
    if (!n) return sc;
    std::vector<std::array<float, 3>> lab(n);
    std::vector<uint8_t> fill(n, 0);
    parallelRows(sc.h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const uchar* row = img.constScanLine(y);
            for (int x = 0; x < sc.w; ++x) {
                const uchar* p = row + 4 * x;
                const size_t i = size_t(y) * sc.w + x;
                wand::toLab(p[0], p[1], p[2], &lab[i][0], &lab[i][1], &lab[i][2]);
                fill[i] = isFill(p);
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
    for (size_t i = 0; i < n; ++i)
        sc.de[i] = fill[i] ? 0 : glassDistance(lab[i][0], lab[i][1], lab[i][2], sc.glassL, sc.glassA, sc.glassB);
    keepSmoothed(sc.de, sc.w, sc.h, {1, 4, 6, 4, 1}, 16);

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
        const int top = int(std::max_element(dh.begin(), dh.end()) - dh.begin());
        // The tail's end: the 99.5th percentile, so a few outliers (pen,
        // dust) don't stretch the line.
        int end = kDeBins - 1;
        for (double above = 0; end > top; --end) {
            above += dh[size_t(end)];
            if (above > total * 0.005) break;
        }
        int best = top;
        double bestBelow = 0;
        for (int b = top + 1; b < end; ++b) {
            const double t = double(b - top) / (end - top);
            const double line = dh[size_t(top)] + t * (dh[size_t(end)] - dh[size_t(top)]);
            // Vertical gap, scaled to the perpendicular distance's ranking
            // (the same for every bin, so the gap alone ranks them).
            const double below = line - dh[size_t(b)];
            if (below > bestBelow) {
                bestBelow = below;
                best = b;
            }
        }
        // At least 3 ΔE: on clean glass the peak is so narrow that the
        // triangle lands near 1-2, where the faint haze and compression
        // noise around tissue (and dust) pass.
        sc.autoThreshold = std::clamp((best + 1.0) / kBinsPerDe, kMinAutoThreshold, 30.0);
    }

    // The edge picture's scores, against the same glass.
    if (scale > 1 && !edgePicture.isNull()) {
        const QImage e = edgePicture.format() == QImage::Format_RGBA8888 ? edgePicture : edgePicture.convertToFormat(QImage::Format_RGBA8888);
        sc.scale = scale;
        sc.ew = e.width();
        sc.eh = e.height();
        sc.edgeDe.resize(size_t(sc.ew) * sc.eh);
        parallelRows(sc.eh, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const uchar* row = e.constScanLine(y);
                uint8_t* out = &sc.edgeDe[size_t(y) * sc.ew];
                for (int x = 0; x < sc.ew; ++x) {
                    const uchar* p = row + 4 * x;
                    float L, a, b;
                    wand::toLab(p[0], p[1], p[2], &L, &a, &b);
                    const float d = isFill(p) ? 0 : glassDistance(L, a, b, sc.glassL, sc.glassA, sc.glassB);
                    out[x] = uint8_t(std::min(255L, std::lround(d * 4)));
                }
            }
        });
        keepSmoothed(sc.edgeDe, sc.ew, sc.eh, {1, 8, 28, 56, 70, 56, 28, 8, 1}, 256);  // sigma 2 edge px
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

std::vector<uint8_t> refine(const Scores& sc, const std::vector<uint8_t>& m, const Params& p) {
    const int w = sc.w, h = sc.h, f = sc.scale, W = sc.ew, H = sc.eh;
    if (f <= 1 || sc.edgeDe.empty() || m.size() != size_t(w) * h) return m;
    const double t = p.threshold > 0 ? p.threshold : sc.autoThreshold;
    const uint8_t t4 = uint8_t(std::clamp(std::lround(t * 4), 0L, 254L));
    // The band: picture px within kRefineBand of both tissue and glass.
    const std::vector<uint8_t> nearTissue = dilate(m, w, h, kRefineBand);
    const std::vector<uint8_t> nearGlass = dilate(inverted(m), w, h, kRefineBand);
    std::vector<uint8_t> fine(size_t(W) * H), inBand(size_t(W) * H);
    parallelRows(H, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const size_t crow = size_t(std::min(y / f, h - 1)) * w;
            for (int x = 0; x < W; ++x) {
                const size_t c = crow + size_t(std::min(x / f, w - 1)), i = size_t(y) * W + x;
                inBand[i] = nearTissue[c] && nearGlass[c];
                fine[i] = inBand[i] ? sc.edgeDe[i] > t4 : m[c];
            }
        }
    });
    // Specks in the band go (opening by a 3x3 square); elsewhere thin
    // septa the picture found stay.
    std::vector<uint8_t> eroded(fine.size(), 0);
    parallelRows(H, [&](int y0, int y1) {
        for (int y = std::max(1, y0); y < std::min(H - 1, y1); ++y)
            for (int x = 1; x < W - 1; ++x) {
                bool all = true;
                for (int dy = -1; dy <= 1 && all; ++dy) {
                    const uint8_t* r = &fine[size_t(y + dy) * W + x];
                    all = r[-1] && r[0] && r[1];
                }
                eroded[size_t(y) * W + x] = all;
            }
    });
    parallelRows(H, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y)
            for (int x = 0; x < W; ++x) {
                const size_t i = size_t(y) * W + x;
                if (!inBand[i] || !fine[i]) continue;
                bool any = false;
                for (int dy = std::max(-1, -y); dy <= std::min(1, H - 1 - y) && !any; ++dy)
                    for (int dx = std::max(-1, -x); dx <= std::min(1, W - 1 - x) && !any; ++dx)
                        any = eroded[i + ptrdiff_t(dy) * W + dx];
                fine[i] = any;
            }
    });
    // Pieces and holes lying wholly in the band are new: dropped or filled
    // by size, as mask() does. Those reaching outside it were judged there.
    const int f2 = f * f;
    std::vector<uint8_t> seen(fine.size(), 0);
    std::vector<size_t> stack, region;
    for (size_t start = 0; start < fine.size(); ++start) {
        if (!inBand[start] || seen[start]) continue;
        const uint8_t value = fine[start];
        region.clear();
        bool anchored = false;
        seen[start] = 1;
        stack.push_back(start);
        while (!stack.empty()) {
            const size_t i = stack.back();
            stack.pop_back();
            region.push_back(i);
            const int x = int(i % size_t(W)), y = int(i / size_t(W));
            if (x == 0 || y == 0 || x == W - 1 || y == H - 1) anchored = true;  // the slide's edge
            const size_t nb[4] = {x > 0 ? i - 1 : i, x + 1 < W ? i + 1 : i, y > 0 ? i - W : i, y + 1 < H ? i + W : i};
            for (size_t j : nb) {
                if (j == i || fine[j] != value) continue;
                if (!inBand[j]) {
                    anchored = true;
                    continue;
                }
                if (!seen[j]) {
                    seen[j] = 1;
                    stack.push_back(j);
                }
            }
        }
        if (anchored) continue;
        const bool drop = value ? int(region.size()) < p.minPiece * f2
                                : p.fillAllHoles || int(region.size()) < p.minHole * f2;
        if (drop)
            for (size_t i : region) fine[i] = value ? 0 : 1;
    }
    return fine;
}

geom::MultiPolygon outline(const std::vector<uint8_t>& m, int w, int h, QSizeF slideSize, bool background) {
    // Smoothed to about a picture pixel, as the wand's outlines are.
    geom::MultiPolygon mp = wand::outline(background ? inverted(m) : m, w, h, 0, 1.5);
    const double sx = slideSize.width() / w, sy = slideSize.height() / h;
    for (geom::Polygon& poly : mp)
        for (QPolygonF& ring : poly)
            for (QPointF& q : ring) q = QPointF(q.x() * sx, q.y() * sy);
    return mp;
}

}  // namespace tissue
