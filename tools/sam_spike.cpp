// MobileSAM spike: how fast and how good is click-to-outline on real slides?
//
// Not part of the app. Built only with -DOPENSCOPE_SAM_SPIKE=ON. Uses the
// app's Slide reader, ONNX Runtime (CPU build the app ships) and
// wand::outline, so the timings are the ones a tool in the app would see.
//
//   sam_spike <models dir> <slide> <cx> <cy> <field> <out.png> [threads] [x,y[,label] ...]
//
// cx, cy: field center in level-0 px; field: field width (and height) in
// level-0 px, the way a view at some zoom would show it. The field is read
// from the level whose pixels come closest to 1024 across, then scaled so
// the longest side is 1024 (SAM's input). Each click is a field fraction
// (0..1) "x,y" or "x,y,0" for a background point; each click is decoded on
// its own (one-click prompts), except clicks joined with '+', which go
// together in one prompt. With no clicks only the field image is written.
//
// Output: <out.png> with every mask's outline drawn, and one line of
// timings per step on stdout.

#include "Geometry.h"
#include "Slide.h"
#include "Wand.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QPainterPath>

#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

constexpr int kSide = 1024;
constexpr int kLow = 256;

struct Click {
    QPointF p;  // field fraction
    float label = 1;
};

Ort::Session load(Ort::Env& env, const QString& path, int threads) {
    Ort::SessionOptions o;
    o.SetIntraOpNumThreads(threads);
    o.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
    return Ort::Session(env, reinterpret_cast<const wchar_t*>(path.utf16()), o);
}

