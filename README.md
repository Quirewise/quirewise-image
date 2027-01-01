# Quirewise Image

Image provider for Quirewise: PNG, JPEG (including Adobe CMYK/YCCK), BMP, TIFF,
GIF, WebP, JP2, PSD, PSB, TGA, QOI, PNM/PAM (including the CMYK tuple type), HDR, SGI, PCX, DCM, ICO/CUR, DDS,
PFM, Sun RAS, WBMP, XBM, XPM, MNG, JNG, MIFF, EXR, FITS, CALS, VICAR,
DPX, AVS X, MTV, device-independent bitmaps (DIB), 1-bit Palm pixmaps
X Window Dumps (XWD) and DEC SIXEL graphics. PSD/PSB decode both 8-bit and 16-bit samples in RGB, CMYK
(Photoshop's inverted CMYK), Lab and grayscale colour modes; SGI and JPEG 2000 decode both
8-bit and 16-bit samples; 16-bit is reduced to 8-bit per channel
with rounding. XPM resolves the X11 colour names ImageMagick writes; MIFF
decodes 8-bit and 16-bit samples. EXR decodes HALF and FLOAT scanline images
with NONE, RLE, ZIPS, ZIP, PIZ, PXR24, B44/B44A and DWAA/DWAB compression,
including the delta/reorder predictor; the DWA path covers the chunk header and
channel rules, the static Huffman AC stream (with its run-length escape), the
zlib DC/RLE/unknown streams, the 8x8 DCT and the 709 colour transform. BMP
covers BI_RGB, BI_BITFIELDS and
BI_RLE8/BI_RLE4 streams; HDR covers both RLE and flat RGBE scanlines and
converts through the Radiance +0.5 mantissa rule with a 2.2 display
gamma; FITS decodes 2-D primary HDUs with BITPIX 8/16/32/64 and IEEE
-32/-64, applying BSCALE/BZERO and the bottom-up row order, and 3-plane
(NAXIS3=3) planar RGB cubes as DeviceRGB; CALS decodes
the 2048-byte header plus the CCITT Group 4 bilevel raster; VICAR decodes
BYTE/HALF/WORD/FULL/REAL rasters with BSQ/BIL/BIP band order; DPX decodes
8/16-bit, 10-bit packed and 12-bit RGB/RGBA and luminance (descriptor 6)
image elements; TIFF covers striped and tiled layouts with the
NONE/PackBits/LZW/Deflate/JPEG and CCITT Group 3 (1D and 2D)/Group 4 compressions,
exposes every page of multi-page files (page ranges work),
with 8/16-bit unsigned or 16/32/64-bit IEEE float samples (predictors 1, 2 and
the floating-point predictor 3), including CMYK (photometric 5) and
CMYK JPEG-in-TIFF (4-component JPEG without an Adobe marker); DDS covers uncompressed RGB and the DXT1/DXT3/DXT5/BC4/BC5 block formats;
DICOM decodes native pixel data as well as encapsulated JPEG, JPEG 2000
and RLE transfer syntaxes, exposing every frame of multi-frame files
(native frames by offset, encapsulated frames split by the basic offset
table when present and one fragment per frame otherwise);
GIF animations expose every frame as a composed screen canvas (partial frames,
transparency and disposal background/previous; page ranges work); APNG animation frames
are composed (canvas offsets, blend SOURCE/OVER, dispose NONE/BACKGROUND/
PREVIOUS) and WebP animations expose one composed page per frame;
PCX and Sun RAS cover 1-bit bilevel (0 = white, matching ImageMagick) as well
as 4/8-bit indexed and 24-bit direct pixels;
ICO/CUR pick the largest entry.

62 read formats, 22 write targets (PNG, BMP, TIFF, JPEG, WebP, TGA, QOI, PPM,
GIF, HDR, SGI, PCX, PAM, MTV, AVS, DDS, farbfeld, AAI, Sun RAS, MIFF, AVIF,
HEIC).

All codecs are first-party implementations with no bundled third-party
decoder. PNG, JPEG, JPEG 2000, TIFF, WebP, JPEG XL, HEIF (AVIF/HEIC), BMP/DIB,
ICO/CUR, PNM, QOI, TGA and GIF are consumed from their standalone Quirewise
packages through public headers (see the package sections below); ICNS moved to
`quirewise-icns` and remains unwired/direct-only. Remaining package and format
notes:

- **AVIF** (AV1 intra, 8-bit): decode 8-bit 4:2:0/4:4:4 still images through
  `quirewise-heif` -> `quirewise-av1`; `irot`/`imir`/integral `clap` transforms
  are applied. Image writes lossless AVIF (AV1 qindex 0, 4:4:4 identity) so
  RGB24 round-trips byte-exactly. 10/12-bit, profile 2, 4:2:2, monochrome,
  multi-tile, super-resolution and inter frames are rejected as `UNSUPPORTED`.
- **HEIC** (HEVC intra, 8-bit): decode 8-bit 4:2:0 still images (including
  `irot`/`imir`/integral `clap`) through `quirewise-heif` -> `quirewise-hevc`;
  Image writes 8-bit 4:2:0 lossy HEIC at QP 26. Odd or sub-8 dimensions are
  edge-padded to an even coded grid of at least 8x8 with a `clap` restoring the
  original visible size. 10/12-bit, 4:4:4, 4:2:2, monochrome, P/B slices,
  multi-slice containers, tiles and lossless HEVC are rejected.
- **JPEG XL** (lossless Modular subset): container probe, ANS decoder,
  histograms and modular channel decoding; general VarDCT streams are not
  implemented yet.

The provider registers `avif`, `heic` and `jxl` format ids, the
`.avif`/`.heic`/`.heif`/`.hif`/`.jxl` extensions and the `ftyp`/`FF 0A` magic
rules, so `quirewise read` and `convert` reach them without `--format`. WebP is
registered with its `.webp` extension and `RIFF/WEBP` signature.

CMake target: `Quirewise::Image`
Public headers: `quirewise/image/image.h`, `quirewise/image/pixels.h`,
`quirewise/image/build.h`, `quirewise/image/adapter.h`

## Build profiles and adapter declarations (M8-A2)

`QUIREWISE_IMAGE_PROFILE` selects `Minimal`, `Basic`, `Standard`,
`Professional`, `Full` (the default) or `Custom` with an explicit
`QUIREWISE_IMAGE_FORMATS` list / per-format switches. Disabled formats and
their codec packages are not searched, linked, registered or advertised.
`quirewise/image/build.h` reports the compiled profile/formats/targets at
runtime, and `quirewise/image/adapter.h` declares each adapter's probe,
variants, metadata, region decode, sequence, write target, native-payload and
limit policy. Content detection wins over an explicit hint, which wins over
the filename suffix; conflicting hints/suffixes are reported as warnings. See
[docs/build-profiles.md](docs/build-profiles.md) for the exact profiles,
dependency closure, diagnostics, native-payload boundary and ALG3 scan
integration boundary.

## Source layout, registry and capabilities

The implementation is split into explicit boundaries: `src/provider` (Core
provider bridge), `src/registry` (single source of truth for readable
formats, filename extensions, content signatures, write targets, MIME types
and the ordered read-codec table), `src/reader`, `src/writer`, `src/sequence`,
`src/adapters` (standalone PNG/JPEG/JP2/TIFF/WebP/JXL/BMP/ICO/PNM/QOI/TGA/GIF package bridges),
`src/processing` (private Gray8 scan-correction helpers, not
installed), `src/formats/<family>/` (remaining in-tree codecs grouped by
format family: `apng`, `dcx`, `dicom`, `psd`, `exr`, `misc`) and
`src/formats/image` (unregistered assets and shared encoder prototypes).
Sources are listed
explicitly in `cmake/sources.cmake`; no source
globbing is used. See [docs/source-layout.md](docs/source-layout.md) for the
full mapping, build steps and pending codec migrations,
[docs/format-families.md](docs/format-families.md) for the family layout,
multi-page/frame/layer index semantics and scan-correction policy, and
[docs/capabilities.md](docs/capabilities.md) for the registry-aligned
capability statement and extension roadmap.

- **62 registered read formats / 22 write targets**. The HEIF migration appends the `avif`
  and `heic` targets (and `QWIMAGE_ENCODE_AVIF`/`QWIMAGE_ENCODE_HEIC` at the
  end of the public enum) while keeping the original 20 values and `ABI 1`
  unchanged. The registry—not the old `image_name.c` table—drives extension
  hints (`qwimage_pixels_name_is_supported`).
- **Detection fixes**: common no-ID/no-colormap TGA headers are detected as
  `tga` instead of colliding with the 4-byte CUR signature; the public probe now
  agrees with the registry for DCX and the other previously missing formats;
  XWD, MATLAB and ImageMagick-TXT gain content signatures. Extension hints were
  added for `avs`, `mtv`, `xwd`, `sixel`, `imtxt`, `viff`, `otb` and `mat`
  (plus aliases `j2c/jpf/jpx`, `dicom`, `farbfeld`).
- **Unregistered assets** (none are counted as supported): `raw` stays
  signature-only recognition with a placeholder decoder and is not advertised;
  `xcf`/`pic` decoders stay reachable through `pixels.h` decode but are neither
  registered nor probed (XCF has one crafted in-memory tile test; PIC has no
  fixture); `icns` moved to the standalone `quirewise-icns` package (unwired,
  direct probes only); the pure `pcd` placeholder was removed.
- The in-tree TIFF implementation was replaced by the standalone
  `quirewise-tiff` package (see the TIFF section below). The in-tree WebP and
  JPEG XL codecs, their white-box tests and the JXL encode placeholder were
  removed after the standalone packages (`quirewise-webp` 1.0.0,
  `quirewise-jxl` 0.9.0) passed equivalence and installation-consumer suites;
  Image links `Quirewise::Webp` and `Quirewise::Jxl`. AV1, HEVC and the HEIF
  container were removed after the AVIF/HEIC paths moved to `quirewise-heif`;
  the dead AVIF/HEIC encode placeholders and the unreferenced `codec_bits`
  helper were deleted. The only remaining placeholder is the RAW decoder.

## HEIF codec (AVIF and HEIC)

AVIF and HEIC decode and encode are delegated to the standalone
`quirewise-heif` package through its public header `quirewise/heif/heif.h`
(linked as `Quirewise::HeifStatic` in static builds and `Quirewise::Heif` in
shared builds). Image keeps only `src/adapters/heif_adapter.c`:

- the read-codec entries `avif` and `heic` select the HEIF package's explicit
  `qwheif_decode_avif()` / `qwheif_decode_heic()` entry points, so the
  container's primary item decides the engine (AVIF -> quirewise-av1, HEIC ->
  quirewise-hevc) and a mismatched container is rejected;
