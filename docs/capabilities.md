# Image capability statement (registry-aligned)

This document states what `quirewise-image` actually reads and writes, how the
format registry declares it, and what remains unsupported or pending. The
machine-readable source of truth is `src/registry/image_registry.c`; the
per-item registry dump and consistency checks against the baseline capability
matrix are produced by the layering audit.

Status words used below:

- **implemented and tested（已实现并实测）** — code exists and an in-tree test exercises it
  (`quirewise_image_format_matrix_test`, `quirewise_image_registry_test`,
  `quirewise_image_encode_test`, `quirewise_image_public_api_test`, and the
  format-specific tests);
- **implemented, untested（已实现未实测）** — a code path exists but is not
  exercised by the current in-tree tests; none of the rows below currently use
  this state, and unsupported subsets are named explicitly in the limits;
- **probe only（仅探测）** — signature recognition without a working decoder; not a
  readable format and not counted as supported;
- **placeholder（占位）** — an entry point that always returns `UNSUPPORTED`; never
  counted as an encoding capability;
- **unsupported（不支持）** — explicitly rejected or absent. `N/A` in a table
  marks a column or axis that does not apply.

The public pixel API is specified in `include/quirewise/image/pixels.h`; the
Core provider surface is in `include/quirewise/image/image.h`. Format-family
layout, multi-page/frame/layer index semantics, TIFF adapter details and the
scan-correction policy are documented in
[format-families.md](format-families.md).

## 1. Registry summary

- **62 registered readable formats** (probe + decode tested), listed in
  `src/registry/image_registry.c` and exposed through the Core provider.
- **22 write targets** (single static image unless noted): `png`, `bmp`,
  `tiff`, `jpg`, `webp`, `tga`, `qoi`, `ppm`, `gif`, `hdr`, `sgi`, `pcx`, `pam`,
  `mtv`, `avs`, `dds`, `ff`, `aai`, `ras`, `miff`, `avif`, `heic` (the last
  two were appended; the original 20 target names and
  `QwImageEncodeFormat` values are unchanged).
- **80 extension hints** mapping to the 62 formats (aliases included:
  `.j2c/.jpf/.jpx` → `jp2`, `.dicom` → `dcm`, `.farbfeld` → `ff`,
  `.pct` → `pict`, `.heif/.hif` → `heic`, `.sun` → `ras`,
  `.fits/.fit/.fts` → `fits`, `.cal/.cals` → `cal`, `.vic/.vicar` → `vicar`).
- **Content signatures (magic)** cover 45 formats (64 rules, with several
  formats owning multiple signatures). TIFF owns four rules: classic
  `II*\0`/`MM\0*` and BigTIFF `II+\0`/`MM\0+`, so provider routing works for
  BigTIFF sources without a filename or format hint. The remaining 17
  registered formats
  have no magic rule of their own and rely on the filename extension hint or
  an explicit format hint: `ppm` (P1–P6 magic maps to `pnm`), `sgi`, `pcx`,
  `wbmp`, `psb`, `avs`, `mtv`, `dib`, `palm`, `sixel`, `viff`, `otb`, `ff`,
  `apng` (PNG signature detects as `png`), `aai`, `art`, `pict`.
- `pdf`-style document wrappers are not part of this library: Image returns
  encoded image bytes in the Core Fixed view; PDF soft masks, bilevel
  optimization and PDF/A output policy live in the PDF writer.

`qwimage_pixels_name_is_supported()` is derived from the registry extension
table and is therefore consistent with it. It is still only a filename hint:
content detection and decoding do not depend on it.

## 2. Read formats

Detection is either a content signature (magic) or the extension/hint. All 62
formats are decoded by `qwimage_pixels_decode` in the format matrix; output is
8-bit `GRAY8`, `RGB24` or RGBA32 (straight alpha) with row-major top-down rows.
The multi-page/frame/layer index each format exposes through
`qwimage_pixels_frame_count`/`decode_frame` is summarised in
[format-families.md](format-families.md) §2.

