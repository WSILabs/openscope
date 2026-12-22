#include "LabelOrientation.h"

#include <QFile>
#include <QPainter>

#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <mutex>
#include <vector>

namespace labelorientation {

namespace {

constexpr int kSide = 224;

struct Model {
    Ort::Env env{ORT_LOGGING_LEVEL_ERROR, "openscope-label"};
    std::unique_ptr<Ort::Session> session;
    std::string input, output;
};

// Loaded once, on first use; null if the model or the runtime can't load.
Model* model() {
    static std::once_flag once;
    // Never destroyed: ONNX Runtime's own statics may go first at exit, and
    // destroying an Ort::Env after them aborts on macOS ("mutex lock failed").
    static std::unique_ptr<Model>& m = *new std::unique_ptr<Model>;
    std::call_once(once, [] {
        try {
            QFile f(QStringLiteral(":/models/doc_ori.onnx"));
            if (!f.open(QIODevice::ReadOnly)) return;
            const QByteArray bytes = f.readAll();
            auto mm = std::make_unique<Model>();
            // Official builds can send usage telemetry on Windows; never.
            mm->env.DisableTelemetryEvents();
            Ort::SessionOptions opts;
            opts.SetIntraOpNumThreads(2);
            opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
            mm->session = std::make_unique<Ort::Session>(mm->env, bytes.constData(), size_t(bytes.size()), opts);
            Ort::AllocatorWithDefaultOptions alloc;
            mm->input = mm->session->GetInputNameAllocated(0, alloc).get();
            mm->output = mm->session->GetOutputNameAllocated(0, alloc).get();
            m = std::move(mm);
        } catch (const Ort::Exception&) {
            m.reset();
        }
    });
    return m.get();
}

// The label fitted into kSide x kSide, centered, padded with its median
// color, as normalized CHW floats (ImageNet mean and std).
std::vector<float> prepare(const QImage& label) {
    QImage src = label.convertToFormat(QImage::Format_RGB32);
    const QImage fitted = src.scaled(kSide, kSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    // Median of each channel, for the padding.
    std::array<std::vector<int>, 3> ch;
    for (int y = 0; y < fitted.height(); ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(fitted.constScanLine(y));
        for (int x = 0; x < fitted.width(); ++x) {
            ch[0].push_back(qRed(row[x]));
            ch[1].push_back(qGreen(row[x]));
            ch[2].push_back(qBlue(row[x]));
        }
    }
    int med[3] = {255, 255, 255};
    for (int c = 0; c < 3; ++c)
        if (!ch[c].empty()) {
            std::nth_element(ch[c].begin(), ch[c].begin() + ch[c].size() / 2, ch[c].end());
            med[c] = ch[c][ch[c].size() / 2];
        }
    QImage canvas(kSide, kSide, QImage::Format_RGB32);
    canvas.fill(qRgb(med[0], med[1], med[2]));
    {
        QPainter p(&canvas);
        p.drawImage((kSide - fitted.width()) / 2, (kSide - fitted.height()) / 2, fitted);
    }
    static constexpr float kMean[3] = {0.485f, 0.456f, 0.406f}, kStd[3] = {0.229f, 0.224f, 0.225f};
    std::vector<float> out(size_t(3) * kSide * kSide);
    for (int y = 0; y < kSide; ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(canvas.constScanLine(y));
        for (int x = 0; x < kSide; ++x) {
            const int v[3] = {qRed(row[x]), qGreen(row[x]), qBlue(row[x])};
            for (int c = 0; c < 3; ++c)
                out[(size_t(c) * kSide + y) * kSide + x] = (v[c] / 255.0f - kMean[c]) / kStd[c];
        }
    }
    return out;
}

}  // namespace

namespace {

// The model's four class probabilities for one image (normalized).
std::array<float, 4> classify(Model* m, const QImage& img) {
    std::vector<float> data = prepare(img);
    const std::array<int64_t, 4> shape{1, 3, kSide, kSide};
    const Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    Ort::Value in = Ort::Value::CreateTensor<float>(mem, data.data(), data.size(), shape.data(), shape.size());
    const char* inName = m->input.c_str();
    const char* outName = m->output.c_str();
    std::vector<Ort::Value> out = m->session->Run(Ort::RunOptions{nullptr}, &inName, &in, 1, &outName, 1);
    const float* p = out[0].GetTensorData<float>();
    float sum = 0;
    for (int i = 0; i < 4; ++i) sum += p[i];
    std::array<float, 4> r{};
    for (int i = 0; i < 4; ++i) r[i] = sum > 0 ? p[i] / sum : 0.f;
    return r;
}

}  // namespace

Result detect(const QImage& label) {
    Model* m = model();
    if (!m || label.isNull()) return {};
    try {
        // Class c: the text is turned c quarter turns clockwise. The label is
        // classified in all four turns and the answers lined up and averaged:
        // one pass can flip on a label that is mostly barcode, depending on
        // how it was shrunk; the average can't depend on how it was stored.
        std::array<float, 4> p{};
        for (int k = 0; k < 4; ++k) {
            const QImage turned = k ? label.transformed(QTransform().rotate(90 * k)) : label;
            const std::array<float, 4> q = classify(m, turned);  // turned k more: class c reads as c + k
            for (int c = 0; c < 4; ++c) p[c] += q[(c + k) % 4] / 4;
        }
        const int best = int(std::max_element(p.begin(), p.end()) - p.begin());
        static constexpr int kUndo[4] = {0, 270, 180, 90};
        return {kUndo[best], p[best]};
    } catch (const Ort::Exception&) {
        return {};
    }
}

}  // namespace labelorientation