- HEIF statuses map to `QwStatus`: malformed/truncated/structural errors ->
  `FORMAT`, unsupported items/bit depths/codec subsets -> `UNSUPPORTED`,
  limits -> `RESOURCE_LIMIT`, argument errors -> `INVALID_ARGUMENT`;
- the 15 independent `irot`/`imir`/`clap` fixtures decode to their expected
  transformed RGB24; provider reads expose the transformed pixel dimensions;
- Image writes AVIF (lossless) and HEIC (4:2:0 lossy QP 26) and reads them
  back; `GRAY8` is expanded to RGB24 first, `RGBA32` is rejected as
  `UNSUPPORTED` for both targets;
- decoding keeps Image's resource ceilings (32768 per dimension, 20,000,000
  pixels) instead of the HEIF package's smaller defaults.

Building Image requires the installed `QuirewiseHeif` 0.1 package plus its
dependencies `QuirewiseAv1` 0.1 and `quirewise-hevc` 0.1 on
`CMAKE_PREFIX_PATH` (the HEIF, AV1 and HEVC DLLs are runtime dependencies of a
shared Image build). The removed in-tree AV1/HEVC/HEIF sources are listed in
`docs/source-layout.md`; the 14 AVIF/HEIC fixtures remain in
`tests/data/formats/`, and the HEIF orientation/negative/YUV corpora are under
`tests/data/heif/`.