| Format | Extensions | Detection | Write target | Status and limits |
| --- | --- | --- | --- | --- |
| `png` | `.png` | magic | yes | Colour types 0/2/3/4/6, bit depths 1/2/4/8/16, Adam7, tRNS; CRC validated; alpha/tRNS → straight RGBA32 (never composited to white); 16→8 rounding. The static PNG decoder ignores APNG chunks and returns the default image; APNG animation frames are exposed through the `apng` read entry / frame API. |
| `jpg` | `.jpg`, `.jpeg`, `.jpe` | magic | yes | 8-bit baseline and progressive; YCbCr 4:4:4/4:2:2/4:2:0/4:4:0/4:1:1/4:1:0; Adobe CMYK/YCCK; no arithmetic, 12-bit or lossless; write is baseline 4:4:4 Q85. |
| `bmp` | `.bmp` | magic | yes | BI_RGB, BI_BITFIELDS, BI_RLE8, BI_RLE4; write is 24-bit BGR bottom-up, 54-byte header. |
| `tiff` | `.tif`, `.tiff` | magic (classic + BigTIFF) | yes | **Standalone `quirewise-tiff` package** via `src/adapters/tiff_adapter.c`; in-tree decoder/writer removed. Classic TIFF and BigTIFF, little/big endian; strips/tiles; NONE/PackBits/LZW/Deflate(8, 32946)/CCITT G3 1D+2D/G4/JPEG(6, 7, JPEGTables, CMYK+JPEG); 1/2/4/8/16/32-bit integer and 16/32/64-bit float samples; predictors 1/2/3; FillOrder 1/2; palette/CMYK/YCbCr/Orientation 1–8; output upright 8-bit GRAY8/RGB24. Alpha is composited over white with the historical formula: `ExtraSamples=1` → `(c*a+255*(255-a)+127)/255`; `ExtraSamples=2` → `c+(255-a)` clamped. No straight RGBA32. **Multi-page**: page index = IFD chain order `0..N-1`; each page independently sized/oriented. Errors: bad/truncated header, directory or strip table → `FORMAT`; corrupt compressed strip → `DECODE`; cyclic/corrupt IFD chain → `FORMAT` for every page; out-of-range page → `INVALID_ARGUMENT`; unsupported subset → `UNSUPPORTED`; limits → `RESOURCE_LIMIT`. **Write**: classic little-endian single strip, Deflate (tag 8) when it shrinks the strip else NONE; GRAY8/RGB24; RGBA32 → `UNSUPPORTED`; TIFF-package limits ≤32768 per side / ≤20,000,000 pixels. Multi-page write is available via `qwtiff_encode_pages` directly (not in the public Image encode ABI yet) and reads back through Image. Unsupported: JPEG write, alpha/palette/CMYK/YCbCr/float write, PlanarConfiguration=2, 12-bit read, 16-bit output decode API, SubIFD, ICC, JPEG arithmetic/12-bit/lossless, large-file limits — see `quirewise-tiff` `docs/capabilities.md` X01–X21. |
| `gif` | `.gif` | magic | yes | LZW; global/local palettes; transparency; interlacing; each frame decoded against the screen background without cross-frame composition/disposal (extension backlog; index semantics are documented below); write is single-frame GIF. |
| `webp` | `.webp` | magic (RIFF/WEBP) | yes | Standalone `quirewise-webp` package. Static VP8 key frames (8-bit), VP8L lossless, ALPH (raw/lossless, filters 0–3); still decode preserves alpha: straight RGBA32 when alpha is present, RGB24 otherwise (never composited to white); write is static lossless VP8L from GRAY8/RGB24/RGBA32. Animated containers: the still verb returns `UNSUPPORTED` (no silent frame drop); `frame_count` = ANMF frame count and `decode_frame(i)` returns the composited canvas in display order (`RGBA32` when any composited pixel is non-opaque, else `RGB24`); the provider exposes one Fixed page per frame with `metadata.page_count == fixed.page_count`; canvas, per-frame duration/rectangle/blend/dispose, loop and background are available through the internal `qwimage_webp_animation_*` sequence hooks (IR duration fields are not yet exposed through the Core IR). No VP8 inter frames, 10/12-bit, lossy encode, animation encode or metadata payloads. |
| `jp2` | `.jp2`, `.j2k`, `.j2c`, `.jpf`, `.jpx` | magic | no | JP2 container/raw codestream; tiles/precincts/MQ/5-3 and 9-7; 8-bit Gray/RGB24 output (16→8); first resolution only; partial ICC/palette; alpha returns RGBA32 without distinguishing premultiplied cdef; no encode. |
| `psd` | `.psd` | magic | no | 8/16-bit RGB, Photoshop-inverted CMYK, Lab, gray; ZIP and other compressions; composite plus N layers exposed through frame indices (index 0 composite, 1..N layers); no write. |
| `tga` | `.tga` | magic for common no-ID/no-colormap headers (types 2/3/9/10) | yes | Uncompressed/RLE; colormapped/truecolor/grayscale; 15/16/24/32-bit; top-left origin; write is uncompressed 24-bit truecolor. A bare header no longer collides with the CUR signature; TGA files with an ID field or colormap rely on extension/hint. |
| `qoi` | `.qoi` | magic | yes | `qoif` signature; 3/4 channels; QOI_OP_* operations; write uses RGB literals plus end marker. |
| `ppm` | `.ppm` | extension/hint (P1–P6 magic maps to `pnm`) | yes | P1–P6 family; write emits P6 RGB; `pnm` is the shared read codec. |
| `hdr` | `.hdr` | magic | yes | Radiance RGBE RLE and flat; +0.5 mantissa rule; 2.2 display gamma; write converts sRGB to linear Radiance. |
| `sgi` | `.sgi` | extension/hint | yes | 8/16-bit (16→8); write is uncompressed 8-bit RGB, planar, bottom-up. |
| `pcx` | `.pcx` | extension/hint | yes | 1-bit, 4/8-bit indexed, 24-bit; RLE; write is RLE 8-bit RGB. |
| `dcm` | `.dcm`, `.dicom` | magic | no | Native pixel data plus encapsulated JPEG, JPEG 2000 and RLE transfer syntaxes; multi-frame exposed through frame indices (native and offset table); no write. |
| `ico` | `.ico` | magic | no | Picks the largest entry only; embedded PNG entries; multi-entry pages not exposed; no write. |
| `dds` | `.dds` | magic | yes | Uncompressed RGB, DXT1/3/5, BC4/BC5; write is uncompressed RGB. |
| `pfm` | `.pfm` | magic | no | `PF`/`Pf`, 32-bit float RGB/gray → RGB24; no write. |
| `ras` | `.ras`, `.sun` | magic | yes | 1-bit, 4/8-bit indexed, 24-bit; write is Sun RAS. |
| `wbmp` | `.wbmp` | extension/hint | no | 1-bit; no magic; no write. |
| `xbm` | `.xbm` | magic | no | 1-bit; no write. |
| `xpm` | `.xpm` | magic | no | X11 colour names; no write. |
| `pam` | `.pam` | magic | yes | P7; RGBA/CMYK tuples → RGB24; write is PAM. |
| `pnm` | `.pnm`, `.pbm`, `.pgm` | magic | (via `ppm`) | P1–P6; write only through the `ppm` target (P6). |
| `cur` | `.cur` | magic | no | Same directory logic as ICO; largest entry; embedded PNG entries supported; multi-entry pages not exposed; no write. |
| `mng` | `.mng` | magic | no | Only a single embedded complete PNG (MHDR+IHDR+IDAT+IEND[MEND]); animation chunks rejected; no write. |
| `psb` | `.psb` | extension/hint | no | Same capabilities as PSD for large files; 8/16-bit; composite plus layers; no write. |
| `miff` | `.miff` | magic | yes | 8/16-bit; RLE/ZIP/bzip2/LZMA/float; PseudoClass/alpha; write is 8-bit MIFF. |
| `exr` | `.exr` | magic | no | HALF/FLOAT scanlines; NONE/RLE/ZIPS/ZIP/PIZ/PXR24/B44/B44A/DWA/DWAB; scanline only; DWA subset; no write. |
| `jng` | `.jng` | magic | no | JPEG + alpha; lossy; no write. |
| `fits` | `.fits`, `.fit`, `.fts` | magic | no | 2-D primary HDU; BITPIX 8/16/32/64 and IEEE float; BSCALE/BZERO; bottom-up; 3-plane RGB; no write. |
| `cal` | `.cal`, `.cals` | magic | no | 2048-byte header + CCITT G4; no write. |
| `vicar` | `.vic`, `.vicar` | magic | no | BYTE/HALF/WORD/FULL/REAL; BSQ/BIL/BIP; no write. |
| `dpx` | `.dpx` | magic | no | 8/16-bit, 10-bit packed, 12-bit RGB/RGBA/gray; no write. |
| `avs` | `.avs` | extension/hint | yes | AVS X; write is AVS X. |
| `mtv` | `.mtv` | extension/hint | yes | MTV; write is MTV. |
| `dib` | `.dib` | extension/hint | no | 1/24-bit; RLE4/RLE8; no write. |
| `palm` | `.palm` | extension/hint | no | 1-bit/4-bit; no write. |
| `xwd` | `.xwd` | magic (header size 100 + version 7/8) | no | 1/8/24/32-bit; no write. |
| `sixel` | `.sixel` | extension/hint | no | DEC SIXEL; no write. |
| `imtxt` | `.imtxt` | magic (`# ImageMagick pixel enumeration:`) | no | ImageMagick TXT; no write. |
| `viff` | `.viff` | extension/hint (shares `AB 01` header with XV; magic maps to `xv`) | no | RGB/RGBA; no write. |
| `otb` | `.otb` | extension/hint | no | Bilevel OTB; no write. |
| `mat` | `.mat` | magic (`MATLAB 5.0 MAT-file`) | no | RGB/gray/compressed; no write. |
| `ff` | `.ff`, `.farbfeld` | extension/hint | yes | farbfeld RGBA16 → RGB24; write is farbfeld. |
| `dcx` | `.dcx` | magic | no | Multi-page PCX; pages exposed through frame indices; no write. Detection now matches the public probe (previously `qwimage_pixels_probe` returned 0 for DCX). |
| `apng` | `.apng` | PNG signature (detected as `png`); `.apng` extension hint | no | **Frame composition.** All IDAT/fdAT chunks of a frame are assembled; frames are composed at canvas offsets with blend SOURCE/OVER and dispose NONE/BACKGROUND/PREVIOUS and straight alpha preserved (`RGBA32` when the container or composed canvas carries alpha, `GRAY8`/`RGB24` otherwise). `frame_count` = `acTL num_frames`, which must equal the number of `fcTL` chunks; inconsistent/truncated/CRC-invalid/sequence-invalid animations fail (no silent one-page success), and the provider fails instead of dropping pages. When the first `fcTL` follows `IDAT`, the default PNG image stays the static default and frame 0 is the first animation frame. Limits: canvas ≤ 32768 per side, ≤ 20,000,000 pixels, ≤ 80,000,000 bytes, ≤ 4096 frames, ≤ 1,000,000,000 total frame pixels. No APNG write. |
| `aai` | `.aai` | extension/hint | yes | AAI RGB; write is AAI. |
| `wpg` | `.wpg` | magic | no | WPG; no write. |
| `xv` | `.xv` | magic | no | XV; no write. |
| `cin` | `.cin` | magic | no | Cineon 10-bit; no write. |
| `ipl` | `.ipl` | magic | no | IPL; no write. |
| `pgx` | `.pgx` | magic | no | Gray 8/16-bit; no write. |
| `pdb` | `.pdb` | magic (offset 60, `vIMG`) | no | Palm image DB; no write. |
| `vips` | `.vips` | magic | no | VIPS gray; no write. |
| `sf3` | `.sf3` | magic | no | SF3 RGB16; no write. |
| `art` | `.art` | extension/hint (last-resort heuristic) | no | 1-bit; no write. |
| `pict` | `.pict`, `.pct` | extension/hint | no | PICT RGB; no write. |
| `fl32` | `.fl32` | magic | no | FL32 RGB; no write. |
| `avif` | `.avif` | magic (`ftyp avif/avis`) | yes | Decode via `quirewise-heif` (AVIF primary `av01` item) -> `quirewise-av1`: 8-bit 4:2:0/4:4:4 still images; `irot`/`imir`/integral `clap` applied (MIAF order); output RGB24. 10/12-bit, profile 2, 4:2:2, monochrome, multi-tile, super-resolution and inter frames rejected as `UNSUPPORTED`; malformed/truncated containers report `FORMAT`. Write is **lossless AVIF** (qindex 0, 4:4:4 identity, RGB24 byte-exact), dimensions <= 4096 and <= 4096x2304 pixels. |
| `heic` | `.heic`, `.heif`, `.hif` | magic (`ftyp heic/heix/hevc/hevx`) | yes | Decode via `quirewise-heif` (HEIC primary `hvc1`/`hev1` item) -> `quirewise-hevc`: 8-bit 4:2:0 still images; `irot`/`imir`/integral `clap` applied; output RGB24. 10/12-bit, 4:4:4, 4:2:2, monochrome, P/B slices, multi-picture, tiles and lossless HEVC rejected as `UNSUPPORTED`. Write is **8-bit 4:2:0 lossy HEIC at QP 26**; odd or sub-8 dimensions are edge-padded to an even coded grid of at least 8x8 and a `clap` restores the original visible size on readback; no lossless mode. |
| `jxl` | `.jxl` | magic (`FF 0A` / container) | no | Standalone `quirewise-jxl` package . Lossless Modular subset only: bare codestream plus `jxlc`/`jxlp` containers, ANS and prefix entropy bundles; 8-bit Image output as RGB24 (grayscale replicated, >8-bit scaled down; the package's native 16-bit/10/12-bit output is not exposed by `QwImagePixels`). VarDCT/lossy, alpha or extra channels, ICC/XYB, LZ77, palette/squeeze, weighted or unverified predictors, MA property 8/15+, RCT other than 0/26, multi-group/multi-pass, animation/preview, crop/blend, loop filter and orientation other than 1 are rejected with `UNSUPPORTED`; malformed/truncated input reports `FORMAT`. Image has no JXL write target (20-target table unchanged); the old `-5` encode placeholder was removed, and the package's real lossless encoder is available through `quirewise/jxl/jxl.h`. |

## 3. Write targets

All 22 targets accept `GRAY8` and `RGB24` and write a single static image.
`RGBA32` is accepted only by the targets that can carry straight alpha:
`png` (colour type 6) and `webp` (VP8L alpha when the input carries non-opaque
pixels); every other target returns `QW_STATUS_ERR_UNSUPPORTED` instead of
silently dropping alpha. `pnm` is read-only (write it through the `ppm`
target). Target names accepted by the provider are the 22 names above; `tif`,
`jpeg`, `pnm`, `farbfeld` and `sun` are accepted as transcode/raster aliases.

Per-target subsets:

- `png`: gray/RGB/RGBA8, colour types 0/2/6, filter 0, non-interlaced, one IDAT;
  no palette, 16-bit, interlaced or ancillary output.
- `jpg`: baseline 4:4:4 Q85 (quirewise-jpeg).
- `tiff`: standalone `quirewise-tiff` encoder with the historical defaults —
  classic little-endian single strip, Deflate (tag 8) when it shrinks the
  strip, otherwise uncompressed; GRAY8/RGB24; RGBA32 returns `UNSUPPORTED`.
  Multi-page writing (`qwtiff_encode_pages`, classic/BigTIFF, endianness,
  strips/tiles, Deflate/LZW/PackBits/CCITT, predictors 1/2, GRAY16/RGB48) is a
  direct TIFF-package capability, not exposed through Image's single-image public encode
  API in this ABI version.
- `webp`: static lossless VP8L from GRAY8/RGB24/RGBA32 (straight alpha; the
  package writes the VP8L alpha hint only when the input has non-opaque
  pixels); no lossy, animation, metadata or ICC writing.
- `avif`: lossless AV1 still image (qindex 0, 4:4:4 identity) through
  `quirewise-heif`; RGB24 round-trips byte-exactly; dimensions <= 4096 and
  <= 4096x2304 pixels (larger -> `RESOURCE_LIMIT`). No quality/orientation/
  metadata options are exposed by this ABI.
- `heic`: 8-bit 4:2:0 lossy HEVC still image through `quirewise-heif` at the
  package default QP 26. Odd or sub-8 dimensions are edge-padded to an even
  coded grid of at least 8x8, with a `clap` retaining the requested visible
  width and height on readback; no lossless mode. Round-trip distortion is
  bounded by the HEVC encoder subset (see `quirewise-heif` capability notes).
- `gif`: still GIF uses one frame with the fixed 256-entry palette; the
  public `qwimage_pixels_encode_gif_animation()` API writes same-size
  GRAY8/RGB24 full-canvas frames with per-frame centisecond delays and
  NETSCAPE2.0 loop count (disposal 1, no transparency/local palettes).
- `bmp`: 24-bit BGR bottom-up, 54-byte header.
- `tga`: uncompressed 24-bit truecolor, top-left origin.
- `qoi`: RGB literals and end marker (no index/diff/run optimisation).
- `ppm`: P6 RGB (gray replicated).
- `hdr`: Radiance RGBE scanlines (flat below 8 pixels, RLE otherwise).
- `sgi`, `pcx`, `pam`, `mtv`, `avs`, `dds`, `ff`, `aai`, `ras`, `miff`: single
  static images as documented by the respective codec; DDS has no block
  compression output.

## 4. Unregistered / placeholder assets

These are **not** among the 62 readable formats and are not counted as
supported. Each asset was reviewed against the baseline and kept the
historical implementations rather than silently dropping them; all remain
outside the capability statement:

| Asset | Registry state | Decision and notes |
| --- | --- | --- |
| `raw` | probe only | **Keep probe only.** Signature heuristics for TIFF-based RAW/CR3/Fujifilm/FOVb/HEAPCCDR/MRM; decoder placeholder always `UNSUPPORTED`; `qwimage_pixels_probe` returns 0 and the provider does not advertise it. TIFF-based RAW matches the raw probe before TIFF and is rejected, not decoded. |
| `xcf` | experimental | **Keep experimental.** Decoder present and reachable through `pixels.h` decode for backwards compatibility; not registered, not probed, not counted. Has one crafted in-memory zlib-tile test (`image_compression_migration_test`); no real fixture, so real-file decoding is untested. |
| `pic` | experimental | **Keep experimental.** Same reachability as `xcf`; no fixture, not counted. `pict` is a separate registered format with fixtures. |
| `icns` | unwired | **Keep unwired.** Implementation present but not wired into dispatch or the registry; not counted. Wiring needs fixtures and a capability decision. |
| `pcd` | removed | **Removed .** Was a pure placeholder (probe always 0, decode always `UNSUPPORTED`); removed with its declaration, dispatch hooks and extension hint. |

The only remaining placeholder is the RAW decoder in
`src/formats/image/optional_codec_stubs.c`, which always returns `UNSUPPORTED`
and is not a capability. AVIF/HEIC decoding and encoding are the standalone
`quirewise-heif` package reached through `src/adapters/heif_adapter.c`; WebP
and JPEG XL are the standalone packages listed in section 2. The dead AVIF/HEIC
encode placeholders and the unreferenced `codec_bits.{c,h}` helper were removed
once every in-tree user was migrated.

## 5. 后续扩展清单 / Extension roadmap

Items below are **not** claimed as supported. They are retained as the
follow-up backlog so that unsupported standard features are not lost.

### 5.1 Pending standalone-package integration

- **AV1/HEIF (migrated)**: in-tree AV1 and HEIF sources were removed and
  AVIF/HEIC now go through `quirewise-heif` (`quirewise-av1` +
  `quirewise-hevc`). Remaining extension items: 10/12-bit, 4:2:2, profile 2,
  monochrome, multi-tile, super-resolution, inter frames, alpha auxiliary
  compositing, grid/iovl composition, animation sequences, ICC application and
  fractional `clap`. HEIC extensions: 10/12-bit, 4:2:2/4:4:4, B/P frames,
  multi-slice/tiles, PCM and lossless HEVC.
- **TIFF (wired)**: the standalone `quirewise-tiff` package now backs
  Image's TIFF read, write and page metadata; in-tree TIFF code is removed.
  Default write behaviour (classic little-endian single strip, Deflate when
  smaller) and page-index semantics are preserved. Remaining TIFF extension
  backlog — owned by the TIFF package, **not** counted as supported — is tracked as
  X01–X21 in `quirewise-tiff` `docs/capabilities.md`: JPEG write (X01), alpha
  write (X02), PlanarConfiguration=2 read (X03), 12-bit/mixed-depth read
  (X04), 16-bit/float output decode API (X05), palette/CMYK/YCbCr write (X06),
  float/2/4/32/64-bit write (X07), predictor-3 write (X08), tiled CCITT/low
  depth read/write (X09), T6Options/T4Options handling (X10), SubIFD/EXIF
  (X11), ICC (X12), JPEG arithmetic/12-bit/lossless (X13), non-1×1
  uncompressed YCbCr (X14), extra samples (X15), large-file/limit cases (X16),
  platforms (X17), sanitizer/fuzz/perf (X18), more corpus (X19), streaming
  API/ABI (X20), encoder quality/perf (X21). Multi-page Image write is also
  open (`qwtiff_encode_pages` exists; exposing it in the public Image encode
  ABI is an ABI decision).
- **Pixel/sampling**: move generic pixel conversion, packing, premultiply and
  sampling helpers to the standalone Pixel package; keep PDF path coverage,
  text hinting, transparency groups and soft masks in PDF.

WebP and JPEG XL integration is complete : the in-tree codecs, white-box
tests and the JXL encode placeholder were removed after equivalence evidence.
Their remaining gaps are tracked below and in the `quirewise-webp` /
`quirewise-jxl` package capability documents.

### 5.2 Animation, sequence and metadata

- **APNG (complete)**: local `fcTL` frames, multiple `fdAT` chunks, canvas
  offsets, blend SOURCE/OVER, dispose NONE/BACKGROUND/PREVIOUS, straight
  alpha, acTL/fcTL consistency and provider page consistency are implemented
  and covered by `image_apng_compose_test`. Remaining backlog: APNG writing,
  frame delay/loop metadata in the Core document IR (public
  `qwimage_pixels_animation_timing` exists).
- **GIF**: cross-frame composition/disposal, public timing and multi-page
  provider pages are implemented; `qwimage_pixels_encode_gif_animation`
  writes a GRAY8/RGB24 full-canvas animated GIF89a with fixed palette,
  centisecond delays and NETSCAPE2.0 loop count. Remaining backlog: GIF
  transparency/local palettes/optimized disposal in the animation encoder.
- **WebP animation (complete)**: provider frame count and indexed frame
  access are wired (`frame_count` = ANMF frames, one Fixed page per frame);
  the provider multi-page silent-drop policy is removed. Remaining backlog:
  loop/background/duration metadata in the document IR (Core IR has no
  duration fields; internal hooks expose them).
- **MNG**: animation chunks (currently only a single embedded PNG is read).
- **ICO/CUR**: per-entry pages, multiple resolutions, write support.
- **Animated/multi-frame output**: APNG, WebP animation and PSD/PSB write remain
  open; GIF animation is implemented via `qwimage_pixels_encode_gif_animation`.
  TIFF multi-page writing exists in `quirewise-tiff`
  (`qwtiff_encode_pages`) but is not exposed by Image's public pixel encode
  API in this ABI version (ABI decision).
- **PNG metadata and colour**: `cHRM`, `gAMA`, `iCCP`, `sBIT`, `sRGB`, `cICP`,
  `mDCV`, `cLLI`, `tEXt`, `zTXt`, `iTXt`, `bKGD`, `hIST`, `pHYs`, `sPLT`,
  `eXIf`, `tIME`; auxiliary-chunk ordering; 16-bit output; palette/interlaced
  encode; filter selection; multiple IDAT; streaming decode.

### 5.3 Per-format subsets (current known limits)

- **JPEG**: no arithmetic coding, 12-bit or lossless; encoder fixed at baseline
  4:4:4 Q85.
- **JP2**: first resolution layer only; partial ICC/palette; no encode;
  premultiplied alpha not distinguished.
- **PSD/PSB**: no write; layer mask/effect semantics not exposed beyond
  composite and layer pixels.
- **DICOM**: no write; limited transfer syntaxes listed above.
- **EXR**: scanline only; DWA subset; no tiled/depth/deep data; no write.
- **TIFF (standalone package)**: decode output is always 8-bit GRAY8/RGB24;
  JPEG-in-TIFF inherits the JPEG package limits (no arithmetic, 12-bit or
  lossless); no write of alpha/palette/CMYK/YCbCr/float/16-bit; no JPEG write;
  no PlanarConfiguration=2; no 12-bit read; no SubIFD/ICC; see the TIFF-package backlog
  above for the complete list.
- **AVIF/HEIC**: the 8-bit subsets listed above; AVIF lossless write and HEIC
  QP 26 4:2:0 write only (no quality/orientation write options). **JXL**:
  lossless Modular subset only; no Image write target.
- **WebP**: no lossy/animation/metadata encoding; no VP8 inter frames,
  10/12-bit or YUV output; animated WebP still read returns `UNSUPPORTED`
  (use `frame_count`/`decode_frame` or provider pages); the legacy animation
  `read()` hook returns RGB24 over white while the still and `read_rgba()`
  paths preserve straight alpha; frame durations/loop/background are exposed
  through the internal sequence hooks only (not yet in the Core IR).
- **JPEG XL**: lossless Modular subset only (8-bit Image output); VarDCT/lossy,
  alpha/extra channels, ICC/XYB, LZ77, palette/squeeze, weighted/unverified
  predictors, MA property 8/15+, RCT other than 0/26, multi-group/multi-pass,
  animation/preview, crop/blend, loop filter and orientation other than 1 are
  rejected; 10/12-bit and native 16-bit output are not exposed by Image; no
  Image write target.
- **PNG/WebP/GIF alpha policy**: PNG and WebP preserve straight RGBA32; GIF
  still composites alpha onto white; JP2 alpha is passed through without
  unpremultiplying.
- **Sample depth**: every decode output is 8-bit per channel; higher bit
  depths are reduced by the codec's documented rounding rule.
- **No colour management** is performed by Image.
