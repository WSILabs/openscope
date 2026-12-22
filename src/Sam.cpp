#include "Sam.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>

#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <cmath>

#include "AppPaths.h"
#include "Slide.h"
#include "Wand.h"

namespace sam {

namespace {

const char* const kEncoderFile = "mobilesam_encoder.onnx";
const char* const kDecoderFile = "mobilesam_decoder.onnx";

struct Models {
    Ort::Env env{ORT_LOGGING_LEVEL_ERROR, "openscope-sam"};
    std::unique_ptr<Ort::Session> encoder, decoder;
};

Ort::Session openSession(Ort::Env& env, const QString& path, int threads) {
    Ort::SessionOptions o;
    o.SetIntraOpNumThreads(threads);
    o.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
#ifdef _WIN32
    return Ort::Session(env, reinterpret_cast<const wchar_t*>(path.utf16()), o);
#else
    return Ort::Session(env, path.toLocal8Bit().constData(), o);
#endif
}

// Loaded once, on first use (about 0.7 s); null (and `error` set) if not.
Models* models(QString* error) {
    static std::once_flag once;
    // Never destroyed: ONNX Runtime's own statics may go first at exit, and
    // destroying an Ort::Env after them aborts on macOS ("mutex lock failed").
    static std::unique_ptr<Models>& m = *new std::unique_ptr<Models>;
    static QString loadError;
    std::call_once(once, [] {
        if (!available()) {
            loadError = QCoreApplication::translate("sam", "The smart outline models aren't installed (%1)").arg(QDir::toNativeSeparators(modelDir()));
            return;
        }
        try {
            auto mm = std::make_unique<Models>();
            // Official builds can send usage telemetry on Windows; never.
            mm->env.DisableTelemetryEvents();
            // The encoder was fastest on 8 threads of a 16-thread CPU; more
            // made it slower. The decoder's gain stops at about 4.
            const int hw = int(std::max(1u, std::thread::hardware_concurrency()));
            const QDir dir(modelDir());
            mm->encoder = std::make_unique<Ort::Session>(openSession(mm->env, dir.filePath(kEncoderFile), std::clamp(hw / 2, 1, 8)));
            mm->decoder = std::make_unique<Ort::Session>(openSession(mm->env, dir.filePath(kDecoderFile), std::clamp(hw / 4, 1, 4)));
            m = std::move(mm);
        } catch (const Ort::Exception& e) {
            loadError = QString::fromUtf8(e.what());
        }
    });
    if (!m && error) *error = loadError;
    return m.get();
}

}  // namespace

QString modelDir() {
    return QDir(apppaths::resourceDir()).filePath(QStringLiteral("models"));
}

bool available() {
    const QDir dir(modelDir());
    return QFileInfo::exists(dir.filePath(kEncoderFile)) && QFileInfo::exists(dir.filePath(kDecoderFile));
}

std::vector<uint8_t> mask(const Candidates& c, int k, int w, int h) {
    std::vector<uint8_t> out(size_t(w) * h);
    if (c.logits.size() < size_t(k + 1) * kLow * kLow) return out;
    const float* low = c.logits.data() + size_t(k) * kLow * kLow;
    constexpr double f = double(kLow) / kSide;  // grid cells per image px
    std::vector<int> x0(w), x1(w);
    std::vector<float> wx(w);
    for (int x = 0; x < w; ++x) {
        const double lx = std::clamp((x + 0.5) * f - 0.5, 0.0, double(kLow - 1));
        x0[x] = int(lx);
        x1[x] = std::min(x0[x] + 1, kLow - 1);
        wx[x] = float(lx - x0[x]);
    }
    for (int y = 0; y < h; ++y) {
        const double ly = std::clamp((y + 0.5) * f - 0.5, 0.0, double(kLow - 1));
        const int y0 = int(ly), y1 = std::min(y0 + 1, kLow - 1);
        const float wy = float(ly - y0);
        const float* r0 = low + size_t(y0) * kLow;
        const float* r1 = low + size_t(y1) * kLow;
        uint8_t* o = out.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x) {
            const float a = r0[x0[x]] + wx[x] * (r0[x1[x]] - r0[x0[x]]);
            const float b = r1[x0[x]] + wx[x] * (r1[x1[x]] - r1[x0[x]]);
            o[x] = a + wy * (b - a) > 0;
        }
    }
    return out;
}