## PNG codec

Static PNG decoding and encoding are delegated to the standalone
`quirewise-png` package through its public header `quirewise/png/png.h`
(linked as `Quirewise::Png`). Image keeps only a thin adapter
(`qwimage_png_probe` / `qwimage_png_dimensions` / `qwimage_png_decode_page`)
and maps results through the public `QwImagePixels` contract:

- **Decode**: colour types 0/2/3/4/6, bit depths 1/2/4/8/16, Adam7, tRNS for
  gray/RGB/palette. Alpha-bearing PNGs (colour types 4/6 and tRNS) become
  straight `QWIMAGE_PIXEL_RGBA32`; PNG decoding never composites onto white.
  16-bit samples are rounded to 8 bits (the previous Image rule).
- **Encode**: `QWIMAGE_PIXEL_GRAY8`/`RGB24`/`RGBA32` to PNG; RGBA32 is written
  as colour type 6 with straight alpha. RGBA32 is also accepted by the WebP
  target; every other target still rejects RGBA32 with
  `QW_STATUS_ERR_UNSUPPORTED`.
- **Provider**: a single transparent PNG keeps its original PNG bytes;
  multi-page APNG pages are re-encoded as PNG preserving RGBA32 when the page
  is RGBA. Scaled-page raster output still composites onto the white canvas
  (legacy PDF/raster policy, not the PNG decode path).

### PNG extension roadmap / 后续扩展清单（未支持/未实现特性）

The following are **not** claimed as supported by the PNG path here:

- **APNG**: frame composition is implemented (local `fcTL` frames,
  multiple `fdAT` chunks, canvas offsets, blend/dispose, one provider page per
  frame; see the multi-frame section below).  APNG chunk validation/frame
  control/per-frame PNG assembly is delegated to the standalone
  quirewise-png `qwpng_apng_*` API; Image keeps sequence scheduling and
  composition.  APNG writing is not exposed through Image yet (the standalone
  PNG writer exists); frame delay/loop are not exposed through the public/IR
  surface.
