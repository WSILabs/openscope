"""Makes smart outline's models (src/Sam.h; also used by tools/sam_spike.cpp)
from MobileSAM's official repo ChaoningZhang/MobileSAM
commit f706ad9, weights/mobile_sam.pt sha256 6dbb9052...6c2f (Apache-2.0).

Export MobileSAM with SAM's channel LayerNorm (LayerNorm2d) written with 1x1
convolutions for the channel mean and variance (same math; ONNX Runtime's
CPU ReduceMean over axis 1 of NCHW was 65% of decoder time, and NHWC
transposes around a LayerNormalization were nearly as slow). Checks the result against the unpatched
PyTorch model, then times both models on the CPU.

encoder: "image" 1x3x1024x1024 (normalized, padded) -> "image_embeddings" 1x256x64x64
decoder: image_embeddings, point_coords 1xNx2 (1024-space), point_labels 1xN,
         mask_input 1x1x256x256, has_mask_input 1
         -> low_res_masks 1x4x256x256 (logits; 0 = single-mask token,
            1..3 = multimask), iou_predictions 1x4

usage: python -I sam_export.py <MobileSAM repo> <out dir> [<kind> <checkpoint> <name>]

kind vit_t (MobileSAM, the default: weights/mobile_sam.pt, name mobilesam), or
the original SAM's vit_b or vit_h with its official checkpoint
(sam_vit_b_01ec64.pth, sam_vit_h_4b8939.pth; Apache-2.0), e.g. name
sam_vit_b. Writes <name>_encoder.onnx and <name>_decoder.onnx; ViT-H's encoder
is over 2 GB, so its weights go in a .data file beside it.
"""
import sys
import time
from pathlib import Path

repo, out = Path(sys.argv[1]), Path(sys.argv[2])
kind = sys.argv[3] if len(sys.argv) > 3 else "vit_t"
ckpt = sys.argv[4] if len(sys.argv) > 4 else str(repo / "weights" / "mobile_sam.pt")
name = sys.argv[5] if len(sys.argv) > 5 else "mobilesam"
sys.path.insert(0, str(repo))
out.mkdir(parents=True, exist_ok=True)

import numpy as np  # noqa: E402
import onnxruntime as ort  # noqa: E402
import torch  # noqa: E402
import torch.nn.functional as F  # noqa: E402
from mobile_sam import sam_model_registry  # noqa: E402
from mobile_sam.modeling import common  # noqa: E402
from mobile_sam.utils.onnx import SamOnnxModel  # noqa: E402

ref_sam = sam_model_registry[kind](checkpoint=ckpt).eval()

orig_forward = common.LayerNorm2d.forward


def ln2d_last_axis(self, x):
    # Channel mean and variance as 1x1 convolutions with weights 1/C (a
    # GEMM in ONNX Runtime; ReduceMean over axis 1 and NHWC transposes
    # were both slow on the CPU).
    c = self.weight.numel()
    avg = torch.full((1, c, 1, 1), 1.0 / c)
    u = F.conv2d(x, avg)
    d = x - u
    s = F.conv2d(d * d, avg)
    x = d / torch.sqrt(s + self.eps)
    return self.weight[:, None, None] * x + self.bias[:, None, None]


class Encoder(torch.nn.Module):
    def __init__(self, sam):
        super().__init__()
        self.enc = sam.image_encoder

    def forward(self, image):
        return self.enc(image)


class Decoder(SamOnnxModel):
    def forward(self, image_embeddings, point_coords, point_labels, mask_input, has_mask_input):
        sparse = self._embed_points(point_coords, point_labels)
        dense = self._embed_masks(mask_input, has_mask_input)
        return self.model.mask_decoder.predict_masks(
            image_embeddings=image_embeddings, image_pe=self.model.prompt_encoder.get_dense_pe(),
            sparse_prompt_embeddings=sparse, dense_prompt_embeddings=dense)


rng = np.random.default_rng(1)
img = (np.cumsum(rng.normal(0, 1, (1, 3, 1024, 1024)), axis=3) / 32.0).astype(np.float32)
pts = np.array([[[400.0, 300.0], [0.0, 0.0]]], np.float32)
lbl = np.array([[1.0, -1.0]], np.float32)
noMask = np.zeros((1, 1, 256, 256), np.float32)
hasNo = np.zeros(1, np.float32)

with torch.no_grad():
    ref_emb = ref_sam.image_encoder(torch.from_numpy(img))
    ref_low, ref_iou = Decoder(ref_sam, return_single_mask=False)(
        ref_emb, torch.from_numpy(pts), torch.from_numpy(lbl), torch.from_numpy(noMask), torch.from_numpy(hasNo))

common.LayerNorm2d.forward = ln2d_last_axis
sam = sam_model_registry[kind](checkpoint=ckpt).eval()
enc_p, dec_p = out / f"{name}_encoder.onnx", out / f"{name}_decoder.onnx"
with torch.no_grad():
    torch.onnx.export(Encoder(sam), (torch.from_numpy(img),), str(enc_p),
                      input_names=["image"], output_names=["image_embeddings"],
                      opset_version=17, do_constant_folding=True, dynamo=False)
    torch.onnx.export(Decoder(sam, return_single_mask=False),
                      (ref_emb, torch.from_numpy(pts), torch.from_numpy(lbl), torch.from_numpy(noMask), torch.from_numpy(hasNo)),
                      str(dec_p),
                      input_names=["image_embeddings", "point_coords", "point_labels", "mask_input", "has_mask_input"],
                      output_names=["low_res_masks", "iou_predictions"],
                      dynamic_axes={"point_coords": {1: "n"}, "point_labels": {1: "n"}},
                      opset_version=17, do_constant_folding=True, dynamo=False)
common.LayerNorm2d.forward = orig_forward

enc = ort.InferenceSession(str(enc_p), providers=["CPUExecutionProvider"])
dec = ort.InferenceSession(str(dec_p), providers=["CPUExecutionProvider"])
emb = enc.run(None, {"image": img})[0]
low, iou = dec.run(None, {"image_embeddings": ref_emb.numpy(), "point_coords": pts, "point_labels": lbl,
                          "mask_input": noMask, "has_mask_input": hasNo})
print("encoder max abs diff vs original torch", float(np.abs(emb - ref_emb.numpy()).max()))
print("decoder low-res max abs diff", float(np.abs(low - ref_low.numpy()).max()),
      "iou diff", float(np.abs(iou - ref_iou.numpy()).max()))
for f in (enc_p, dec_p):
    print(f.name, f.stat().st_size)


def bench(path, feeds, threads, n):
    so = ort.SessionOptions()
    so.intra_op_num_threads = threads
    s = ort.InferenceSession(str(path), so, providers=["CPUExecutionProvider"])
    s.run(None, feeds)
    t = []
    for _ in range(n):
        t0 = time.perf_counter()
        s.run(None, feeds)
        t.append(time.perf_counter() - t0)
    return sorted(t)[n // 2] * 1000


for th in ((4, 8) if kind == "vit_t" else (8,)):
    print(f"encoder {th} threads: median {bench(enc_p, {'image': img}, th, 5 if kind == 'vit_t' else 1):.0f} ms")
dfeeds = {"image_embeddings": emb, "point_coords": pts, "point_labels": lbl, "mask_input": noMask, "has_mask_input": hasNo}
for th in (1, 2, 4):
    print(f"decoder {th} threads: median {bench(dec_p, dfeeds, th, 30):.1f} ms")