std::vector<int> rank(const Candidates& c, int w, int h) {
    if (c.logits.size() < size_t(4) * kLow * kLow || w <= 0 || h <= 0) return {};
    // The grid cells over the image (the rest is padding).
    const int gw = std::clamp(int(std::ceil(w * double(kLow) / kSide)), 1, kLow);
    const int gh = std::clamp(int(std::ceil(h * double(kLow) / kSide)), 1, kLow);
    struct Cand {
        int k;
        bool big;
        std::vector<uint8_t> cells;
    };
    std::vector<Cand> cands;
    for (int k = 1; k <= 3; ++k) {
        const float* low = c.logits.data() + size_t(k) * kLow * kLow;
        Cand cd{k, false, std::vector<uint8_t>(size_t(gw) * gh)};
        size_t n = 0;
        bool top = false, bottom = false, left = false, right = false;
        for (int y = 0; y < gh; ++y)
            for (int x = 0; x < gw; ++x) {
                if (low[size_t(y) * kLow + x] <= 0) continue;
                cd.cells[size_t(y) * gw + x] = 1;
                ++n;
                top |= y == 0;
                bottom |= y == gh - 1;
                left |= x == 0;
                right |= x == gw - 1;
            }
        if (n == 0) continue;
        const int sides = int(top) + int(bottom) + int(left) + int(right);
        cd.big = n > size_t(gw) * gh / 2 || sides >= 3;
        cands.push_back(std::move(cd));
    }
    std::stable_sort(cands.begin(), cands.end(), [&](const Cand& a, const Cand& b) {
        if (a.big != b.big) return !a.big;
        return c.iou[a.k] > c.iou[b.k];
    });
    std::vector<int> order;
    std::vector<const Cand*> kept;
    for (const Cand& cd : cands) {
        bool same = false;
        for (const Cand* o : kept) {
            size_t inter = 0, uni = 0;
            for (size_t i = 0; i < cd.cells.size(); ++i) {
                inter += cd.cells[i] & o->cells[i];
                uni += cd.cells[i] | o->cells[i];
            }
            if (uni && inter >= 0.9 * uni) same = true;
        }
        if (same) continue;
        kept.push_back(&cd);
        order.push_back(cd.k);
    }
    return order;
}

// ---- Engine -----------------------------------------------------------------

struct Engine::Run {
    Ort::RunOptions options;
};

Engine::Engine(QObject* parent) : QObject(parent) {
    m_thread = std::thread([this] { work(); });
}

Engine::~Engine() {
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_stop = true;
        if (m_run) m_run->options.SetTerminate();
    }
    m_cv.notify_all();
    m_thread.join();
}

void Engine::setField(quint64 key, const Slide* slide, int level, QRect rect) {
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_wanted = key;
        m_fieldJob = FieldJob{key, slide, level, rect};
        m_click.reset();
        m_hover.reset();
        if (m_run) m_run->options.SetTerminate();
    }
    m_cv.notify_all();
}

void Engine::clearField() {
    std::unique_lock<std::mutex> lk(m_mutex);
    m_wanted = 0;
    m_fieldJob.reset();
    m_click.reset();
    m_hover.reset();
    m_field.reset();
    if (m_run) m_run->options.SetTerminate();
    m_cv.wait(lk, [this] { return !m_reading; });
}

quint64 Engine::readyField() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_field ? m_field->key : 0;
}