- **Transparent PNG → PDF write-back (SMask)**: belongs to the CLI integration work; the
  PDF write path keeps its own PDF-specific soft-mask / bilevel / PDF-A logic.
- **Colour-space/HDR chunks** (`cHRM`, `gAMA`, `iCCP`, `sBIT`, `sRGB`, `cICP`,
  `mDCV`, `cLLI`): no colour management or metadata exposure.
- **Metadata chunks** (`tEXt`, `zTXt`, `iTXt`, `bKGD`, `hIST`, `pHYs`, `sPLT`,
  `eXIf`, `tIME`): not exposed.
- **16-bit output**: Image pixels are 8-bit per channel; 16-bit PNG samples
  are rounded to 8 bits.
- **Encoder options**: no filter selection, palette/16-bit/interlaced output,
  multiple IDAT or ancillary chunk writing.
- **Streaming/incremental** PNG decode and per-chunk diagnostics.

The complete standard-referenced list (with priorities) lives in the
`quirewise-png` README "Extension roadmap (后续扩展清单)" section.

## TIFF codec, multi-page indexes and format families

TIFF/BigTIFF decoding and encoding are delegated to the standalone
`quirewise-tiff` package through its public header `quirewise/tiff/tiff.h`
(linked as `Quirewise::Tiff`). Image keeps only a thin adapter
(`src/adapters/tiff_adapter.c`); the previous in-tree reader/writer
(`tiff_parse.c`, `tiff_decode.c`, the TIFF block of `image_encode.c`) was
removed after the package passed the equivalence and negative-path suites:

- **Decode**: classic TIFF/BigTIFF, little and big endian, IFD chains,
  strips/tiles, NONE/PackBits/LZW/Deflate(8, 32946)/CCITT G3 1D+2D/G4/
  JPEG(6, 7, including JPEGTables and CMYK+JPEG), predictors 1/2/3,
  FillOrder 1/2, 1/2/4/8/16/32-bit integer and 16/32/64-bit float samples,
  grayscale/RGB/palette/CMYK/YCbCr, Orientation 1–8, and alpha composited over
  white. Output is upright 8-bit `GRAY8` or `RGB24`. The alpha formula is the
  historical Image rule preserved by the TIFF package: `ExtraSamples=1` (associated) uses
  `(color*alpha + 255*(255-alpha) + 127)/255`; `ExtraSamples=2` (unassociated)
  uses `color + (255-alpha)` clamped to 255 (a white margin, not standard
  blending). TIFF never emits straight `RGBA32`.
- **Multi-page**: page index = IFD chain order `0 .. page_count-1`; every page
  has its own dimensions/orientation and is decoded independently. Provider
  reads expose each page as a PNG block in the same order and clamp page
  ranges at the ends (inherited provider behaviour). Out-of-range page/frame
  indexes return `QW_STATUS_ERR_INVALID_ARGUMENT`; cyclic/corrupt chains return
  `QW_STATUS_ERR_FORMAT` for every page (stricter than the removed decoder,
  which decoded page 0 of a cyclic chain).
- **Errors**: bad/truncated headers, directories and strip tables report
  `FORMAT`; corrupt compressed strips report `DECODE`; unsupported subsets
  (`PlanarConfiguration=2`, unknown compression, 12-bit samples, …) report
  `UNSUPPORTED`; resource ceilings report `RESOURCE_LIMIT`. Failed decodes
  never leave pixels behind.
- **Write**: `QWIMAGE_ENCODE_TIFF` keeps the historical defaults — classic
  little-endian TIFF, one strip, Deflate (tag 8) when it shrinks the strip,
  otherwise NONE, 8-bit `GRAY8`/`RGB24`. `RGBA32` is rejected with
`UNSUPPORTED` (alpha writing is not supported). The TIFF package's format-specific
  limits apply (dimension ≤ 32768, pixels ≤ 20,000,000 →
  `RESOURCE_LIMIT`). Multi-page writing is available directly through
  `qwtiff_encode_pages()`; Image's public encode API currently writes one
  static page, and multi-page files produced by the TIFF package read back through Image
  (both pages, both endiannesses, visible in `image_tiff_adapter_test`).
- **Detection**: the registry magic table includes the BigTIFF signatures
  (`II+\0`, `MM\0+`) so provider routing works without a filename or format
  hint; the 62 registered formats / 22 write targets / 80 extension hints are
  unchanged.
- **Unsupported / extension backlog**: JPEG write, alpha/palette/CMYK/YCbCr/
  float write, PlanarConfiguration=2, 12-bit read, 16-bit output decode API,
  SubIFD/EXR-like metadata, ICC, JPEG arithmetic/12-bit/lossless, tiles with
  CCITT/low bit depths, and large-file limits. The authoritative backlog is
  `quirewise-tiff` `docs/capabilities.md` §6 (X01–X21); none of these are
  counted as supported here.

