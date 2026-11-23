// libopentile: a minimal C API over opentile-go, built either as a static
// archive (`-buildmode=c-archive`) or as a self-contained DLL
// (`-buildmode=c-shared`, codecs and lcms2 linked in) for MSVC callers.
// The public C header is opentile.h; Go's generated header isn't
// MSVC-compatible.
//
// Conventions:
//   - Slides are opaque int64 handles (0 is never valid).
//   - Functions return 0 on success and a negative code on failure;
//     ot_last_error() copies the most recent error message.
//   - Pixel buffers are allocated by the caller; libopentile only writes
//     into them. No Go pointers are handed to C.
//   - All functions are safe to call from multiple threads.
package main

/*
#cgo pkg-config: lcms2
#include <stdint.h>
#include <stddef.h>
#include "icc.h"

typedef struct {
    int32_t width, height;     // level size in pixels
    int32_t tile_w, tile_h;    // tile size
    int32_t grid_w, grid_h;    // tiles per axis
    int32_t overlapping;       // 1 if per-tile reads don't partition the level (e.g. stitched BIF)
} ot_level_info_t;

typedef struct {
    double magnification;      // 0 if unknown
    double mpp_x, mpp_y;       // microns per pixel at level 0; 0 if unknown
    int32_t level_count;
    int32_t icc_size;          // bytes; 0 if no embedded profile
} ot_slide_info_t;
*/
import "C"

import (
	"errors"
	"sync"
	"unsafe"

	opentile "github.com/wsilabs/opentile-go"
	"github.com/wsilabs/opentile-go/decoder"

	// Same codec and format set as openscope's sidecar.
	_ "github.com/wsilabs/opentile-go/decoder/avif"
	_ "github.com/wsilabs/opentile-go/decoder/htj2k"
	_ "github.com/wsilabs/opentile-go/decoder/jpeg"
	_ "github.com/wsilabs/opentile-go/decoder/jpeg2000"
	_ "github.com/wsilabs/opentile-go/decoder/jpegxl"
	_ "github.com/wsilabs/opentile-go/decoder/webp"
	_ "github.com/wsilabs/opentile-go/formats/all"
)

const (
	okCode         = 0
	errGeneric     = -1
	errBadHandle   = -2
	errBadArg      = -3
	errBufferSmall = -4
)

// entry is an open slide plus its optional colour transform (lcms2, slide
// profile -> sRGB), applied to decoded tiles while enabled.
type entry struct {
	slide *opentile.Slide
	iccMu sync.Mutex
	icc   unsafe.Pointer // cmsHTRANSFORM, or nil
	iccOn bool
}

var (
	mu      sync.RWMutex
	slides  = map[int64]*entry{}
	nextID  int64
	errMu   sync.Mutex
	lastErr string
)

func fail(code C.int, err error) C.int {
	errMu.Lock()
	lastErr = err.Error()
	errMu.Unlock()
	return code
}

func getEntry(h C.int64_t) (*entry, bool) {
	mu.RLock()
	defer mu.RUnlock()
	e, ok := slides[int64(h)]
	return e, ok
}

func get(h C.int64_t) (*opentile.Slide, bool) {
	e, ok := getEntry(h)
	if !ok {
		return nil, false
	}
	return e.slide, true
}

//export ot_last_error
func ot_last_error(buf *C.char, size C.size_t) C.size_t {
	errMu.Lock()
	msg := lastErr
	errMu.Unlock()
	if buf == nil || size == 0 {
		return C.size_t(len(msg))
	}
	dst := unsafe.Slice((*byte)(unsafe.Pointer(buf)), int(size))
	n := copy(dst[:len(dst)-1], msg)
	dst[n] = 0
	return C.size_t(n)
}

//export ot_open
func ot_open(path *C.char, out *C.int64_t) C.int {
	if path == nil || out == nil {
		return fail(errBadArg, errors.New("ot_open: nil argument"))
	}
	s, err := opentile.OpenFile(C.GoString(path))
	if err != nil {
		return fail(errGeneric, err)
	}
	mu.Lock()
	nextID++
	id := nextID
	slides[id] = &entry{slide: s}
	mu.Unlock()
	*out = C.int64_t(id)
	return okCode
}

//export ot_close
func ot_close(h C.int64_t) C.int {
	mu.Lock()
	e, ok := slides[int64(h)]
	delete(slides, int64(h))
	mu.Unlock()
	if !ok {
		return fail(errBadHandle, errors.New("ot_close: unknown handle"))
	}
	e.iccMu.Lock()
	C.ot_icc_free(e.icc)
	e.icc = nil
	e.iccMu.Unlock()
	if err := e.slide.Close(); err != nil {
		return fail(errGeneric, err)
	}
	return okCode
}

