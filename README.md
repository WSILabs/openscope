# OpenScope

A native whole-slide image viewer in C++ with Qt 6, by WSILabs.
It reads slides through **libwsireader**, wsireader's C API: a self-contained
DLL (wsireader plus codecs) released from
[wsireader](https://github.com/WSILabs/wsireader/releases) (formerly opentile-go).

Goals: maximum viewing performance, and annotations that don't fight us.

## What's here

- **Canvas** (`SlideView`): a `QWindow` with its own QRhi swapchain (Direct3D 11
  by default; `OPENSCOPE_RHI=d3d12|opengl`), embedded in the widget UI. One
  textured quad per tile, coarser levels drawn first as fallback, tiles
  decoded on worker threads, LRU GPU cache. A small QPainter HUD (scale bar,
  in-progress shapes) is composited in the same pass.
- **Annotations** (`Annotations`, `AnnotationTools`): GeoJSON features in
  level-0 pixels, in layers, with a uniform-grid spatial index and undo
  (QUndoStack). The document is the canonical model of
  [wsiannotations](https://github.com/WSILabs/wsiannotations) (spec 1.1:
  wsi-viewer's layer file plus a class list), and files go through that
  library (`AnnotationIO`): it reads canonical JSON, GeoJSON, QuPath, Aperio
  ImageScope, HALO, ASAP, BioImagene, HistomicsTK, Hamamatsu NDPA and DICOM
  bulk annotations, and writes all but HALO, BioImagene and DICOM (Annotations
  → Export), saying what each format couldn't hold. Whatever we don't
  interpret is kept: unknown properties, a vendor's own blocks, a class's
  codes, a layer's provenance, unknown keys. Tools match wsi-viewer's: point, line, arrow,
  polygon, rectangle, circle, freehand, plus select/delete; and square,
  ellipse and measure. Multi-select,
  locking (QuPath's `isLocked`, plus per-layer locks), and a Properties panel
  (name, class, layer, color, lock, an area's fill on or off — the spec's
  per-shape `fillOpacity`, 0 for an outline; area, perimeter and length in µm).
  Geometry operations use [Clipper2](https://github.com/PolyClipping/Clipper2) 3.0.0
  (Boost license; wsiannotations' copy), holes included.
- **Autosave**: each slide's annotations are saved a moment after every
  change to the annotations folder (see Portable mode below), keyed by a hash
  of the slide's content (so renamed, moved and read-only slides work), and
  come back when the slide is opened again. Export is for sharing.
  Annotations are painted with QPainter into slide-anchored 256-px tiles at
  quarter-octave zoom steps on worker threads (`SlideLayerPainter`), so the
  frame rate doesn't depend on how many there are. Area shapes with more than
  2,000 vertices (a wand pick of the glass, a tissue outline) are drawn from a
  copy simplified to a quarter pixel for the zoom octave and cut into blocks,
  so a tile draws only its own part (`DisplayCache`); the shape itself is
  untouched.
- Toolbars with wsi-viewer's Font Awesome icons (CC BY 4.0), rendered from SVG
  at the screen's resolution. Navigator overlay (top-right, frameless, drawn on the GPU; N or View → Navigator
  toggles it, as in wsi-viewer), Slide Info (View → Slide Info, Ctrl+I, or a
  Gallery card's Info: format, scanner, software, scan date, description,
  size and resolution, compression and ratio as ImageScope computes it, file
  size, the levels; a filterable table of every vendor property; a tab for
  each label, macro and thumbnail; Copy), ICC color management (lcms2 inside libwsireader;
  View → Color Management, kept between runs), a light/dark switch at the menu bar's
  right end (kept too; until it's used, the system's setting), built-in benchmarks, a crash handler that writes a symbolized stack
  (`openscope-crash.txt`, in `data\`, else beside the exe, else `%TEMP%`).
- **Portable mode**: when a writable `data` folder sits beside the exe (the
  release zip ships one), settings go to `data\WSILabs\OpenScope.ini` and
  autosaves to `data\annotations\`, so they travel with the folder. The first
  portable start copies the registry's settings into the ini, and autosaves
  from before are still found. Without `data`, the usual per-user places:
  the registry (`HKCU\Software\WSILabs\OpenScope`) and
  `%LOCALAPPDATA%\WSILabs\OpenScope\annotations\`. About shows which.

## Numbers (Iris 540 laptop GPU, 1380×790 @2x, scan_616_.svs)

| | pan fps | frames > 50 ms | tour settle |
|---|---|---|---|
| no annotations | 60 | 0 | 2.8 s |
| 1k polygons | 59 | 0 | 3.3 s |
| 10k polygons | 59 | 0 | 6.2 s |
| 100k polygons | 60 | 0 | 34 s (annotation tiles lag ~0.3 s after a pan) |

Ryzen 7 5700U (Radeon integrated GPU), 1380×790 @1x, scan_616_.svs. That's
a quarter of the pixels of the @2x run above, so the two tables aren't a
like-for-like comparison:

| | pan fps | frames > 50 ms | tour settle |
|---|---|---|---|
| no annotations | 59.7 | 0 | 2.3 s |
| 1k polygons | 59.8 | 0 | 2.3 s |
| 10k polygons | 59.6 | 0 | 2.6 s |
| 100k polygons | 59.5 | 1 | 6.8 s (annotation tiles catch up ~30 ms after a pan) |

Those pans are held to the 60 Hz display. Without vsync (`--novsync`) the
same pan shows the headroom; a refresh rate holds when p99 is under its
period (120 Hz: 8.3 ms, 144 Hz: 6.9 ms). Same laptop, `tools\frame-bench.ps1`:

| uncapped pan | fps | frame p50 | p95 | p99 | GPU p99 | CPU p99 |
|---|---|---|---|---|---|---|
| 1380×790, no annotations | 254 | 3.8 ms | 5.8 ms | 7.8 ms | 2.3 ms | 3.3 ms |
| 1380×790, 100k polygons | 247 | 3.9 ms | 6.1 ms | 9.9 ms | 3.0 ms | 4.1 ms |
| 1920×1080 full screen, none | 249 | 3.8 ms | 5.8 ms | 9.2 ms | 3.1 ms | 4.2 ms |
| 1920×1080 full screen, 100k | 223 | 4.1 ms | 7.5 ms | 13.0 ms | 4.5 ms | 5.7 ms |

These come from laptops. A desktop with a 4K, 120/144 Hz monitor is the
real test: run `tools\frame-bench.ps1 -Slide <slide> -Canvas full` there
(capped and uncapped pans at 0 and 100k polygons), and check that the
capped pan holds the refresh rate with no frames over 50 ms.

## Building (Windows)

Needs Visual Studio 2022 or 2026 with the C++ tools (Build Tools is enough;
it includes MSVC, CMake and Ninja), Qt 6.7+ for MSVC 2022 x64
(tested with 6.10.3 from aqtinstall), and an internet connection the first
time: CMake downloads libwsireader, the release of
[wsireader](https://github.com/WSILabs/wsireader)'s C library pinned in
`cmake/libwsireader.cmake` (version and SHA-256). Nothing here builds it.
It also fetches wsiannotations at the release pinned in
`cmake/wsiannotations.cmake` and builds its C++ library with ours (a public
repository: no credentials needed). To build against a local checkout, configure
with `-DWSIANNOTATIONS_SOURCE_DIR=<checkout>`.
```
setx QT_DIR C:\path\to\Qt\6.10.3\msvc2022_64   :: once (new terminals see it)
.\build.cmd                    :: Release build in build\
.\build.cmd debug              :: Debug build in build-debug\
ctest --preset release         :: tests (in a Developer PowerShell)
package.sh                     :: (bash) portable folder + zip in build\ (Windows;
                               :: package-macos.sh / package-linux.sh on those)
```

`build.cmd` finds Visual Studio with vswhere (the newest with the C++ x64
tools; set `VS_DIR` to choose one) and uses the presets in
`CMakePresets.json`, which Visual Studio and VS Code also pick up. From a
Developer PowerShell, `cmake --preset release` and `cmake --build --preset
release` do the same. Machine-specific settings go in `CMakeUserPresets.json`
(not committed). To try another libwsireader build (a pre-release or a CI
artifact), unpack its archive and configure with
`-DLIBWSIREADER_ROOT=<folder with bin\, lib\ and include\>`.

To move to a new libwsireader release, change `LIBWSIREADER_VERSION` and
`LIBWSIREADER_SHA256` in `cmake/libwsireader.cmake` (the SHA-256 is in the
release's `SHA256SUMS` file).

## Releases

`.github/workflows/release.yml` builds, tests and packages openscope on
three runners, each with the pinned libwsireader, wsitools and ONNX Runtime
releases for its platform:

| platform | package | made by |
|---|---|---|
| Windows x86_64 | `OpenScope-<version>-windows-x86_64.zip`, portable (plus `openscope.pdb`) | `package.sh` |
| macOS arm64 | `OpenScope-<version>-macos-arm64.dmg` holding `OpenScope.app` | `package-macos.sh` |
| Linux x86_64 | `OpenScope-<version>-linux-x86_64.AppImage` (glibc 2.35+; built on Ubuntu 22.04) | `package-linux.sh` |

Pushing a `v*` tag (`git tag v0.1.0 && git push origin v0.1.0`) publishes
one GitHub release with all three and `SHA256SUMS.txt`. A tag with a `-`
(`v0.1.0-rc1`) becomes a prerelease. Running the workflow from the Actions
tab makes the same builds as artifacts only. The tag's version goes into the
app (`-DOPENSCOPE_VERSION`: About, `--version`, the exe's Properties →
Details, the app bundle's version); a local build is the `project()`
version. The packaging scripts name their output after the build's version.

The macOS app is signed ad hoc (no Apple account), so Gatekeeper asks on
first open (System Settings → Privacy & Security → Open Anyway).
`package-macos.sh` signs with a Developer ID instead when `SIGN_IDENTITY` is
set; notarizing would follow it. Inside the bundle, wsitools sits beside
the executable, the models, notices and licenses are in
`Contents/Resources`, and libwsireader and ONNX Runtime are in
`Contents/Frameworks`. In the AppImage they're in `usr/bin`,
`usr/share/openscope` and `usr/lib`. The view draws with Direct3D 11 on
Windows, Metal on macOS and OpenGL on Linux (`OPENSCOPE_RHI=opengl` forces
OpenGL anywhere). Portable mode (a `data` folder beside the exe) is
Windows-only in practice: elsewhere settings and autosaves go to the usual
per-user places.

The exe's icon, `resources/openscope.ico`, is made from
`resources/openscope.svg` with ImageMagick:
`magick -background none -density 192 resources/openscope.svg -define icon:auto-resize=256,64,48,40,32,24,20,16 resources/openscope.ico`.
The macOS icon (`openscope.icns`) and the Linux one (`openscope.png`, 256 px)
are from a 1024 px render of the same SVG
(`magick -background none -density 768 resources/openscope.svg -resize 1024x1024`),
saved as ICNS and scaled with Pillow.

Each zip carries `THIRD-PARTY-NOTICES.txt` and a `LICENSES` folder, built by
`package.sh` from `licenses/` (Qt's LGPL/GPL texts and the notices template)
from the libwsireader archive's `LICENSE`, `NOTICE` and `licenses/`
(every C library and Go module linked into libwsireader.dll), and from
wsiannotations (its `LICENSE`, and Clipper2's, yyjson's and
pugixml's).

## Running

```
openscope [slide] [--view x,y,scale] [--icc] [--annotations file|N] [--channels N]
             [--bench tour|pan] [--out results.json] [--novsync] [--canvas WxH|full]
```

Benchmarks run in a 1380×790 canvas (logical px) unless `--canvas` gives
another size or `full` (full screen, canvas only). `--novsync` presents
without waiting for vsync. Results are JSON on stdout and in `--out`; the
pan's include frame times (`frameMs` p50/p95/p99/max) and CPU time per frame
(`renderCpuMs`), and both include GPU time per frame (`gpuMs`, from GPU
timestamps).

It opens what libwsireader reads: Aperio SVS, Hamamatsu NDPI, Philips TIFF,
OME-TIFF, Ventana BIF, Leica SCN, 3DHISTECH MIRAX (brightfield), Iris IFE, SZI,
COG-WSI, generic tiled TIFF, DZI and DICOM WSI. It also opens plain
pictures (PNG, JPEG, TIFF, BMP, GIF, WebP) as one-level slides, with
smaller copies made when it opens, so they can be annotated and measured
like a slide; their scale counts only when the file's resolution is 1,000
dpi or finer (the usual 72-600 dpi of photos and scans isn't a real one),
and pictures over 600 megapixels are left to wsitools to make into a
pyramid. A MIRAX slide is a `.mrxs` file
and the folder of data beside it: open the `.mrxs`. A DICOM series is a folder: use File → Open Folder…
(Ctrl+Shift+O), drop the folder on the window, or pass it as `slide`. BIF
frames and bordered DZI/SZI tiles overlap; they're read through
`wr_tile_stitched`, which composites them into a clean grid.

**Fluorescence**: multichannel fluorescence slides (OME-TIFF, Leica SCN and
DICOM, 8- or 16-bit channels) open as channels, combined on the GPU: each
visible channel's tiles are uploaded as one-channel textures and blended
with its color and display window, so changing those redraws at once,
without reading the slide again. The math is wsireader's composite
(`wr_render_composite`), so the view, navigator and thumbnails agree; tools
that read pixels (wand, Smart Outline, Find Tissue) see the composite as
shown. The Channels dock (shown when such a slide opens; View → Channels)
has, per channel, an eye to show or hide it, its color, its name and its
value under the pointer, and its display window: a slider drawn over the
channel's histogram (from the overview level), with the start and end to
type in on either side (double-click the slider for the default). Above
them: Add or Max to combine them (Max by default past seven channels, where
adding turns everything white), All / None / Reset; a row's context menu
has Show Only This Channel. The status bar shows the visible channels'
values under the pointer (the first four; all of them in its tooltip), read
from the level on screen. Each visible channel is read and kept separately,
so the dock warns when more than eight are shown. Settings are remembered
per slide, and the slide's Gallery card shows its channels as last set (the
open slide's card follows edits). Slide Info lists the channels with their bit depth, color and
what the file says of them (Leica SCN filters and exposure, DICOM optical
paths). Focal planes (Z-stacks) show the nominal plane.

`tools/make_multiplex.py` writes a large synthetic multiplex OME-TIFF (40
16-bit channels by default) for performance work, and `--channels N` shows
only the first N channels of a fluorescence slide, so `--bench tour|pan`
can be compared across channel counts.

**Slide gallery**: the Gallery lists every open slide, however it was
opened, as a card with its label image, thumbnail and name, plus how many
annotations it has saved; click a card to show that slide. With color
management on, thumbnails use the slide's ICC profile, and labels are
converted only when they carry a profile of their own. A palette icon by the
name marks a slide with an ICC profile: in color when it's applied, gray when
color management is off. File → Open takes
several slides at once, and Open Folder (Ctrl+Shift+O), or dropping a folder,
adds the folder's slides without switching the one on screen. File → Recent Slides
lists the last ten slides opened, one entry per slide (a DICOM series is one entry,
under its Gallery name, not its files). `.dzi` files and
DICOM slides count: a folder of `.dcm` files from one series is one slide, and
`.dcm` files from several slides dumped into one folder are sorted out by
Series Instance UID, one card each, named by the slide's Container Identifier.
Ctrl+PgDn / Ctrl+PgUp step through the open slides. Close a slide with the ✕ on
its card (on hover), its context menu or File → Close (Ctrl+W, the slide on
screen; the next slide in the Gallery takes its place); File → Close All
(Ctrl+Shift+W) closes them all. A card's context menu also has Slide Info (for
any open slide, not just the one on screen), Copy Path, Show in Folder and
Close Others. Open slides aren't kept between sessions unless
Preferences → Slides → Reopen is on. The Gallery is one card wide, at a fixed
width. The « on it (or Ctrl+B) slides it into a strip at the window's edge;
click the strip to bring it back.

Drag (or middle-drag) to pan, and flick to let it coast; wheel to zoom (animated,
about the cursor); Home to fit; `[` / `]` step through the 2/4/10/20/40×
objectives (also on the toolbar); View → Rotate Right / Left (Ctrl+R, Ctrl+Shift+R)
turns the view a quarter turn, remembered per slide (only the view turns: the
slide's coordinates, and so its annotations, stay as stored). MIRAX slides open
turned by their VIMSLIDE_SLIDE_ROTATION, else 90° clockwise, with the label
turned 180°, since they're stored on their side. Preferences → Slides → Label orientation
can instead detect each label's turn with a small built-in model (PaddleOCR's
PP-LCNet document orientation classifier, Apache-2.0, run by ONNX Runtime, MIT;
about 50 ms a label), falling back to the format's rule when it isn't sure. N toggles the navigator (click or drag on it
to move). F11 is full screen, Shift+F11 full screen with only the slide (no
menus, toolbars or panels), and Esc leaves either. Help → Quick Reference
(F1) lists the mouse and keyboard controls; Help → About OpenScope shows the
version, what it's built on (Qt, libwsireader, ONNX Runtime, wsiannotations,
the models), the graphics adapter, and where settings and annotations are
kept, with Copy Details for bug reports. The window size and the
arrangement of docks and toolbars (drag a dock onto another to tab them) are
remembered between runs. File → Preferences
(Ctrl+,) turns inertia and smooth zoom off, inverts the wheel (ImageScope's
direction) and sets the GPU tile cache, which is held under what the GPU
can use without stalling (on an integrated GPU, its dedicated memory: past
it the driver pages and frames take seconds). Annotation tools
are on the left toolbar (V P L A G R C F as in wsi-viewer, B for the
brushes, or 1–9; M and O for box and lasso select; I to measure; W for the
magic wand). A tool with a small
corner triangle has versions: press and hold or right-click it to pick one,
or press its key again to cycle through them. Esc cancels a shape in
progress, then clears the selection, then goes back to Select / Pan (also
the first item on the slide's right-click menu; the second is the tool used
last before the current one, with its key). Click
selects: a point or line before an area, an area's border before another
area's inside, and the smallest of the areas it's inside, so a shape under
a bigger one can still be picked; clicking again in the same spot picks the
next one down. Points and lines are drawn above areas. Ctrl+click adds or removes, Shift+drag selects everything inside a
box (Ctrl+Shift+drag adds), Ctrl+A selects all, Ctrl+Shift+I inverts the selection; Delete removes the selection
(locked annotations stay); Esc cancels.
The Layers dock shows each layer's visibility, lock, color, shape count and
total area: double-click to rename, drag to reorder, right-click for color,
lock, delete (undoable) and operations; the current (bold) layer gets new
shapes and has an opacity slider, and Move Here moves the selected shapes
into it. Classes are optional: each slide has its own class list, empty to
start, saved with its annotations; a class comes from Set Class → New
Class…, the Properties panel's Class box, or shapes that bring one in. The
app remembers each class name's color, so a class keeps its color from one
slide to the next. The Classes dock has visibility, color, counts and areas
per class (including the unclassified shapes), and a "New shapes" picker for the class new shapes get. Ctrl+1-9 set the
selected shapes' class (Ctrl+0 clears it), also under Annotations → Set
Class and on the right-click menu. A shape is drawn in its own color if it
has one, else its class's, else its layer's; a class can have no color
(its right-click menu's No Color), and its shapes then take their layer's.
When a slide with no saved annotations opens, the annotation file a
vendor's app left beside it is loaded: `<slide>.ndpa` (NDP.view),
`<stem>.xml` (ImageScope, ASAP, HALO) or `<stem>.geojson` (Annotations →
Load Files Beside Slides turns this off).
Editing, with the select tool: drag a selected shape to move it (arrow keys
nudge it 1 px, Shift 10); drag its vertex handles (every ring, holes too;
they show once you're zoomed in far enough), Shift+drag or double-click an
edge to add a vertex, Alt+click a vertex (or hover it and press Delete) to
remove it. Rectangles, squares, ellipses and circles keep their shape when
resized from their handles; Ctrl+drag edits a vertex freely. Ctrl+T puts a scale/rotate box
round the selection (Shift: keep proportions or snap to 15°; Alt: about
the center; Enter keeps, Esc puts it back). Cut, copy, paste (under the
cursor) and duplicate (Ctrl+D) use GeoJSON on the clipboard.
Box select (M) and lasso select (O) pick the shapes entirely inside (Shift
adds, Alt takes away; a click picks the shape under it). Their vertex
versions pick vertices instead, across shapes: drag one to move them all,
arrow keys nudge them, Delete removes them (a shape with every vertex
picked goes), Esc lets go. In the select tool, Shift+click a vertex handle
to add it.
Rectangle and square share the R button, circle and ellipse the C button.
Polygon, rectangle, square, ellipse, circle and freehand each have a
subtract version. In
either, Shift adds the new shape to the selected one and Alt subtracts it
(in the subtract version, Alt makes a new shape instead), so holes are a
matter of picking the subtract version and drawing; with nothing selected,
subtracting cuts the unlocked shapes of the current layer under it.
Ctrl+Shift clips the new shape to the selection. The preview turns red when
subtracting, green when adding to a shape. A freehand stroke from a selected
shape's border back to it redraws that stretch of border.
Measure (I) draws a line with a tick across each end and its length (µm
or mm, px if the slide's resolution is unknown) along it; it's a line
annotation like any other (moved, edited and saved), and the label shows
whenever there's room for it on screen.
Brush (B) paints into the selected shape (or starts a new one), the eraser
cuts holes and pieces out of it (or out of whatever is under it), and Nudge
Border pushes the selected shape's border with the circle: out when you
start inside, in when you start outside. Alt+wheel sizes the circle (in
screen pixels); Alt while painting swaps brush and eraser. Each stroke is
one undo step; Esc cancels one in progress.
Magic wand (W): click to pick the area around the click whose color is like
it, at the level on screen (so zooming in gives finer detail), within the part
of the slide on screen. Colors are compared in CIELAB (ΔE; about 2 is just
noticeable), against the clicked pixel or the average of a square around it;
Contiguous off picks every matching pixel on screen. The outline follows the
level's pixels, smoothed to about a pixel, and specks and pinholes under 3×3
pixels are dropped. Shift adds to the selected shape, Alt (or the subtract
version) cuts the picked area away, Ctrl+Shift clips it to the selection, as
with the drawing tools.
Smart outline (in the wand's flyout): click an object to outline it, with
MobileSAM (Segment Anything with a small image encoder; Apache-2.0) run by
ONNX Runtime on the CPU. Once the view stops moving it reads what's on screen
(about 1 s on an 8-core laptop, the first time plus 0.7 s to load the model);
then the outline under the pointer is shown as you move (about 60 ms each),
and a click applies it. SAM offers up to three outlines for a click; ones
covering most of the view go last, and clicking again on the same spot
replaces the outline with the next one. On the tool options bar, Prompt
chooses what SAM is asked about: Point (the object under the pointer) or
Circle (the one object containing seven points spread over a circle around
it, the center and six on its edge: steadier than one point, and a bigger
circle asks for a bigger object). The circle's size is a menu of presets
(16-512 screen px); Alt+wheel steps through them. Its detail is the view's
at 1024 pixels across, so it works best on structures with clear edges at a
zoom where they're large on screen. Modifiers work as with the wand. The
models (44 MB) go in a models folder beside the exe. They're our ONNX export
of the official weights (tools/sam_export.py), published as this repo's
models-sam-1 release under MobileSAM's Apache-2.0 license; CMake downloads
them and checks their SHA-256, or copies other exports from
OPENSCOPE_SAM_MODELS. The original SAM's bigger
encoders (ViT-B, ViT-H; the script can export them too) were tried in the
tool and gave no better outlines, at 9 s and 46 s per view.
Find Tissue (Annotations menu) outlines the tissue on the whole slide, the
glass around it, or both, as shapes of the classes "Tissue" and "Background"
(one undo step). It works on a picture of the slide 2,048 px across (4,096 at
Fine detail): pixels count as tissue when their color is far enough from the
glass's (ΔE; lightness only counts when darker, since tissue absorbs light).
The automatic threshold sits just above the glass's own variation. Gaps
narrower than "Bridge gaps" are closed, pieces under "Smallest piece" dropped,
and holes under "Fill holes" filled ("All" keeps only outer borders). Fat is
the glass's color inside its cells, so it's found by its septa, with the cells
filled as holes; large fat lobules need a larger hole size or "All". A preview
shows the result as the settings change.
Extract Region (the crop tool on the main toolbar, X) writes part of the
slide as a new slide file, as Aperio ImageScope's Extract Region does: drag a
rectangle, then pick the size (100% down to 6.25%), the format (SVS, TIFF,
OME-TIFF, COG-WSI, DICOM, DZI/SZI, BIF, IFE, or a flat JPEG, PNG or TIFF
image) and its compression, quality and tile size. Where the target can hold
the slide's own tiles, they're copied untouched (lossless) and the region
grows to the tile grid, outlined on the slide. A description goes where the
format keeps one (SVS, TIFF, COG-WSI and OME-TIFF; DICOM's Image Comments),
and the slide's ICC profile is embedded, applied (pixels converted to sRGB)
or left out, as in ImageScope. The dialog shows the estimated file size and
compression ratio, from a dry run of the choices as they change, and says
what wsitools would refuse before anything runs. Shapes in the region can go
along, moved and scaled, and appear when the new slide opens. The slide's
label, macro and thumbnail, whichever it has, can each be left out (except an
SVS's thumbnail for now: wsitools writes one into every SVS, wsitools#264).
While it runs, the dialog shows how far it is, the time so far and, once it
can tell, the time left; the finished line gives the size and how long it
took, and Details lists the wsitools command and each step with its time.
With Open When Done checked (the default, remembered), the new slide opens
once it's written; otherwise it's left alone and Open opens it. The dialog
stays open until you close it, ready for another region or format; while
another slide is shown it hides its outline and leaves out the annotations,
and both return with its slide. A flat image
opens as a one-level slide (no annotations go with it). The work is
done by wsitools (WSILabs/wsitools), whose pinned release CMake downloads and
puts beside the exe (set WSITOOLS_ROOT to use another build); the dialog's
choices come from its `capabilities --json`, and it runs with JSON progress
and can be canceled, leaving nothing behind. Waiting on wsitools: scaling a
slide by any percent (#136) and turning a MIRAX slide's pixels (#138;
OpenScope remembers to show its extract turned).
File → Convert Slide is the same dialog for the whole slide: no rectangle, no
flat images; another format, compression or size, with the same options.
Lossless there copies every level's tiles as they are. A stitched scan
(MRXS, BIF: overlapping tiles) can't be copied losslessly, which the dialog
learns from wsitools and shows; tiles TIFF can't hold (an MRXS's 340 px)
aren't offered as the tile size; and each slide written is checked to open.
Snapshot (File menu, Ctrl+Shift+S, or the camera on the main toolbar) saves
a picture of the view, as on screen, or of the whole slide at a size you
pick (each size listed with its pixels and magnification), as PNG, JPEG or
BMP by the file's extension, or copies it to the clipboard. The picture's
pixel size is always shown. It's drawn from the slide's own levels with
color management, fluorescence channels and the view's rotation as shown,
optionally with the annotations (selection highlights left out) and a scale
bar. For papers and talks the bar can be drawn as in the app, as a black or
white line with its length above and no box (as most figures do), on an
opaque white or black box, or as a plain line with no length (to put your
own label over), in any corner, at an automatic or a typed length; the
dialog says its length either way. The format is picked from a list or follows a
typed extension. Past the slide's edges the view's picture is white by
default, or dark gray (as in the app), black, or transparent (PNG only).
Whole-slide pictures are capped at 200 MP.
The tool options bar (beside the main toolbar; View → Tool Options) holds
the settings of the tools that have any, and is hidden for the rest. Brush,
eraser and nudge: the size, shown in µm too, or fixed in µm so the brush
keeps its physical size as you zoom. Point: marker shape and size. Arrow:
arrowhead size. Point and arrow style is stored with each shape (the
Properties dock edits it). Freehand: smoothing, and whether and how near the
border the pen redraws it. Rectangle, square, ellipse and circle: a fixed
size, in µm or in the slide's pixels, so a click places a shape of that size
centered on it. A square can be given by its area and a circle by its
diameter or area, e.g. a microscope's field of view. Circles and ellipses
are 128-sided polygons with exactly the area of the true shape. Magic wand:
the tolerance (ΔE), the sample (the pixel, or a 3×3, 5×5 or 9×9 average) and
Contiguous.
Settings apply at once and are remembered.
Annotations → Operations (also on the slide's right-click menu, and on a
layer's right-click menu for all of that layer's shapes; with no shapes
selected, it acts on the layers selected in the Layers dock): merge, subtract,
intersect and XOR two or more areas; fill holes; remove holes and pieces
below a size; expand / contract and ring by a distance; line to area;
simplify; split a multi-part shape, or split areas along a line; make
inverse (the slide minus the selection, as a new shape); convex hull.
Distances are in µm when the slide's resolution is known. Each is one undo
step; the result keeps the first shape's id and properties. Grayed-out
items say why in their tooltip; locked shapes are left alone.



## Tests

```
set OPENSCOPE_TEST_SLIDE=path\to\any.svs   :: for the tool tests
set WSIANNOTATIONS_CORPUS=<wsiannotations checkout>\corpus   :: optional: its fetched slides, for the NDPI offset test
set OPENSCOPE_TEST_FLUOR=a.ome.tiff;b.ome.tif   :: optional: fluorescence slides (e.g. wsireader's LuCa-7color_crop, XT375_crop)
build\test_annotations.exe
```

## License

Copyright 2026 Toby C. Cornish. The source is under the
[PolyForm Noncommercial License 1.0.0](LICENSE): free for any noncommercial
use; commercial use needs a license (see
[WSILabs licensing](https://github.com/WSILabs/.github/blob/main/LICENSING.md)).
Third-party code keeps its own license (`licenses/`). Official builds are
under the same terms as the source.