Format families are grouped under `src/formats/` (`gif`, `apng`, `dcx`,
`dicom`, `psd`, `exr`, `tga`, `qoi`, `pnm`, `misc`) without changing
behaviour. GIF uses animation frame indexes of the composed screen canvas
(partial frames, transparency, disposal background/previous);
APNG uses composed animation frame indexes; DICOM uses frame indexes;
DCX uses page indexes; PSD/PSB index 0 is the composite and `1..N` are layers;
all other formats expose one image. Full semantics are in
The M7 Legacy Gray8 scan-correction helpers (src/processing/) and the Legacy
backend are retired: they are no longer built or duplicated (the whole M7
baseline remains the fallback). The public quirewise/image/scan.h session
(src/scan, QUIREWISE_IMAGE_SCAN_BACKEND=Vision, default) is built and
installed; Off or ENABLE_SCAN=OFF omits it and never links Vision. Image owns
snapshots/previews/apply/undo/budgets while Vision detects and ImgProc applies
pixels. Apply admission may evict the oldest inactive snapshots (never the
original, current or current undo chain) to satisfy max_bytes/max_snapshots;
previews are read-only and never evict, and qwimage_scan_preview_split
preflights its full peak before allocating. ImgProc is always linked for the
public pixel transforms (quirewise/image/transform.h, ALG3 Image Phase A);
Vision is linked only by the Vision scan backend, which also installs scan.h.

The public `quirewise/image/edit.h` project surface (ALG3 Image Phase B slice
B0) lets Image own the immutable project state: canvas, RGBA resources,
placements in paint order, shared-resource references, snapshots and undo.
It provides create-from-RGBA, immutable snapshots with instance iteration and
borrowed read-only rasters, duplicate (shared resource), per-instance
grayscale, quarter-turn rotation through ImgProc, crop, legacy-mapped
rational scale, undo, a parts builder for IR/project loaders and
provenance-aware RGBA creation. SDK project APIs now delegate to this module
(slice B1b); arbitrary-angle rotation is exposed as
`qwimage_edit_rotate_angle()` (slice B2) and resamples through ImgProc.

## WebP codec

WebP decoding, static lossless encoding and animated-frame compositing are
delegated to the standalone `quirewise-webp` package through its public header
`quirewise/webp/webp.h` (linked as `Quirewise::Webp`). The in-tree WebP
decoder (parser, VP8, VP8L, ALPH, encoder) and the duplicated animation
compositor were removed; Image keeps `src/adapters/webp_adapter.c` and the
sequence hooks in `src/sequence/image_webp_animation.c` (which still expose the
internal `qwimage_webp_animation_*` API as a thin adapter over
`qwwebp_animation_*`).

- **Decode (still)**: VP8 key frame, VP8L lossless and ALPH over 8-bit. Alpha
  is preserved: transparent stills become straight `QWIMAGE_PIXEL_RGBA32`
  (never composited to white); opaque stills are `QWIMAGE_PIXEL_RGB24`.
  Animated containers are rejected with `UNSUPPORTED` by the still verb so no
  frame is silently dropped.
- **Encode**: lossless VP8L from `GRAY8`, `RGB24` or `RGBA32` (alpha preserved
  when the input carries non-opaque pixels). No lossy or animated encoding.
- **Animation hooks**: canvas size, frame count, per-frame rectangle/duration/
  codec/blend/dispose/has-alpha, loop count and background are exposed through
  `image_sequence.h`; `read()` returns the legacy RGB24-over-white snapshot and
  `read_rgba()` the straight RGBA32 canvas. Composition (background fill,
  dispose, alpha blending) is already applied by the package.
- **Provider and frame API**: `frame_count` reports the ANMF frame count
  and `decode_frame(i)` returns the composited canvas in display order
  (`RGBA32` when any composited pixel is non-opaque, `RGB24` otherwise); the
  provider exposes one Fixed page per frame with
  `metadata.page_count == fixed.page_count` and fails instead of dropping a
  page. The still decode verb keeps returning `UNSUPPORTED` for animated
  containers. No old animation code is kept to fake this capability.

### WebP extension roadmap / 后续扩展清单（未支持/未实现特性）

- **Lossy VP8 encoding** and **animation/metadata/colour-profile writing**:
  no API in `quirewise-webp`; not supported.
- **VP8 inter frames**, 10/12-bit VP8, YUV output, ICC colour management:
  not supported; ICCP/EXIF/XMP payloads are presence-only.
- **Animation provider exposure**: frame count/frame access and provider pages
  are implemented; frame duration/loop/background metadata in the document IR
  is still open (Core IR has no duration fields).