//export ot_slide_info
func ot_slide_info(h C.int64_t, out *C.ot_slide_info_t) C.int {
	s, ok := get(h)
	if !ok || out == nil {
		return fail(errBadHandle, errors.New("ot_slide_info: bad handle or nil out"))
	}
	md := s.Metadata()
	out.magnification = C.double(md.Magnification)
	out.mpp_x = C.double(md.MPP.X)
	out.mpp_y = C.double(md.MPP.Y)
	out.level_count = C.int32_t(len(s.Levels()))
	out.icc_size = C.int32_t(len(s.ICCProfile()))
	return okCode
}

//export ot_icc_profile
func ot_icc_profile(h C.int64_t, dst *C.uint8_t, size C.size_t) C.int {
	s, ok := get(h)
	if !ok {
		return fail(errBadHandle, errors.New("ot_icc_profile: unknown handle"))
	}
	p := s.ICCProfile()
	if len(p) > int(size) || dst == nil {
		return fail(errBufferSmall, errors.New("ot_icc_profile: buffer too small"))
	}
	copy(unsafe.Slice((*byte)(unsafe.Pointer(dst)), len(p)), p)
	return okCode
}

//export ot_level_info
func ot_level_info(h C.int64_t, level C.int32_t, out *C.ot_level_info_t) C.int {
	s, ok := get(h)
	if !ok || out == nil {
		return fail(errBadHandle, errors.New("ot_level_info: bad handle or nil out"))
	}
	l, err := s.Level(int(level))
	if err != nil {
		return fail(errBadArg, err)
	}
	out.width, out.height = C.int32_t(l.Size.W), C.int32_t(l.Size.H)
	out.tile_w, out.tile_h = C.int32_t(l.TileSize.W), C.int32_t(l.TileSize.H)
	out.grid_w, out.grid_h = C.int32_t(l.Grid.W), C.int32_t(l.Grid.H)
	out.overlapping = 0
	if l.Overlapping {
		out.overlapping = 1
	}
	return okCode
}

// ot_decode_tile_rgba decodes tile (x, y) of a level to RGBA8 into dst,
// which must hold at least tile_w*tile_h*4 bytes. Rows are tightly packed
// (stride = w*4). *out_w / *out_h receive the decoded size, which is the
// level's tile size (edge tiles are not cropped).
//
//export ot_decode_tile_rgba
func ot_decode_tile_rgba(h C.int64_t, level, x, y C.int32_t, dst *C.uint8_t, size C.size_t, outW, outH *C.int32_t) C.int {
	s, ok := get(h)
	if !ok {
		return fail(errBadHandle, errors.New("ot_decode_tile_rgba: unknown handle"))
	}
	l, err := s.Level(int(level))
	if err != nil {
		return fail(errBadArg, err)
	}
	img, err := l.DecodedTile(int(x), int(y), opentile.WithFormat(decoder.PixelFormatRGBA))
	if err != nil {
		return fail(errGeneric, err)
	}
	if e, ok := getEntry(h); ok {
		e.iccMu.Lock()
		t, on := e.icc, e.iccOn
		e.iccMu.Unlock()
		if on && t != nil && len(img.Pix) > 0 {
			C.ot_icc_apply(t, (*C.uchar)(unsafe.Pointer(&img.Pix[0])), C.int(img.Width), C.int(img.Height), C.int(img.Stride))
		}
	}
	row := img.Width * 4
	if dst == nil || int(size) < row*img.Height {
		return fail(errBufferSmall, errors.New("ot_decode_tile_rgba: buffer too small"))
	}
	out := unsafe.Slice((*byte)(unsafe.Pointer(dst)), row*img.Height)
	for r := 0; r < img.Height; r++ {
		copy(out[r*row:(r+1)*row], img.Pix[r*img.Stride:r*img.Stride+row])
	}
	if outW != nil {
		*outW = C.int32_t(img.Width)
	}
	if outH != nil {
		*outH = C.int32_t(img.Height)
	}
	return okCode
}

// ot_set_color_management turns ICC colour management (slide profile ->
// sRGB, lcms2) on or off for subsequent ot_decode_tile_rgba calls. Returns
// 1 if it is now active, 0 if off or the slide has no usable profile, or a
// negative error code.
//
//export ot_set_color_management
func ot_set_color_management(h C.int64_t, enable C.int) C.int {
	e, ok := getEntry(h)
	if !ok {
		return fail(errBadHandle, errors.New("ot_set_color_management: unknown handle"))
	}
	e.iccMu.Lock()
	defer e.iccMu.Unlock()
	if enable == 0 {
		e.iccOn = false
		return 0
	}
	if e.icc == nil {
		p := e.slide.ICCProfile()
		if len(p) == 0 {
			return 0
		}
		e.icc = C.ot_icc_create(unsafe.Pointer(&p[0]), C.uint(len(p)))
		if e.icc == nil {
			return fail(errGeneric, errors.New("ot_set_color_management: lcms2 couldn't use the slide's ICC profile"))
		}
	}
	e.iccOn = true
	return 1
}

func main() {} // required for -buildmode=c-archive / c-shared