void Engine::decode(quint64 key, int id, const std::vector<QPointF>& points, bool click, bool allOutlines) {
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (key == 0 || key != m_wanted || points.empty()) return;
        (click ? m_click : m_hover) = DecodeJob{key, id, points, allOutlines};
    }
    m_cv.notify_all();
}

void Engine::work() {
    std::unique_lock<std::mutex> lk(m_mutex);
    const auto ready = [this](const std::optional<DecodeJob>& j) { return j && m_field && j->key == m_field->key; };
    for (;;) {
        m_cv.wait(lk, [&] { return m_stop || m_fieldJob || ready(m_click) || ready(m_hover); });
        if (m_stop) return;
        if (m_fieldJob) {
            const FieldJob job = *m_fieldJob;
            m_fieldJob.reset();
            m_field.reset();
            m_reading = true;
            lk.unlock();
            encode(job);
            lk.lock();
            continue;
        }
        std::optional<DecodeJob>& slot = ready(m_click) ? m_click : m_hover;
        const DecodeJob job = *slot;
        slot.reset();
        lk.unlock();
        runDecode(job);
        lk.lock();
    }
}

void Engine::encode(const FieldJob& job) {
    QElapsedTimer clock;
    clock.start();
    QString err;
    QImage img = job.slide->readRegion(job.level, job.rect, &err);
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_reading = false;
    }
    m_cv.notify_all();
    const auto fail = [&](const QString& e) {
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (m_wanted != job.key) return;
            m_click.reset();
            m_hover.reset();
        }
        QMetaObject::invokeMethod(this, [this, key = job.key, e] { emit fieldFailed(key, e); }, Qt::QueuedConnection);
    };
    if (img.isNull()) return fail(err);

    // SAM's input: long side kSide, normalized, zero-padded bottom and right.
    auto field = std::make_shared<Field>();
    field->key = job.key;
    field->ds = job.slide->levels()[job.level].downsample;
    field->rect = job.rect;
    field->scale = double(kSide) / std::max(img.width(), img.height());
    field->w = std::clamp(int(std::lround(img.width() * field->scale)), 1, kSide);
    field->h = std::clamp(int(std::lround(img.height() * field->scale)), 1, kSide);
    const QImage resized = img.convertToFormat(QImage::Format_RGB32).scaled(field->w, field->h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    img = QImage();
    std::vector<float> input(size_t(3) * kSide * kSide, 0.f);
    static constexpr float kMean[3] = {123.675f, 116.28f, 103.53f}, kStd[3] = {58.395f, 57.12f, 57.375f};
    for (int y = 0; y < field->h; ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(resized.constScanLine(y));
        for (int x = 0; x < field->w; ++x) {
            const int px[3] = {qRed(row[x]), qGreen(row[x]), qBlue(row[x])};
            for (int c = 0; c < 3; ++c) input[(size_t(c) * kSide + y) * kSide + x] = (px[c] - kMean[c]) / kStd[c];
        }
    }

    Models* m = models(&err);
    if (!m) return fail(err);
    Run run;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (m_wanted != job.key || m_stop) return;
        m_run = &run;
    }
    bool ok = false;
    try {
        const Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const int64_t shape[4] = {1, 3, kSide, kSide};
        Ort::Value in = Ort::Value::CreateTensor<float>(mem, input.data(), input.size(), shape, 4);
        const char* inName = "image";
        const char* outName = "image_embeddings";
        std::vector<Ort::Value> out = m->encoder->Run(run.options, &inName, &in, 1, &outName, 1);
        const float* e = out[0].GetTensorData<float>();
        field->embedding.assign(e, e + out[0].GetTensorTypeAndShapeInfo().GetElementCount());
        ok = true;
    } catch (const Ort::Exception& e) {
        err = QString::fromUtf8(e.what());
    }
    bool current;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_run = nullptr;
        current = m_wanted == job.key && !m_stop;
        if (current && ok) m_field = field;
    }
    if (!current) return;  // cut short or replaced
    if (!ok) return fail(err);
    m_cv.notify_all();
    const double ms = clock.nsecsElapsed() / 1e6;
    QMetaObject::invokeMethod(this, [this, key = job.key, ms] { emit fieldReady(key, ms); }, Qt::QueuedConnection);
}