- **Backward-compatible white compositing**: only the legacy animation
  `read()` hook returns RGB24 over white; the still and RGBA paths preserve
  transparency.

## JPEG XL codec

JPEG XL decode is delegated to the standalone `quirewise-jxl` package through
its public header `quirewise/jxl/jxl.h` (linked as `Quirewise::Jxl`). The
in-tree `jxl_*.{c,h}` decoder and the `qwimage_jxl_encode_page` `-5`
placeholder were removed, together with `codec_bits` references from JXL
(the helper itself was deleted once the AV1/HEVC in-tree sources were gone).

- **Decode**: lossless Modular subset, bare codestream or `jxlc`/`jxlp`
  container, ANS and prefix entropy bundles, 8-bit output as `RGB24`
  (grayscale replicated; >8-bit samples scaled down by the package rule).
  Image's pixel contract is 8-bit, so the package's native
  GRAY8/GRAY16/RGB16 output is not exposed through `QwImagePixels`.
- **Explicitly rejected** (`UNSUPPORTED`): VarDCT/lossy, alpha or any extra
  channels, ICC/XYB, LZ77, palette/squeeze, weighted or unverified predictors,
  MA property 8/15+, RCT other than 0/26, multi-group/multi-pass, animation/
  preview, crops, blends, loop filter, orientation other than 1. Malformed or
  truncated input reports `FORMAT`. Nothing is guessed or silently mis-decoded.
- **Write target**: Image keeps its 20-target write table; there is no
  `QwImageEncodeFormat` value for JPEG XL. The package's real lossless Modular
  encoder is available through `quirewise/jxl/jxl.h`, and its output decodes
  through Image; adding an Image JXL write target is a decision for a future ABI version.

### JPEG XL extension roadmap / 后续扩展清单（未支持/未实现特性）

- **VarDCT / lossy**, **alpha/extra channels**, **animation/preview**,
  **multi-group / multi-pass**, **palette/squeeze**, **weighted predictors**
  and **MA property 8/15+**, **ICC/XYB**, **crop/blend**, **loop filter** and
  **orientation != 1**: rejected until the package implements them (see
  `quirewise-jxl` `docs/capabilities.md`).
- **10/12-bit decode** and an **independent 16-bit input fixture**: package
  paths exist/tested only via self-produced streams; not exposed by Image's
  8-bit output.
- **Image write target** for JXL (container output, lossy, etc.): not part of
  this ABI.

## Pixel adapter and sampling boundary

Generic 8-bit pixel algorithms are owned by the standalone `quirewise-pixel`
package (Quirewise Pixel) and consumed through its public header
`quirewise/pixel/pixel.h` (linked as `Quirewise::Pixel`). Image keeps a
private adapter (`src/image_pixel_adapter.c`,
`src/internal/image_pixel_adapter.h`; not installed) that maps the public
`QwImagePixels` contract onto Quirewise Pixel:

- **Storage**: `GRAY8`/`RGB24`/`RGBA32` (straight) map 1:1 to Quirewise Pixel's
  `GRAY8`/`RGB24`/`RGBA32`; row-major top-down, arbitrary input stride, tight
  row padding ignored, adapter outputs tightly packed. Image never stores
  premultiplied pixels; Quirewise Pixel filters and composites in premultiplied space
  internally and returns straight output. Alpha is never dropped silently:
  alpha-bearing sources cannot be reduced to `GRAY8`/`RGB24` unless every
  pixel is opaque, and sampling an alpha source to a non-alpha destination is
  `QW_STATUS_ERR_UNSUPPORTED`.
- **Sampling policies**: `EQUIVALENT` maps to Quirewise Pixel `AREA`
  (exact axis-aligned box, rotated/sheared adaptive supersampling, transparent
  outside), which is the equivalent of the PDF raster baseline's general
  `pdf_resample.c` path; `BILINEAR` is a single point-bilinear sample for
  interior magnification only (not a drop-in: hard edges/minification
  differ); `NEAREST` matches exact 1:1/aligned nearest sampling. The adapter
  test verifies hand-computed semi-transparent edges, rotation, shear/tilt,
  up/downscaling, large strides and full-page/band seams (no black/white
  fringes).
- **Policy boundaries**: path coverage, text hinting, PDF transparency groups
  and soft-mask semantics stay with the PDF/SDK layer; scan correction and
  codec-specific white compositing stay in their Image owners. The adapter
  exposes `flatten_white` for the legacy page-raster policy and `composite`
  (source-over, offset, opacity) for sequence/frame composition. For the PDF
  raster integration the device-space placement in `pdf_raster_path.c`
  (`ex/ey/ax/ay/bx/by`, `det`) maps to the adapter affine with
  `m00 = W*by/det`, `m01 = -W*bx/det`, `m02 = W*(bx*ey - by*ex)/det`,
  `m10 = H*ay/det`, `m11 = -H*ax/det`, `m12 = H - H*(ay*ex - ax*ey)/det`
  (source samples top-down, `u = s`, `v = 1 - t`).