double ms(QElapsedTimer& t) {
    const double v = t.nsecsElapsed() / 1e6;
    t.restart();
    return v;
}

}  // namespace

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    const QStringList a = app.arguments();
    if (a.size() < 7) {
        std::fprintf(stderr, "usage: sam_spike <models> <slide> <cx> <cy> <field> <out.png> [threads] [clicks...]\n");
        return 2;
    }
    const QString models = a[1], slidePath = a[2], outPath = a[6];
    const double cx = a[3].toDouble(), cy = a[4].toDouble(), field = a[5].toDouble();
    const int threads = a.size() > 7 ? a[7].toInt() : 4;
    std::vector<std::vector<Click>> prompts;
    for (int i = 8; i < a.size(); ++i) {
        std::vector<Click> pr;
        for (const QString& part : a[i].split('+')) {
            const QStringList v = part.split(',');
            Click c;
            c.p = QPointF(v.value(0).toDouble(), v.value(1).toDouble());
            if (v.size() > 2) c.label = v[2].toFloat();
            pr.push_back(c);
        }
        prompts.push_back(pr);
    }

    QElapsedTimer t;
    t.start();
    QString err;
    auto slide = Slide::open(slidePath, &err);
    if (!slide) {
        std::fprintf(stderr, "open: %s\n", qPrintable(err));
        return 1;
    }
    std::printf("slide     %.0f x %.0f px, %.4f um/px\n", slide->size().width(), slide->size().height(), slide->mppX());
    // The level whose pixels across the field come closest to (not under) 1024.
    int level = 0;
    for (int l = 0; l < slide->levels().size(); ++l)
        if (field / slide->levels()[l].downsample >= kSide) level = l;
    const double ds = slide->levels()[level].downsample;
    const QRect rect(int((cx - field / 2) / ds), int((cy - field / 2) / ds), int(field / ds), int(field / ds));
    QImage region = slide->readRegion(level, rect, &err);
    if (region.isNull()) {
        std::fprintf(stderr, "read: %s\n", qPrintable(err));
        return 1;
    }
    region = region.convertToFormat(QImage::Format_RGB32);
    std::printf("read      %7.1f ms  level %d (ds %.2f), %dx%d px\n", ms(t), level, ds, region.width(), region.height());

    // SAM input: longest side 1024, normalized, zero-padded bottom/right.
    const double scale = double(kSide) / std::max(region.width(), region.height());
    const int rw = std::lround(region.width() * scale), rh = std::lround(region.height() * scale);
    const QImage resized = region.scaled(rw, rh, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    std::vector<float> input(3 * kSide * kSide, 0.f);
    const float mean[3] = {123.675f, 116.28f, 103.53f}, sd[3] = {58.395f, 57.12f, 57.375f};
    for (int y = 0; y < rh; ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(resized.constScanLine(y));
        for (int x = 0; x < rw; ++x) {
            const int px[3] = {qRed(row[x]), qGreen(row[x]), qBlue(row[x])};
            for (int c = 0; c < 3; ++c) input[(c * kSide + y) * kSide + x] = (px[c] - mean[c]) / sd[c];
        }
    }
    std::printf("prepare   %7.1f ms\n", ms(t));

    Ort::Env env(ORT_LOGGING_LEVEL_ERROR, "sam-spike");
    env.DisableTelemetryEvents();
    Ort::Session enc = load(env, models + "/mobilesam_encoder.onnx", threads);
    Ort::Session dec = load(env, models + "/mobilesam_decoder.onnx", threads);
    std::printf("load      %7.1f ms  (%d threads)\n", ms(t), threads);

    const Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    const int64_t inShape[4] = {1, 3, kSide, kSide};
    Ort::Value inT = Ort::Value::CreateTensor<float>(mem, input.data(), input.size(), inShape, 4);
    const char* encIn[] = {"image"};
    const char* encOut[] = {"image_embeddings"};
    std::vector<Ort::Value> emb = enc.Run(Ort::RunOptions{nullptr}, encIn, &inT, 1, encOut, 1);
    std::printf("encode    %7.1f ms\n", ms(t));

    const int w = region.width(), h = region.height();
    // Logits of candidate k to the field's pixels: bilinear from the 256
    // grid (which covers the padded 1024 square), > 0 = in.
    auto toMask = [&](const float* low) {
        std::vector<uint8_t> mask(size_t(w) * h);
        const double f = scale * kLow / kSide;
        for (int y = 0; y < h; ++y) {
            const double ly = std::clamp((y + 0.5) * f - 0.5, 0.0, double(kLow - 1));
            const int y0 = int(ly), y1 = std::min(y0 + 1, kLow - 1);
            const float wy = float(ly - y0);
            for (int x = 0; x < w; ++x) {
                const double lx = std::clamp((x + 0.5) * f - 0.5, 0.0, double(kLow - 1));
                const int x0 = int(lx), x1 = std::min(x0 + 1, kLow - 1);
                const float wx = float(lx - x0);
                const float v = (1 - wy) * ((1 - wx) * low[y0 * kLow + x0] + wx * low[y0 * kLow + x1]) +
                                wy * ((1 - wx) * low[y1 * kLow + x0] + wx * low[y1 * kLow + x1]);
                mask[size_t(y) * w + x] = v > 0;
            }
        }
        return mask;
    };
    auto toPath = [](const geom::MultiPolygon& mp) {
        QPainterPath path;
        for (const geom::Polygon& poly : mp)
            for (const QPolygonF& ring : poly) {
                QPolygonF rr = ring;
                if (!rr.isClosed() && !rr.isEmpty()) rr << rr.first();
                path.addPolygon(rr);
            }
        return path;
    };
    // Candidate colors: 0 (several-point prompt) white, 1 cyan, 2 yellow, 3 magenta.
    const QColor colors[] = {QColor(255, 255, 255), QColor(0, 255, 255), QColor(255, 255, 0), QColor(255, 0, 255)};

    std::vector<float> noMask(kLow * kLow, 0.f), hasNo(1, 0.f);
    for (size_t pi = 0; pi < prompts.size(); ++pi) {
        const std::vector<Click>& pr = prompts[pi];
        // SAM's ONNX decoder wants a padding point (label -1) when no box.
        std::vector<float> coords, labels;
        for (const Click& c : pr) {
            coords.push_back(float(c.p.x() * w * scale));
            coords.push_back(float(c.p.y() * h * scale));
            labels.push_back(c.label);
        }
        coords.push_back(0);
        coords.push_back(0);
        labels.push_back(-1);
        const int64_t n = int64_t(labels.size());
        const int64_t cShape[3] = {1, n, 2}, lShape[2] = {1, n}, mShape[4] = {1, 1, kLow, kLow}, hShape[1] = {1};
        std::vector<Ort::Value> ins;
        ins.push_back(std::move(emb[0]));
        ins.push_back(Ort::Value::CreateTensor<float>(mem, coords.data(), coords.size(), cShape, 3));
        ins.push_back(Ort::Value::CreateTensor<float>(mem, labels.data(), labels.size(), lShape, 2));
        ins.push_back(Ort::Value::CreateTensor<float>(mem, noMask.data(), noMask.size(), mShape, 4));
        ins.push_back(Ort::Value::CreateTensor<float>(mem, hasNo.data(), hasNo.size(), hShape, 1));
        const char* dIn[] = {"image_embeddings", "point_coords", "point_labels", "mask_input", "has_mask_input"};
        const char* dOut[] = {"low_res_masks", "iou_predictions"};
        t.restart();
        std::vector<Ort::Value> r = dec.Run(Ort::RunOptions{nullptr}, dIn, ins.data(), ins.size(), dOut, 2);
        const double tDec = ms(t);
        emb[0] = std::move(ins[0]);

        // SAM's rule: one point -> best of the three multimask outputs;
        // several points -> the single-mask output (index 0).
        const float* iou = r[1].GetTensorData<float>();
        int best = 0;
        if (pr.size() == 1) {
            best = 1;
            for (int k = 2; k <= 3; ++k)
                if (iou[k] > iou[best]) best = k;
        }
        const float* lowAll = r[0].GetTensorData<float>();
        t.restart();
        const std::vector<uint8_t> mask = toMask(lowAll + size_t(best) * kLow * kLow);
        const double tUp = ms(t);
        const geom::MultiPolygon mp = wand::outline(mask, w, h, 16, 1.0);
        const double tOut = ms(t);
        size_t verts = 0, area = 0;
        for (const geom::Polygon& poly : mp)
            for (const QPolygonF& ring : poly) verts += ring.size();
        for (uint8_t m : mask) area += m;
        std::printf("click %zu   decode %5.1f ms, upscale %5.1f ms, outline %5.1f ms; picks %d, iou 1-3 %.3f %.3f %.3f; %.1f%% of field, %zu pieces, %zu vertices\n",
                    pi + 1, tDec, tUp, tOut, best, iou[1], iou[2], iou[3], 100.0 * area / (double(w) * h), mp.size(), verts);

        QImage out = region.copy();
        QPainter p(&out);
        p.setRenderHint(QPainter::Antialiasing);
        const double lw = std::max(2.0, w / 500.0);
        std::vector<int> ks = pr.size() == 1 ? std::vector<int>{3, 2, 1} : std::vector<int>{0};
        for (int k : ks) {
            const geom::MultiPolygon kp = k == best ? mp : wand::outline(toMask(lowAll + size_t(k) * kLow * kLow), w, h, 16, 1.0);
            const QPainterPath path = toPath(kp);
            if (k == best) {
                QColor fill = colors[k];
                fill.setAlpha(45);
                p.fillPath(path, fill);
            }
            p.setPen(QPen(Qt::black, (k == best ? 3.0 : 1.6) * lw + 2));
            p.drawPath(path);
            p.setPen(QPen(colors[k], (k == best ? 3.0 : 1.6) * lw));
            p.drawPath(path);
        }
        for (const Click& c : pr) {
            const QPointF q(c.p.x() * w, c.p.y() * h);
            const double sz = std::max(6.0, w / 150.0);
            p.setPen(QPen(Qt::black, sz / 2));
            p.setBrush(c.label > 0 ? QColor(0, 200, 0) : QColor(Qt::red));
            p.drawEllipse(q, sz, sz);
        }
        p.end();
        QString path = outPath;
        path.insert(path.lastIndexOf('.'), QStringLiteral("_%1").arg(pi + 1));
        out.save(path);
    }
    if (prompts.empty()) region.save(outPath);
    return 0;
}
