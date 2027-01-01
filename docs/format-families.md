# Format families, multi-page indexes and scan processing

This document records the format-family layout of the in-tree codecs and the
multi-frame work, the
multi-page / frame / layer index semantics that Image exposes to the
provider and the public pixel API, and the scan-correction module. It complements
[source-layout.md](source-layout.md) (module boundaries and pending
migrations) and [capabilities.md](capabilities.md) (what is actually
supported).

## 1. Family directories

The codecs owned by Image live in family directories under `src/formats/`.
The move out of the flat `src/formats/image/` directory changed no
behaviour; `cmake/sources.cmake` lists every file explicitly.

| Directory | Formats / files | Index domain exposed by `frame_count` / `decode_frame` | Notes |
| --- | --- | --- | --- |
| `src/formats/gif/` | `gif_codec.c`, `gif_encode.c` | animation frame index `0..frame_count-1` | Frames are decoded against the screen background without cross-frame composition or disposal; write is single-frame GIF. Cross-frame GIF composition/disposal remains an extension backlog item; index semantics are documented below. |
| `src/formats/apng/` | `apng_codec.c` | animation frame index `0..acTL num_frames-1` | Composes: assembles all IDAT/fdAT chunks per frame, composes at canvas offsets with blend SOURCE/OVER and dispose NONE/BACKGROUND/PREVIOUS, preserves straight alpha, validates acTL/fcTL counts and sequence numbers, and rejects inconsistent/truncated/oversized inputs. Static PNG (default image) is handled by the `quirewise-png` adapter. |
| `src/formats/dcx/` | `dcx_codec.c` | page index `0..page_count-1` | Multi-page PCX containers; read only. |
| `src/formats/dicom/` | `dcm_codec.c` | DICOM frame index `0..frame_count-1` | Native and encapsulated (JPEG, JPEG 2000, RLE) transfer syntaxes; native frames by offset, encapsulated frames by basic offset table or one fragment per frame; read only. |
| `src/formats/psd/` | `psb_codec.c` (PSD + PSB) | `0` = composite image, `1..layer_count` = layers | 8/16-bit RGB, Photoshop-inverted CMYK, Lab, grey; ZIP and other compressions; read only. Layer masks/effects are not exposed beyond the layer pixels. |
| `src/formats/exr/` | `exr_codec.c`, `exr_dwa.c`, `exr_piz.c` | single image (index 0) | Scanline HALF/FLOAT only; NONE/RLE/ZIPS/ZIP/PIZ/PXR24/B44/B44A/DWA/DWAB; read only. |
| `src/adapters/` | `pnm_adapter.c`, `qoi_adapter.c`, `tga_adapter.c` | single image (index 0) | Standalone `quirewise-pnm`, `quirewise-qoi` and `quirewise-tga` packages replaced the in-tree codecs/writers. PNM covers PPM/PGM/PBM/PAM; `ppm` is the only write target for the family. |
| `src/formats/misc/` | the remaining single-file in-tree codecs (AAI, ART, AVS/MTV, CALS, Cineon, DDS, DPX, farbfeld, FITS, FL32, HDR, IPL, JNG, MAT, MIFF, MNG, OTB, Palm, PCX, PDB, PFM, PGX, PICT, RAS, SF3, SGI, SIXEL, TXT, VICAR, VIFF, VIPS, WBMP, WPG, XBM, XPM, XV, XWD, plus `extra_encode.c`/`simple_encode.c`) | single image (index 0) | The flat codecs are self-contained; their headers are included through the private include roots, not by path. BMP/DIB, PNM/QOI/TGA and ICO/CUR now come from their standalone packages. |
| `src/formats/image/` | `optional_codec_stubs.c` (RAW placeholder), `raw_parser.c`, `xcf_codec.c`, `pic_codec.c`, `encode_prototypes.h` | n/a (unregistered) | Only the unregistered assets, shared encoder prototypes and the RAW placeholder remain here. All standalone packages are wired: TIFF through the `quirewise-tiff` adapter; WebP and JPEG XL through the `quirewise-webp`/`quirewise-jxl` adapters and sequence hooks; AVIF/HEIC through the `quirewise-heif` adapter; ICNS moved to `quirewise-icns` and remains unwired. |

Provider page ranges are inclusive (`page_first..page_last`). Bounds beyond
the page count clamp to the last page; `page_last < page_first` clamps to
`page_first`. The provider reports the exposed pages in IFD/frame order,
sets `metadata.page_count` to the number of exposed pages, and emits one PNG
image block per page (single-page images keep their original bytes and MIME
type). The provider propagates page-count and per-page render
failures instead of skipping pages, so `metadata.page_count` always matches
the Fixed pages actually produced; a failed page fails the read. The sequence
layer returns codec errors for TIFF/APNG/WebP pages instead of falling through
to other formats.

