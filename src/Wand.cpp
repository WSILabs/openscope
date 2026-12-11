#include "Wand.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <thread>

namespace wand {

namespace {
// sRGB transfer function undone, per 8-bit value.
const std::array<float, 256>& linearLut() {
    static const std::array<float, 256> lut = [] {
        std::array<float, 256> t{};
        for (int i = 0; i < 256; ++i) {
            const double c = i / 255.0;
            t[i] = float(c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4));
        }
        return t;
    }();
    return lut;
}

float labFExact(float t) {
    constexpr float d = 6.0f / 29.0f;
    return t > d * d * d ? std::cbrt(t) : t / (3 * d * d) + 4.0f / 29.0f;
}

// labFExact by table, linearly interpolated (error far below 0.01 ΔE): the
// cube root is most of the conversion's cost.
float labF(float t) {
    constexpr int kN = 8192;
    constexpr float kMax = 1.1f;  // X/Xn and Z/Zn reach a little over 1
    static const std::array<float, kN + 1> lut = [] {
        std::array<float, kN + 1> a{};
        for (int i = 0; i <= kN; ++i) a[i] = labFExact(kMax * float(i) / kN);
        return a;
    }();
    if (t <= 0) return labFExact(t);
    const float x = t * (kN / kMax);
    const int i = int(x);
    if (i >= kN) return labFExact(t);
    const float f = x - float(i);
    return lut[i] + f * (lut[i + 1] - lut[i]);
}

struct Lab {
    float L, a, b;
};

float dist2(const Lab& x, const Lab& y) {
    const float dl = x.L - y.L, da = x.a - y.a, db = x.b - y.b;
    return dl * dl + da * da + db * db;
}

// Runs f(y0, y1) over bands of rows on several threads.
template <typename F>
void parallelRows(int h, size_t work, F f) {
    const int n = std::clamp(int(std::thread::hardware_concurrency()), 1, 16);
    if (n == 1 || work < 65536) {
        f(0, h);
        return;
    }
    std::vector<std::thread> pool;
    for (int i = 0; i < n; ++i) pool.emplace_back(f, h * i / n, h * (i + 1) / n);
    for (std::thread& t : pool) t.join();
}

// The image as Lab, one per pixel.
std::vector<Lab> labImage(const QImage& src) {
    const QImage img = src.format() == QImage::Format_RGBA8888 ? src : src.convertToFormat(QImage::Format_RGBA8888);
    const int w = img.width(), h = img.height();
    std::vector<Lab> out(size_t(w) * h);
    parallelRows(h, out.size(), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const uchar* row = img.constScanLine(y);
            for (int x = 0; x < w; ++x) {
                Lab& o = out[size_t(y) * w + x];
                toLab(row[4 * x], row[4 * x + 1], row[4 * x + 2], &o.L, &o.a, &o.b);
            }
        }
    });
    return out;
}

double signedArea(const QPolygonF& ring) {  // positive: clockwise on screen (y down)
    double s = 0;
    for (qsizetype i = 0, n = ring.size(); i < n; ++i) {
        const QPointF& a = ring[i];
        const QPointF& b = ring[(i + 1) % n];
        s += a.x() * b.y() - b.x() * a.y();
    }
    return s / 2;
}

double segDist2(QPointF p, QPointF a, QPointF b) {
    const QPointF d = b - a;
    const double len2 = d.x() * d.x() + d.y() * d.y();
    double t = len2 > 0 ? ((p - a).x() * d.x() + (p - a).y() * d.y()) / len2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    const QPointF q = a + t * d - p;
    return q.x() * q.x() + q.y() * q.y();
}

// Douglas-Peucker on pts[i0..i1] (an open run), marking kept points.
void dpRun(const QPolygonF& pts, int i0, int i1, double tol2, std::vector<char>& keep) {
    std::vector<std::pair<int, int>> stack{{i0, i1}};
    while (!stack.empty()) {
        const auto [a, b] = stack.back();
        stack.pop_back();
        if (b - a < 2) continue;
        double best = -1;
        int at = -1;
        for (int i = a + 1; i < b; ++i) {
            const double d = segDist2(pts[i], pts[a], pts[b]);
            if (d > best) {
                best = d;
                at = i;
            }
        }
        if (best > tol2) {
            keep[at] = 1;
            stack.push_back({a, at});
            stack.push_back({at, b});
        }
    }
}

