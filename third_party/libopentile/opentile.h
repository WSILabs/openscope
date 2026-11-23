/* libopentile public C API: opentile-go (every format it reads, decoded with
 * its native codecs) behind a small C interface.
 *
 * Conventions:
 *   - Slides are opaque int64 handles (0 is never valid).
 *   - Functions return 0 on success and a negative code on failure;
 *     ot_last_error() copies the most recent error message.
 *   - Pixel buffers are allocated by the caller; libopentile only writes
 *     into them.
 *   - All functions are safe to call from multiple threads.
 *
 * Hand-written to match libopentile.go; Go's generated header uses C
 * _Complex types that MSVC can't compile.
 */
#ifndef OPENTILE_H
#define OPENTILE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int32_t width, height;  /* level size in pixels */
    int32_t tile_w, tile_h; /* tile size */
    int32_t grid_w, grid_h; /* tiles per axis */
    int32_t overlapping;    /* 1 if per-tile reads don't partition the level (e.g. stitched BIF) */
} ot_level_info_t;

typedef struct {
    double magnification;   /* 0 if unknown */
    double mpp_x, mpp_y;    /* microns per pixel at level 0; 0 if unknown */
    int32_t level_count;
    int32_t icc_size;       /* bytes; 0 if no embedded profile */
} ot_slide_info_t;

enum { OT_OK = 0, OT_ERR = -1, OT_ERR_HANDLE = -2, OT_ERR_ARG = -3, OT_ERR_BUFFER = -4 };

size_t ot_last_error(char* buf, size_t size);
int ot_open(char* path, int64_t* out);
int ot_close(int64_t h);
int ot_slide_info(int64_t h, ot_slide_info_t* out);
int ot_icc_profile(int64_t h, uint8_t* dst, size_t size);
int ot_level_info(int64_t h, int32_t level, ot_level_info_t* out);
/* Decode tile (x, y) to tightly packed RGBA8 at the level's full tile size
 * (edge tiles are not cropped); dst must hold tile_w * tile_h * 4 bytes. */
int ot_decode_tile_rgba(int64_t h, int32_t level, int32_t x, int32_t y, uint8_t* dst, size_t size, int32_t* out_w, int32_t* out_h);
/* ICC colour management (slide profile -> sRGB via lcms2) for subsequent
 * decodes. Returns 1 if active, 0 if off / no profile, < 0 on error. */
int ot_set_color_management(int64_t h, int enable);

#ifdef __cplusplus
}
#endif

#endif /* OPENTILE_H */
