"""Writes a synthetic multiplex fluorescence OME-TIFF for performance tests.

No large multiplex slide is at hand, so this makes one: C channels of 16-bit
(or 8-bit) samples, W x H, tiled, with a pyramid in SubIFDs and one
directory per channel, Deflate without a predictor (what wsireader reads,
like XT375). The content is procedural: cells on a jittered grid, nuclei in
the first channel ("DAPI") and membrane or cytoplasm "markers" in a
channel-specific fraction of cells in the others, inside a ragged tissue
outline, plus background and noise, so tiles compress and decode about as
real ones do.

usage: python tools/make_multiplex.py out.ome.tif [--channels 40]
           [--width 16384] [--height 12288] [--bits 16] [--tile 512]

Needs numpy and tifffile. Each channel is computed once at full resolution;
its coarser levels wait in temporary files beside the output until their
turn (TIFF wants every channel's level 0 first).
"""

import argparse
import os
import shutil
import sys
import tempfile

import numpy as np
import tifffile

CELL = 24     # cell spacing, level-0 px
PERIOD = 64 * CELL  # the cell pattern repeats this often (computing it everywhere is slow)
BAND = 1024   # rows computed at a time (a multiple of every level's scale)


def cell_field(y0, h, W, seed=1):
    """For level-0 rows y0 .. y0+h: each pixel's distance to the nearest
    cell center (px) and that cell's hash in [0, 1). Periodic in PERIOD."""
    ys, xs = np.mgrid[y0:y0 + h, 0:W].astype(np.float32)
    n = PERIOD // CELL
    gx = (xs // CELL).astype(np.int64)
    gy = (ys // CELL).astype(np.int64)
    best = np.full((h, W), 1e9, np.float32)
    best_hash = np.zeros((h, W), np.float32)
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            cx_i, cy_i = gx + dx, gy + dy
            hsh = (((cy_i % n) * 1_000_003 + (cx_i % n) + seed) * 2654435761) % 4294967291
            jx = (hsh % 997) / 997.0
            jy = ((hsh // 997) % 991) / 991.0
            cx = (cx_i + 0.2 + 0.6 * jx) * CELL
            cy = (cy_i + 0.2 + 0.6 * jy) * CELL
            d = np.hypot(xs - cx, ys - cy)
            closer = d < best
            best = np.where(closer, d, best)
            best_hash = np.where(closer, ((hsh // 7) % 1000) / 1000.0, best_hash)
    return best, best_hash


def tissue(y0, h, W, H):
    ys, xs = np.mgrid[y0:y0 + h, 0:W].astype(np.float32)
    u = (xs / W - 0.5) * 2
    v = (ys / H - 0.5) * 2
    r = np.hypot(u * 1.1, v * 1.25) + 0.08 * np.sin(7 * np.arctan2(v, u)) + 0.03 * np.sin(23 * u + 5 * v)
    return np.clip((0.92 - r) * 12, 0, 1)


def channel_value(dist, hsh, c):
    hc = (hsh * (1 + 0.37 * c)) % 1.0
    if c == 0:  # nuclei, every cell
        return np.clip((7.0 - dist) / 2.0, 0, 1) * (0.55 + 0.45 * hc)
    frac = 0.05 + 0.5 * ((c * 37) % 11) / 11.0
    on = (hc < frac).astype(np.float32)
    if c % 2:
        shape = np.clip(1 - np.abs(dist - 9.0) / 3.0, 0, 1)  # membrane ring
    else:
        shape = np.clip((11.0 - dist) / 4.0, 0, 1) * 0.6     # cytoplasm
    return on * shape * (0.4 + 0.6 * hc)


def block_mean(a, s):
    if s == 1:
        return a
    h, w = a.shape
    hh, ww = h // s, w // s
    return a[:hh * s, :ww * s].reshape(hh, s, ww, s).mean(axis=(1, 3))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--channels", type=int, default=40)
    ap.add_argument("--width", type=int, default=16384)
    ap.add_argument("--height", type=int, default=12288)
    ap.add_argument("--bits", type=int, default=16, choices=(8, 16))
    ap.add_argument("--tile", type=int, default=512)
    args = ap.parse_args()
    W, H, C, T = args.width, args.height, args.channels, args.tile
    if W % BAND or H % BAND:
        sys.exit(f"width and height must be multiples of {BAND}")
    top = 2 ** args.bits - 1
    dtype = np.uint16 if args.bits == 16 else np.uint8

    # Levels down to <= 1024 px on the long side, by halves.
    scales = [1]
    while max(W, H) // scales[-1] > 1024:
        scales.append(scales[-1] * 2)

    # One period of the cell layout, and the tissue outline.
    print("cells...", file=sys.stderr, flush=True)
    dist_p, hash_p = cell_field(0, PERIOD, PERIOD)
    mask_q = np.empty((H, W), np.uint8)
    for y0 in range(0, H, BAND):
        mask_q[y0:y0 + BAND] = (tissue(y0, BAND, W, H) * 255).astype(np.uint8)
    cols = np.arange(W) % PERIOD
    # Noise: one field, read at a different offset for each channel.
    noise = np.random.default_rng(7).normal(0, 1, (BAND + 512, W + 512)).astype(np.float32)

    tmp = tempfile.mkdtemp(prefix="mx-", dir=os.path.dirname(os.path.abspath(args.out)))
    coarse = {s: np.lib.format.open_memmap(os.path.join(tmp, f"l{s}.npy"), mode="w+", dtype=dtype,
                                           shape=(C, H // s, W // s)) for s in scales[1:]}

    def channel(c):
        """Channel c at level 0, as stored samples; its coarser levels go to `coarse`."""
        out = np.empty((H, W), dtype)
        gain = top * (0.25 + 0.7 * ((c * 53) % 17) / 17.0)  # channels differ in brightness
        pattern = channel_value(dist_p, hash_p, c).astype(np.float32)
        for y0 in range(0, H, BAND):
            rows = np.arange(y0, y0 + BAND) % PERIOD
            m = mask_q[y0:y0 + BAND].astype(np.float32) / 255
            v0 = pattern[np.ix_(rows, cols)] * m
            for s in scales:
                v = block_mean(v0, s)
                oy, ox = (c * 131 + y0 // BAND * 17 + s) % 512, (c * 197 + s * 7) % 512
                nz = noise[oy:oy + v.shape[0], ox:ox + v.shape[1]]
                noisy = v * gain + 0.02 * top + nz * (0.006 * top / np.sqrt(s))
                q = np.clip(noisy, 0, top).astype(dtype)
                if s == 1:
                    out[y0:y0 + BAND] = q
                else:
                    coarse[s][c, y0 // s:(y0 + BAND) // s] = q
        return out

    def tiles(s):
        for c in range(C):
            print(f"level {scales.index(s)} (1/{s}), channel {c + 1}/{C}", file=sys.stderr, flush=True)
            img = channel(c) if s == 1 else coarse[s][c]
            h, w = img.shape
            for ty in range(0, h, T):
                for tx in range(0, w, T):
                    t = np.zeros((T, T), dtype)
                    part = img[ty:ty + T, tx:tx + T]
                    t[:part.shape[0], :part.shape[1]] = part
                    yield t

    names = ["DAPI"] + [f"Marker{c:02d}" for c in range(1, C)]
    with tifffile.TiffWriter(args.out, bigtiff=True, ome=True) as tw:
        for li, s in enumerate(scales):
            opts = dict(shape=(C, H // s, W // s), dtype=dtype, tile=(T, T), photometric="minisblack",
                        compression="zlib", predictor=False, maxworkers=8)
            if li == 0:
                tw.write(tiles(s), subifds=len(scales) - 1,
                         metadata={"axes": "CYX", "Channel": {"Name": names},
                                   "PhysicalSizeX": 0.325, "PhysicalSizeXUnit": "µm",
                                   "PhysicalSizeY": 0.325, "PhysicalSizeYUnit": "µm"},
                         **opts)
            else:
                tw.write(tiles(s), subfiletype=1, metadata=None, **opts)
    del coarse
    shutil.rmtree(tmp, ignore_errors=True)
    print("done", file=sys.stderr)


if __name__ == "__main__":
    main()