// A closed ring (no repeated closing point) simplified by Douglas-Peucker:
// split at the first point and the point farthest from it. Returns the
// ring unchanged if simplifying would leave fewer than 3 points.
QPolygonF simplifyRing(const QPolygonF& ring, double tol) {
    const int n = int(ring.size());
    if (tol <= 0 || n < 5) return ring;
    int far = 0;
    double best = -1;
    for (int i = 1; i < n; ++i) {
        const QPointF d = ring[i] - ring[0];
        const double d2 = d.x() * d.x() + d.y() * d.y();
        if (d2 > best) {
            best = d2;
            far = i;
        }
    }
    QPolygonF pts = ring;
    pts.append(ring[0]);  // index n is the start again
    std::vector<char> keep(size_t(n) + 1, 0);
    keep[0] = keep[size_t(far)] = keep[size_t(n)] = 1;
    dpRun(pts, 0, far, tol * tol, keep);
    dpRun(pts, far, n, tol * tol, keep);
    QPolygonF out;
    for (int i = 0; i < n; ++i)
        if (keep[size_t(i)]) out.append(pts[i]);
    return out.size() >= 3 ? out : ring;
}
}  // namespace

void toLab(uint8_t r, uint8_t g, uint8_t b, float* L, float* a, float* bb) {
    const auto& lin = linearLut();
    const float R = lin[r], G = lin[g], B = lin[b];
    // linear sRGB -> XYZ (D65), normalized by the white point
    const float X = (0.4124564f * R + 0.3575761f * G + 0.1804375f * B) / 0.95047f;
    const float Y = 0.2126729f * R + 0.7151522f * G + 0.0721750f * B;
    const float Z = (0.0193339f * R + 0.1191920f * G + 0.9503041f * B) / 1.08883f;
    const float fx = labF(X), fy = labF(Y), fz = labF(Z);
    *L = 116 * fy - 16;
    *a = 500 * (fx - fy);
    *bb = 200 * (fy - fz);
}

std::vector<uint8_t> select(const QImage& img, QPoint seed, const Params& p, int* count) {
    const int w = img.width(), h = img.height();
    if (count) *count = 0;
    if (seed.x() < 0 || seed.y() < 0 || seed.x() >= w || seed.y() >= h) return {};
    const std::vector<Lab> lab = labImage(img);

    // The sample: the mean of a square around the seed.
    const int r = std::max(0, p.sample / 2);
    Lab ref{0, 0, 0};
    int n = 0;
    for (int y = std::max(0, seed.y() - r); y <= std::min(h - 1, seed.y() + r); ++y)
        for (int x = std::max(0, seed.x() - r); x <= std::min(w - 1, seed.x() + r); ++x) {
            const Lab& c = lab[size_t(y) * w + x];
            ref.L += c.L;
            ref.a += c.a;
            ref.b += c.b;
            ++n;
        }
    ref.L /= n;
    ref.a /= n;
    ref.b /= n;
    const float tol2 = float(p.tolerance * p.tolerance);

    std::vector<uint8_t> mask(size_t(w) * h, 0);
    int selected = 0;
    if (!p.contiguous) {
        for (size_t i = 0; i < lab.size(); ++i)
            if (dist2(lab[i], ref) <= tol2) {
                mask[i] = 1;
                ++selected;
            }
    } else {
        // Flood fill, 4-connected. 2 marks "seen but not alike".
        std::vector<int> stack;
        auto visit = [&](int x, int y) {
            const size_t i = size_t(y) * w + x;
            if (mask[i]) return;
            if (dist2(lab[i], ref) <= tol2) {
                mask[i] = 1;
                ++selected;
                stack.push_back(int(i));
            } else {
                mask[i] = 2;
            }
        };
        visit(seed.x(), seed.y());
        if (!selected) {  // the sample's mean may sit far from a noisy seed pixel
            mask[size_t(seed.y()) * w + seed.x()] = 1;
            selected = 1;
            stack.push_back(seed.y() * w + seed.x());
        }
        while (!stack.empty()) {
            const int i = stack.back();
            stack.pop_back();
            const int x = i % w, y = i / w;
            if (x > 0) visit(x - 1, y);
            if (x + 1 < w) visit(x + 1, y);
            if (y > 0) visit(x, y - 1);
            if (y + 1 < h) visit(x, y + 1);
        }
        for (uint8_t& m : mask)
            if (m == 2) m = 0;
    }
    if (count) *count = selected;
    return mask;
}

