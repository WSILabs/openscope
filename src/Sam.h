// Smart outline: click on an object and get its outline, from MobileSAM
// (Apache-2.0; Segment Anything with a small TinyViT image encoder), run with
// ONNX Runtime's CPU build.
//
// SAM works in two steps. The encoder turns a 1024 x 1024 picture into an
// embedding: about 0.9 s on an 8-core laptop CPU (Ryzen 7 5700U), once per
// view. The decoder turns the embedding and a click into three candidate
// masks with SAM's own quality guess for each: about 60 ms, so it can follow
// the pointer. The "field" is the region on screen, read at the level whose
// pixels come closest to 1024 across (not fewer), and scaled so its long side
// is 1024, as SAM's own preprocessing does. Instead of one click, several
// points can be given: SAM answers with the one object containing them all.
//
// The original SAM's bigger image encoders (ViT-B, ViT-H) were tried in the
// tool on the same slides: no better outlines, and 9 s and 46 s per view.
//
// The models are exported from the official MobileSAM weights by
// tools/sam_export.py (SAM's channel LayerNorm rewritten as 1x1 convolutions,
// the same math, 2-3x faster in ONNX Runtime; the decoder returns the
// 256 x 256 mask logits, upscaled here). They live in "models" beside the
// executable; without them the tool says so.
#pragma once

#include <QImage>
#include <QObject>
#include <QPointF>
#include <QRect>

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "Geometry.h"

class Slide;

namespace sam {

constexpr int kSide = 1024;  // the encoder's input (long side, zero-padded)
constexpr int kLow = 256;    // the decoder's mask grid over the padded square

// The folder the model files (mobilesam_encoder.onnx, mobilesam_decoder.onnx)
// are looked for in, and whether both are there.
QString modelDir();
bool available();

// One prompt's answer: four masks' logits (> 0 = in) on the kLow grid, and
// SAM's predicted IoU of each. 0 is the single-mask output (for prompts of
// several points), 1-3 the multimask candidates (for one click).
struct Candidates {
    std::vector<float> logits;  // 4 x kLow x kLow
    float iou[4] = {};
};

// Candidate k's mask for the encoded image, w x h (its long side kSide or
// less): bilinear from the kLow grid, as SAM upscales.
std::vector<uint8_t> mask(const Candidates& c, int k, int w, int h);

// The candidates to offer for a one-click prompt on a w x h image, best
// first. SAM's own pick (the highest predicted IoU) often takes the whole
// field or the whole tissue piece when a smaller object was clicked, so
// candidates covering more than half the field or touching three of its
// sides go last. Empty candidates are dropped, and so are ones nearly the
// same as one already listed.
std::vector<int> rank(const Candidates& c, int w, int h);

// Runs SAM on a worker thread. Use from the GUI thread.
class Engine : public QObject {
    Q_OBJECT
public:
    explicit Engine(QObject* parent = nullptr);
    ~Engine() override;  // cuts a running encode short and joins the worker

    // Reads `rect` (in `level`'s pixels) of `slide` and encodes it; replaces
    // a field still waiting, and cuts short one being encoded. `key` names
    // the field in the signals and in decode(). The slide must stay open
    // until clearField() returns.
    void setField(quint64 key, const Slide* slide, int level, QRect rect);
    // Drops the field and returns once the worker no longer reads the slide.
    void clearField();
    // The field whose embedding is ready (0: none).
    quint64 readyField() const;

    struct Result {
        quint64 field = 0;
        int id = 0;
        bool ok = false;
        // The candidates' outlines in level-0 px, in rank() order; only the
        // first unless all were asked for.
        std::vector<geom::MultiPolygon> outlines;
        int count = 0;  // how many candidates rank() kept
        double ms = 0;  // decode and outline time
    };
    // Decodes points (level-0 px) in the object on field `key`, once its
    // embedding is ready: one point gets rank()'s candidates, several SAM's
    // single answer. A newer request with the same `click` replaces one
    // still waiting (hover previews keep only the latest; a click waits for
    // its field). Answered by decoded(), unless the field changes first.
    void decode(quint64 key, int id, const std::vector<QPointF>& points, bool click, bool allOutlines);

signals:
    void fieldReady(quint64 key, double ms);
    void fieldFailed(quint64 key, const QString& error);
    void decoded(const sam::Engine::Result& r);

private:
    struct FieldJob {
        quint64 key = 0;
        const Slide* slide = nullptr;
        int level = 0;
        QRect rect;
    };
    struct DecodeJob {
        quint64 key = 0;
        int id = 0;
        std::vector<QPointF> points;
        bool all = false;
    };
    struct Field {
        quint64 key = 0;
        double ds = 1;     // level-0 px per level px
        QRect rect;        // level px
        double scale = 1;  // image px per level px
        int w = 0, h = 0;  // the encoded image
        std::vector<float> embedding;
    };
    struct Run;  // the encoder run in progress (ONNX Runtime's run options)

    void work();
    void encode(const FieldJob& job);
    void runDecode(const DecodeJob& job);

    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    bool m_stop = false;
    std::optional<FieldJob> m_fieldJob;
    std::optional<DecodeJob> m_click, m_hover;
    bool m_reading = false;  // the worker is using a slide
    Run* m_run = nullptr;    // while encoding
    quint64 m_wanted = 0;    // the field asked for last (0: none)
    std::shared_ptr<const Field> m_field;
    std::thread m_thread;
};

}  // namespace sam

Q_DECLARE_METATYPE(sam::Engine::Result)