void Engine::runDecode(const DecodeJob& job) {
    QElapsedTimer clock;
    clock.start();
    std::shared_ptr<const Field> f;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        f = m_field;
    }
    Result r;
    r.field = job.key;
    r.id = job.id;
    Models* m = models(nullptr);
    if (f && f->key == job.key && m) {
        // In the encoded image's px: the points (label 1) and SAM's padding
        // point (label -1; there's no box).
        std::vector<float> coords, labels;
        for (const QPointF& p : job.points) {
            const QPointF q = (p / f->ds - QPointF(f->rect.topLeft())) * f->scale;
            coords.push_back(float(q.x()));
            coords.push_back(float(q.y()));
            labels.push_back(1);
        }
        coords.push_back(0);
        coords.push_back(0);
        labels.push_back(-1);
        const int64_t n = int64_t(labels.size());
        std::vector<float> noMask(size_t(kLow) * kLow, 0.f);
        float hasMask = 0;
        Candidates c;
        try {
            const Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
            const int64_t eShape[4] = {1, 256, 64, 64}, cShape[3] = {1, n, 2}, lShape[2] = {1, n}, mShape[4] = {1, 1, kLow, kLow}, hShape[1] = {1};
            Ort::Value ins[5] = {
                Ort::Value::CreateTensor<float>(mem, const_cast<float*>(f->embedding.data()), f->embedding.size(), eShape, 4),
                Ort::Value::CreateTensor<float>(mem, coords.data(), coords.size(), cShape, 3),
                Ort::Value::CreateTensor<float>(mem, labels.data(), labels.size(), lShape, 2),
                Ort::Value::CreateTensor<float>(mem, noMask.data(), noMask.size(), mShape, 4),
                Ort::Value::CreateTensor<float>(mem, &hasMask, 1, hShape, 1)};
            const char* inNames[] = {"image_embeddings", "point_coords", "point_labels", "mask_input", "has_mask_input"};
            const char* outNames[] = {"low_res_masks", "iou_predictions"};
            std::vector<Ort::Value> out = m->decoder->Run(Ort::RunOptions{nullptr}, inNames, ins, 5, outNames, 2);
            const float* low = out[0].GetTensorData<float>();
            c.logits.assign(low, low + size_t(4) * kLow * kLow);
            std::copy_n(out[1].GetTensorData<float>(), 4, c.iou);
            r.ok = true;
        } catch (const Ort::Exception&) {
            r.ok = false;
        }
        if (r.ok) {
            // Several points: the single-mask output, as SAM uses for them.
            std::vector<int> order;
            if (job.points.size() > 1) {
                if (std::any_of(c.logits.begin(), c.logits.begin() + size_t(kLow) * kLow, [](float v) { return v > 0; })) order = {0};
            } else {
                order = rank(c, f->w, f->h);
            }
            r.count = int(order.size());
            for (size_t i = 0; i < order.size() && (job.all || i == 0); ++i) {
                // Specks and pinholes under a grid cell (4 x 4 image px) are
                // noise; the outline is smoothed by about an image px.
                geom::MultiPolygon mp = wand::outline(mask(c, order[i], f->w, f->h), f->w, f->h, 16, 1.0);
                for (geom::Polygon& poly : mp)
                    for (QPolygonF& ring : poly)
                        for (QPointF& pt : ring) pt = (pt / f->scale + QPointF(f->rect.topLeft())) * f->ds;
                r.outlines.push_back(std::move(mp));
            }
        }
    }
    r.ms = clock.nsecsElapsed() / 1e6;
    QMetaObject::invokeMethod(this, [this, r = std::move(r)] { emit decoded(r); }, Qt::QueuedConnection);
}

}  // namespace sam