geom::MultiPolygon outline(const std::vector<uint8_t>& mask, int w, int h, double minArea, double smooth) {
    if (w <= 0 || h <= 0 || mask.size() < size_t(w) * h) return {};
    auto in = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && mask[size_t(y) * w + x]; };

    // Connected pieces (4-connected), so each ring can be given to its piece.
    std::vector<int> label(size_t(w) * h, -1);
    int pieces = 0;
    {
        std::vector<int> stack;
        for (int start = 0; start < w * h; ++start) {
            if (!mask[size_t(start)] || label[size_t(start)] >= 0) continue;
            label[size_t(start)] = pieces;
            stack.push_back(start);
            while (!stack.empty()) {
                const int i = stack.back();
                stack.pop_back();
                const int x = i % w, y = i / w;
                const int nb[4][2] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
                for (const auto& q : nb)
                    if (in(q[0], q[1]) && label[size_t(q[1]) * w + q[0]] < 0) {
                        label[size_t(q[1]) * w + q[0]] = pieces;
                        stack.push_back(q[1] * w + q[0]);
                    }
            }
            ++pieces;
        }
    }
    if (!pieces) return {};

    // Boundary edges between pixel corners, directed so the inside is on the
    // right (y down): a pixel's top edge runs east, right edge south, bottom
    // edge west, left edge north. A corner has at most two outgoing edges
    // (two when only diagonal pixels are inside: a saddle).
    const int vw = w + 1;
    const size_t nv = size_t(vw) * (h + 1);
    std::vector<int8_t> out1(nv, -1), out2(nv, -1);
    auto addEdge = [&](int vx, int vy, int dir) {
        const size_t v = size_t(vy) * vw + vx;
        (out1[v] < 0 ? out1[v] : out2[v]) = int8_t(dir);
    };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            if (!in(x, y)) continue;
            if (!in(x, y - 1)) addEdge(x, y, 0);          // top: east from the top-left corner
            if (!in(x + 1, y)) addEdge(x + 1, y, 1);      // right: south from the top-right
            if (!in(x, y + 1)) addEdge(x + 1, y + 1, 2);  // bottom: west from the bottom-right
            if (!in(x - 1, y)) addEdge(x, y + 1, 3);      // left: north from the bottom-left
        }
    static constexpr int dx[4] = {1, 0, -1, 0}, dy[4] = {0, 1, 0, -1};
    // The inside pixel on the right of an edge leaving corner (x, y) in `dir`.
    static constexpr int insideDx[4] = {0, -1, -1, 0}, insideDy[4] = {0, 0, -1, -1};
    auto take = [&](size_t v, int dir) {  // removes the outgoing edge `dir` at v
        if (out1[v] == dir) {
            out1[v] = out2[v];
            out2[v] = -1;
        } else {
            out2[v] = -1;
        }
    };

    // Each piece: its outer border (clockwise on screen) and its holes
    // (counterclockwise). Tracing turns right at saddles, around the pixel
    // being traced, so diagonal neighbors stay apart.
    struct Piece {
        std::vector<QPolygonF> outers, holes;
    };
    std::vector<Piece> byPiece(static_cast<size_t>(pieces));
    for (size_t start = 0; start < nv; ++start) {
        while (out1[start] >= 0) {
            QPolygonF ring;
            size_t v = start;
            int dir = out1[start];
            const int sx = int(v % vw), sy = int(v / vw);
            const int piece = label[size_t(sy + insideDy[dir]) * w + (sx + insideDx[dir])];
            int prev = -1;
            for (;;) {
                take(v, dir);
                if (dir != prev) ring.append(QPointF(double(v % vw), double(v / vw)));  // a corner
                prev = dir;
                v = size_t(int(v % vw) + dx[dir]) + size_t(int(v / vw) + dy[dir]) * vw;
                if (v == start) break;
                const int right = (dir + 1) % 4;
                if (out1[v] == right || out2[v] == right) dir = right;
                else if (out1[v] >= 0) dir = out1[v];
                else break;  // can't happen on a consistent edge set
            }
            if (ring.size() < 4) continue;  // a pixel ring has at least 4 corners
            const double a = signedArea(ring);
            if (std::abs(a) < minArea) continue;  // a speck or a pinhole
            (a > 0 ? byPiece[size_t(piece)].outers : byPiece[size_t(piece)].holes).push_back(std::move(ring));
        }
    }

    geom::MultiPolygon mp;
    auto close = [](QPolygonF r) {
        r.append(r.first());
        return r;
    };
    for (Piece& pc : byPiece) {
        if (pc.outers.empty()) continue;
        // One outer border per piece; the largest if a pinch split it.
        std::sort(pc.outers.begin(), pc.outers.end(), [](const QPolygonF& x, const QPolygonF& y) { return signedArea(x) > signedArea(y); });
        geom::Polygon poly{close(simplifyRing(pc.outers[0], smooth))};
        for (const QPolygonF& hole : pc.holes) poly.push_back(close(simplifyRing(hole, smooth)));
        mp.push_back(std::move(poly));
        for (size_t i = 1; i < pc.outers.size(); ++i) mp.push_back({close(simplifyRing(pc.outers[i], smooth))});
    }
    return mp;
}

}  // namespace wand