## 2. Index semantics

`qwimage_pixels_frame_count()` and `qwimage_pixels_decode_frame()` expose the
same index domains as the provider:

| Format | Index 0 | Index 1..N-1 | Out-of-range index |
| --- | --- | --- | --- |
| multi-page TIFF | first IFD (page 0) | IFD chain order | `INVALID_ARGUMENT` |
| DICOM | frame 0 | frame number | `INVALID_ARGUMENT` |
| DCX | page 0 | page number | `INVALID_ARGUMENT` |
| GIF | animation frame 0 (default image) | frame index; composed screen canvas (partial frames/transparency/disposal) | `INVALID_ARGUMENT` |
| APNG | animation frame 0; the static default image when the first fcTL follows IDAT | frame index; composed canvas | `INVALID_ARGUMENT` |
| animated WebP | first displayed frame (no separate default image) | display-order frame index; composed canvas | `INVALID_ARGUMENT` |
| PSD/PSB | composite | layer `index-1` | `INVALID_ARGUMENT` |
| every other format | the image | — | `INVALID_ARGUMENT` |

APNG details: when the first `fcTL` precedes `IDAT`, the default image
is animation frame 0 and index 0 returns the composed canvas (identical to the
default image); `qwimage_pixels_decode()` always returns the PNG default image.
When the first `fcTL` follows `IDAT`, the default image is not part of the
animation: `qwimage_pixels_decode()` returns that static default image while
`decode_frame(0)` is the first animation frame (the first `fdAT` frame).
`acTL num_frames` must equal the number of `fcTL` chunks; a mismatch is an
error, never a one-page success. Output is `RGBA32` when the container carries
alpha (colour types 4/6 or `tRNS`) or when a composed canvas contains
transparency (partial frames over an empty canvas), `GRAY8` for opaque
grayscale and `RGB24` otherwise.

Animated WebP details: `frame_count` = number of ANMF frames;
`decode_frame(i)` returns the composited canvas (background, blend, dispose
and alpha applied by `quirewise-webp`), `RGBA32` when any composited pixel is
non-opaque, `RGB24` otherwise. `qwimage_pixels_decode()` keeps returning
`UNSUPPORTED` for animated containers (no silent frame drop); still WebP is
unchanged (one image, index 0). Frame durations/loop/background are exposed
through the internal `image_sequence.h` WebP hooks (tested in
`image_webp_animation_provider_test`); the Core IR has no frame-duration
fields, so duration metadata in the document IR remains a Core ABI decision.

TIFF page metadata (stored dimensions, output dimensions after orientation,
bit depth, samples, compression, photometric, fill order, planar
configuration, predictor, sample format, extra-sample type, strips/tiles,
BigTIFF/endian flags, `decode_supported`) is available through
`qwimage_tiff_page_info()` (private adapter header, backed by
`qwtiff_page_info`). Pixel dimensions stored in the directory are not the
oriented output dimensions; `output_width`/`output_height` give the upright
size.

## 3. TIFF adapter behaviour

`src/adapters/tiff_adapter.c` calls only the public `quirewise/tiff/tiff.h`
API:

| Image entry point | quirewise-tiff call |
| --- | --- |
| `qwimage_tiff_probe` | `qwtiff_probe` |
| `qwimage_tiff_page_count` | `qwtiff_page_count` |
| `qwimage_tiff_page_info` | `qwtiff_page_info` |
| `qwimage_tiff_decode_page` | `qwtiff_decode_page` + `qwtiff_image_free` |
| `qwimage_tiff_encode` | `qwtiff_encode_options_default` + `qwtiff_encode_image` |

Index order, alpha-over-white composition, orientation normalisation,
compression handling and container construction all belong to the TIFF package; Image
only maps page/pixel ownership and passes `QwStatus` through unchanged.
Compared with the removed in-tree decoder, corrupt/truncated directories now
report `FORMAT` (old: `DECODE`), cyclic IFDs are rejected for every page, and
two TIFF-package corrections apply (CCITT WhiteIsZero no longer double-inverts;
CMYK+JPEG missing strip tables no longer return an empty success). All 25
pre-existing TIFF fixtures decode byte-identically; see
the TIFF package's equivalence records for the baseline/candidate tables.

The provider magic table carries classic **and** BigTIFF signatures
(`II*\0`, `MM\0*`, `II+\0`, `MM\0+`) so a BigTIFF source routes to the image
provider without a filename or hint; the read-codec table order is unchanged.

## 4. Write behaviour and multi-page write