- **Not implemented / extension list**: sampling modes beyond nearest,
  bilinear and area (bicubic/Lanczos and other kernels), 16-bit/high-bit-depth
  pixels, YUV/CMYK/planar/subsampled sources, ICC/colour management,
  non-source-over PDF blend modes, mirrored/wrapped edge modes, and any PDF
  path-coverage/hinting/soft-mask/transparency-group semantics. Behaviour
  changes to the legacy page-raster path or PDF raster integration belong to
  the layering, multi-frame and PDF raster workstreams and are evaluated on
  the sampling baseline (87/87) and the raster baselines (76/76).

## Multi-frame composition and index semantics

`qwimage_pixels_frame_count()`/`qwimage_pixels_decode_frame()` and the
provider expose the same index domains; index 0 is the default image except
for animated WebP (which has no separate default still image):

| Input | `frame_count` | Index 0 | Index 1..N-1 |
| --- | --- | --- | --- |
| APNG | `acTL num_frames` (must equal the `fcTL` count) | animation frame 0 (= default image when the first `fcTL` precedes `IDAT`) | composed animation frames |
| animated WebP | ANMF frame count | first displayed frame | composed frames |
| multi-page TIFF | IFD chain length | first page | IFD chain order |
| GIF | frame count | default image / frame 0 | composed screen canvas (disposal 2/3 supported); timing via `qwimage_pixels_animation_timing` |
| DICOM | frame count | frame 0 | frame number order |
| DCX | page count | page 0 | page order |
| PSD/PSB | `1 + layer_count` | composite | layer `index - 1` |
| everything else | 1 | the image | out of range |

- **APNG**: all IDAT/fdAT chunks of a frame are assembled before
  decoding; frames are composed onto a transparent canvas at their `fcTL`
  offsets with blend SOURCE/OVER and dispose NONE/BACKGROUND/PREVIOUS.
  Straight alpha is preserved (straight RGBA32 output when the container or
  composed canvas carries alpha). `acTL num_frames` mismatch, missing frame
  data, bad sequence numbers or bad CRCs are errors, never a one-page success;
  the provider fails instead of silently dropping a page. Limits: canvas
  ≤ 32768 per side, ≤ 20,000,000 pixels, ≤ 80,000,000 bytes, ≤ 4096 frames and
  ≤ 1,000,000,000 total frame pixels. When the first `fcTL` follows `IDAT`,
  `qwimage_pixels_decode()` keeps returning the static PNG default image and
  `decode_frame(0)` is the first animation frame. The baseline APNG failure samples reduced
  to `tests/data/formats/apng_2x1_2frame_{1,2}fdat.apng`: frame 1 is the
  2×1 red+blue canvas for both chunk splits.
- **WebP animation**: `frame_count` and indexed frames are wired through
  the WebP package compositor; the still verb still returns `UNSUPPORTED` for animated
  containers. Frame durations/loop/background are available through the
  internal `image_sequence.h` hooks (VP8 3 frames 100/120/140 ms; VP8L 11
  frames 100 ms) but are not yet in the Core document IR.
- **GIF**: animation frames are composed on the logical screen canvas with
  partial-frame offsets, transparency and disposal 2/3; timing is queried
  through `qwimage_pixels_animation_timing` (GIF/APNG/animated WebP).
  `qwimage_pixels_encode_gif_animation()` writes same-size GRAY8/RGB24
  frames as a full-canvas GIF89a with a fixed global palette, per-frame
  centisecond delays and NETSCAPE2.0 loop count; the still encode targets
  remain unchanged.
- **Tests**: `image_apng_compose_test`, `image_webp_animation_provider_test`
  `image_gif_compose_test` and `image_frame_index_test` cover the above,
  including GIF animation encode round-trip, order/reverse/skip
  access, transparency, out-of-range indexes, corrupt data, resource ceilings
  and provider page consistency.

## Build

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON `
  -DQUIREWISE_CORE_SOURCE_DIR=../quirewise-core `
  -DQUIREWISE_TYPES_SOURCE_DIR=../quirewise-types `
  -DQUIREWISE_DEFLATE_SOURCE_DIR=../quirewise-deflate `
  -DQUIREWISE_LZMA_SOURCE_DIR=../quirewise-lzma `
  -DQUIREWISE_CCITT_SOURCE_DIR=../quirewise-ccitt `
  -DQUIREWISE_BZIP2_SOURCE_DIR=../quirewise-bzip2 `
  -DQUIREWISE_PNG_SOURCE_DIR=../quirewise-png `
  -DQUIREWISE_JPEG_SOURCE_DIR=../quirewise-jpeg `
  -DQUIREWISE_JP2_SOURCE_DIR=../quirewise-jp2 `
  -DQUIREWISE_TIFF_SOURCE_DIR=../quirewise-tiff `
  -DQUIREWISE_WEBP_SOURCE_DIR=../quirewise-webp `
  -DQUIREWISE_JXL_SOURCE_DIR=../quirewise-jxl `
  -DQUIREWISE_PIXEL_SOURCE_DIR=../quirewise-pixel `
  -DCMAKE_PREFIX_PATH="<installed-av1-hevc-heif-prefix>"
