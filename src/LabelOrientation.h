// Label orientation: which quarter turn makes a slide label's text lines
// horizontal and upright.
//
// A small learned classifier, PaddleOCR's PP-LCNet_x1_0_doc_ori (Apache-2.0),
// run with ONNX Runtime (MIT) on the CPU: the label is fitted into 224 x 224
// (padded with its median color) and classified as needing 0, 90, 180 or 270
// degrees, in each of its four turns, the four answers averaged: about 50 ms
// for a 384-px label. Against a hand-made gold standard of 32 labels from
// eight scanners, each in all four stored turns, it was right 124 times in
// 128. Every right answer had a confidence of 0.60 or more; the one wrong
// label (a hand-written single word, CMU-3) had 0.49 in every turn. So the
// floor is 0.55, below which the format's rule is used. Hand-written labels
// are the risk: both near the floor are hand-written.
//
// A single pass (12 ms) was less steady: a label that is mostly 2D barcode
// (Leica-4) flipped between upright and upside down depending on how it was
// shrunk, and at 192 px it was confidently wrong twice (115/124 right).
//
// Simple text-geometry heuristics (projection profiles, ascender/descender
// asymmetry) were tried first and got the text's axis wrong on 5 of the 31 and
// up/down wrong on 10, so they aren't used.
#pragma once

#include <QImage>

namespace labelorientation {

struct Result {
    int rotation = 0;       // degrees clockwise that make the text upright
    double confidence = 0;  // 0-1; 0 when it couldn't run
};

// Below this, use the format's rule instead (see the header comment).
constexpr double kMinConfidence = 0.55;

// The label size to read for detection: smaller copies make it less sure.
constexpr int kDetectSide = 384;

// Thread-safe; the first call loads the model (about 50 ms).
Result detect(const QImage& label);

}  // namespace labelorientation