`qwimage_pixels_encode(..., QWIMAGE_ENCODE_TIFF)` writes one classic
little-endian strip with the historical rules: Deflate (tag 8) when it makes
the strip smaller, otherwise uncompressed; `GRAY8` or `RGB24`; `RGBA32`
returns `UNSUPPORTED` instead of dropping alpha. The encoded stream uses the
normal C-heap buffer contract (`qwimage_pixels_buffer_release`). the TIFF package's
format limits (side ≤ 32768, decoded pixels ≤ 20,000,000) report
`RESOURCE_LIMIT` through Image's error contract.

Multi-page encoding is not part of the public pixel API in this ABI version.
Callers that need multi-page output use `qwtiff_encode_pages()` from
`quirewise-tiff` directly; the resulting file is read back by Image (page
count, page order, per-page dimensions and pixels; little and big endian)
and is covered by `image_tiff_adapter_test`. Adding a public multi-page
encode entry would be a public ABI/version decision.

## 5. Scan-correction policy

The M7 Legacy Gray8 scan-correction helpers (src/processing/: illumination
flattening, Otsu deskew, crop, perspective/dewarp, half-page split and the
QwGrayImage facade) are retired: they are no longer built or duplicated.
The whole M7 baseline remains available as the fallback.

The public scan session (quirewise/image/scan.h, src/scan) is built by
default (QUIREWISE_IMAGE_ENABLE_SCAN=ON, QUIREWISE_IMAGE_SCAN_BACKEND=Vision):
immutable snapshots, previews, apply/undo/reset, budgets, cancel and
diagnostics (v1 GRAY8). Detection is delegated to Vision and pixel transforms
to ImgProc; image_scan_test pins the session with the Vision backend. Off
(or ENABLE_SCAN=OFF) omits the session and never links Vision. ImgProc is
linked unconditionally for the public pixel transforms
(quirewise/image/transform.h, ALG3 Image Phase A) regardless of the scan
backend. PDF-specific path coverage, hinting, transparency groups and soft
masks stay in PDF.

## 6. Unregistered assets

| Asset | Decision | Evidence / status |
| --- | --- | --- |
| `raw` | **keep probe only** | `raw_parser.c` signatures recognise TIFF-based RAW; decode placeholder always `UNSUPPORTED`; not registered, not advertised, not counted. TIFF-based RAW matches the raw probe before TIFF and is rejected, not decoded. |
| `xcf` | **keep experimental** | Decoder exists and is reachable only through `pixels.h` decode; not registered/probed/counted. Has one crafted in-memory zlib-tile test (`image_compression_migration_test`); no real fixture. |
| `pic` | **keep experimental** | Same reachability as `xcf`; no fixture, not counted. `pict` remains a registered format with fixtures. |
| `icns` | **not in Image (unwired)** | Moved to the standalone `quirewise-icns` package for direct probes only; not wired into Image's dispatch/registry and not counted. |
| `pcd` | **removed** | Pure placeholder (probe 0, decode `UNSUPPORTED`); deletion changed no reachable behaviour. |

Keeping these avoids silently dropping historical code while the capability
statement continues to exclude them from the 62 readable formats.

## 7. Multi-frame completion and remaining backlog

- Completed: APNG local `fcTL`/multiple `fdAT` assembly, canvas offsets,
  blend SOURCE/OVER, dispose NONE/BACKGROUND/PREVIOUS, straight-alpha
  preservation, acTL/fcTL count and sequence validation; WebP animation frame
  counting/access wired through the sequence layer and provider; provider
  page-count/per-page error propagation (no silent frame drop); documented
  TIFF/GIF/DICOM/DCX/PSD/APNG/WebP index semantics with regression tests
  (`image_apng_compose_test`, `image_webp_animation_provider_test`,
  `image_frame_index_test`, `image_gif_compose_test`). GIF frames are composed
  onto the logical screen canvas with partial-frame offsets, transparency and
  disposal 2 (restore background)/3 (restore previous); 0/1 leave the canvas
  unchanged. Per-frame GIF delay (GCE centiseconds ×10 to ms) and loop count
  (NETSCAPE2.0/ANIMEXTS1.0, `loop_count=0` infinite with `has_loop=1`) are
  available through `qwimage_pixels_animation_timing()`; absent loop extension
  reports `has_loop=0`. The same query returns APNG fcTL delay/num_plays and
  WebP per-frame duration/loop count.
- Animated WebP frame durations/loop/background are available through the
  WebP-package sequence hooks but are not yet represented in the Core document
  IR; exposing them in IR/serialization is a Core ABI question.
- TIFF pages remain independent static images (no TIFF animation
  semantics); provider page-range clamping rules are unchanged.