cmake --build build
ctest --test-dir build --output-on-failure
cmake --install build --prefix ../install
```

The HEIF, AV1 and HEVC packages are consumed only as installed CMake packages
(there is no `QUIREWISE_HEIF_SOURCE_DIR`); build and install them into a shared
prefix first. Image can also be built entirely from installed dependency
packages (the release workflow): omit the `*_SOURCE_DIR` switches and point
`CMAKE_PREFIX_PATH` at the prefix containing all sixteen packages. The
`*_SOURCE_DIR` switches are convenience build-from-source options for the nine
base packages and the four statically linked standalone packages
(Pixel, Webp, Jxl, Tiff); the `find_package` path is what installed consumers
exercise.

## Using the installed package

Image installs the library (`libquirewise_image.a` or the platform shared
library), the two public headers and the `QuirewiseImage` CMake package. The
package's `find_dependency` list is: Core, Types, Deflate, Lzma, Ccitt, Bzip2,
Png, Jpeg, Jp2, Tiff, Webp, Jxl, Pixel and Heif. `QuirewiseHeif` itself
requires `QuirewiseAv1` and `quirewise-hevc`, so a consuming prefix must
contain all sixteen packages.

```cmake
find_package(QuirewiseImage CONFIG REQUIRED)
add_executable(app main.c)
target_link_libraries(app PRIVATE Quirewise::Image)
```

```c
#include <quirewise/image/image.h>   /* provider surface */
#include <quirewise/image/pixels.h>  /* QwImagePixels contract */
```

Only `Quirewise::Image` needs to be linked; the dependency targets and public
headers are reached through the installed package. Private headers under
`src/` are never installed. A shared Image DLL additionally needs the HEIF,
AV1 and HEVC DLLs (`libquirewise_heif.dll`, `libquirewise-av1.dll`,
`libquirewise_hevc.dll` on Windows) on the runtime search path; the remaining
codec packages are bundled statically into it. `examples/minimal_consumer.c`
is a minimal public-header-only probe/decode/encode/release example.

When a Fixed page is not a single image covering the page at 1:1, the image
targets rasterize the page instead: images are composited onto a white canvas
at the page size with nearest-neighbour upscaling and bilinear downscaling,
honouring the page rotation (text is not drawn).

Part of the Quirewise 16-package source tree. See the workspace README for the full build and release instructions.

## Streaming regions (M7)

For viewing large images without a full-frame buffer, `pixels.h` provides a
positional streaming API with a non-allocating cost plan and a reusable
session: `qwimage_pixels_stream_plan_from()`,
`qwimage_pixels_stream_session_create()/decode()/release()` and the
stateless `qwimage_pixels_decode_stream_from()`.  Native paths cover PNG
(checkpointed sequential scan for non-interlaced, seven-pass constant-memory
scan for Adam7), JPEG baseline (package MCU-row scan), BMP
24/32-bit `BI_RGB` (direct row seek) and TIFF/BigTIFF strips/tiles; other
layouts return an explicit fallback instead of a silent full decode.
Cost fields, sampling/tie rules, budgets, cancellation, alpha semantics and
limits (no ICC/gamma transform; animated PNG fallback; no Adam7 checkpoint
reuse yet; JPEG progressive pending) are specified in
[docs/streaming.md](docs/streaming.md).

## Native 16-bit precision, metadata and APNG write

Additive headers `quirewise/image/precision.h` (host-endian 16-bit raster,
lossless 16-bit rotate/crop edit session with undo and retained original,
explicit down-conversion report for the legacy 8-bit decode),
`quirewise/image/metadata.h` (ICC/gAMA/cHRM/sBIT/sRGB/cICP/HDR/text metadata
read, authorized removal and chunk-preserving embed, plus PNG encode helpers)
and `quirewise/image/apng_write.h` (8-bit and 16-bit APNG write scheduling
delegated to `quirewise-png`) extend the 8-bit contract without changing it.
Format rules remain in `quirewise-png`; colour management (ICC/gamma/HDR
transforms) is not applied.  Details and limits are in
[docs/precision-and-metadata.md](docs/precision-and-metadata.md).
