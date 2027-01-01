# Image capability statement (registry-aligned)

This document states what `quirewise-image` actually reads and writes, how the
format registry declares it, and what remains unsupported or pending. The
machine-readable source of truth is `src/registry/image_registry.c`; the
per-item registry dump and consistency checks against the baseline capability
matrix are produced by the layering audit.

Status words used below:

- **implemented and tested锛堝凡瀹炵幇骞跺疄娴嬶級** 鈥?code exists and an in-tree test exercises it
  (`quirewise_image_format_matrix_test`, `quirewise_image_registry_test`,
  `quirewise_image_encode_test`, `quirewise_image_public_api_test`, and the
  format-specific tests);
- **implemented, untested锛堝凡瀹炵幇鏈疄娴嬶級** 鈥?a code path exists but is not
  exercised by the current in-tree tests; none of the rows below currently use
  this state, and unsupported subsets are named explicitly in the limits;
- **probe only锛堜粎鎺㈡祴锛?* 鈥?signature recognition without a working decoder; not a
  readable format and not counted as supported;
- **placeholder锛堝崰浣嶏級** 鈥?an entry point that always returns `UNSUPPORTED`; never
  counted as an encoding capability;
- **unsupported锛堜笉鏀寔锛?* 鈥?explicitly rejected or absent. `N/A` in a table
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
  `.j2c/.jpf/.jpx` 鈫?`jp2`, `.dicom` 鈫?`dcm`, `.farbfeld` 鈫?`ff`,
  `.pct` 鈫?`pict`, `.heif/.hif` 鈫?`heic`, `.sun` 鈫?`ras`,
  `.fits/.fit/.fts` 鈫?`fits`, `.cal/.cals` 鈫?`cal`, `.vic/.vicar` 鈫?`vicar`).
- **Content signatures (magic)** cover 45 formats (64 rules, with several
  formats owning multiple signatures). TIFF owns four rules: classic
  `II*\0`/`MM\0*` and BigTIFF `II+\0`/`MM\0+`, so provider routing works for
  BigTIFF sources without a filename or format hint. The remaining 17
  registered formats
  have no magic rule of their own and rely on the filename extension hint or
  an explicit format hint: `ppm` (P1鈥揚6 magic maps to `pnm`), `sgi`, `pcx`,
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
[format-families.md](format-families.md) 搂2.

| Format | Extensions | Detection | Write target | Status and limits |
| --- | --- | --- | --- | --- |
| `png` | `.png` | magic | yes | Colour types 0/2/3/4/6, bit depths 1/2/4/8/16, Adam7, tRNS; CRC validated; alpha/tRNS 鈫?straight RGBA32 (never composited to white); 16鈫? rounding. The static PNG decoder ignores APNG chunks and returns the default image; APNG animation frames are exposed through the `apng` read entry / frame API. |
| `jpg` | `.jpg`, `.jpeg`, `.jpe` | magic | yes | 8-bit baseline and progressive; YCbCr 4:4:4/4:2:2/4:2:0/4:4:0/4:1:1/4:1:0; Adobe CMYK/YCCK; no arithmetic, 12-bit or lossless; write is baseline 4:4:4 Q85. |
| `bmp` | `.bmp` | magic | yes | **Standalone `quirewise-bmp` package** via `src/adapters/bmp_adapter.c`; in-tree decoder/writer removed. BI_RGB, BI_BITFIELDS, BI_ALPHABITFIELDS, BI_RLE8, BI_RLE4; 1/4/8/16/24/32-bit; output is RGB24 (alpha masks composited over white); write is 24-bit BGR bottom-up, 54-byte header. Image uses the package's IMAGE profile; PDF's strict profile is separate. |
| `tiff` | `.tif`, `.tiff` | magic (classic + BigTIFF) | yes | **Standalone `quirewise-tiff` package** via `src/adapters/tiff_adapter.c`; in-tree decoder/writer removed. Classic TIFF and BigTIFF, little/big endian; strips/tiles; NONE/PackBits/LZW/Deflate(8, 32946)/CCITT G3 1D+2D/G4/JPEG(6, 7, JPEGTables, CMYK+JPEG); 1/2/4/8/16/32-bit integer and 16/32/64-bit float samples; predictors 1/2/3; FillOrder 1/2; palette/CMYK/YCbCr/Orientation 1鈥?; output upright 8-bit GRAY8/RGB24, plus straight RGBA32 for pages with `ExtraSamples=2` (unassociated: stored RGB verbatim, alpha fourth byte) and `ExtraSamples=1` (associated: de-premultiplied to straight with `a8==0 -> RGB 0`, else `min(255, floor((2*c8*255+a8)/(2*a8)))`, half-up; alpha byte preserved) - both report `output_channels=4` and `QwTiffPixelFormat RGBA32`. No alpha write. **Multi-page**: page index = IFD chain order `0..N-1`; each page independently sized/oriented. Errors: bad/truncated header, directory or strip table 鈫?`FORMAT`; corrupt compressed strip 鈫?`DECODE`; cyclic/corrupt IFD chain 鈫?`FORMAT` for every page; out-of-range page 鈫?`INVALID_ARGUMENT`; unsupported subset 鈫?`UNSUPPORTED`; limits 鈫?`RESOURCE_LIMIT`. **Write**: classic little-endian single strip, Deflate (tag 8) when it shrinks the strip else NONE; GRAY8/RGB24; RGBA32 鈫?`UNSUPPORTED`; TIFF-package limits 鈮?2768 per side / 鈮?0,000,000 pixels. Multi-page write is available via `qwtiff_encode_pages` directly (not in the public Image encode ABI yet) and reads back through Image. Unsupported: JPEG write, alpha/palette/CMYK/YCbCr/float write, PlanarConfiguration=2, 12-bit read, 16-bit output decode API, SubIFD, ICC, JPEG arithmetic/12-bit/lossless, large-file limits 鈥?see `quirewise-tiff` `docs/capabilities.md` X01鈥揦21. |
| `gif` | `.gif` | magic | yes | LZW; global/local palettes; interlacing; transparency preserved as straight alpha. `decode_frame(i)` composes frames on a logical-screen canvas with partial-frame offsets, transparent-index skipping, disposal 2 (background) and disposal 3 (previous); it returns RGBA32 when any composed pixel is non-opaque and RGB24 when the frame is fully opaque. Disposal 2 fills transparent pixels with the palette entry of the frame's transparency index (alpha 0); the initial canvas uses the logical-screen background colour under alpha 0. Public timing/loop data via `qwimage_pixels_animation_timing`; write is single-frame GIF (multi-frame via `qwimage_pixels_encode_gif_animation`). |
| `webp` | `.webp` | magic (RIFF/WEBP) | yes | Standalone `quirewise-webp` package. Static VP8 key frames (8-bit), VP8L lossless, ALPH (raw/lossless, filters 0鈥?); still decode preserves alpha: straight RGBA32 when alpha is present, RGB24 otherwise (never composited to white); write is static lossless VP8L from GRAY8/RGB24/RGBA32. Animated containers: the still verb returns `UNSUPPORTED` (no silent frame drop); `frame_count` = ANMF frame count and `decode_frame(i)` returns the composited canvas in display order (`RGBA32` when any composited pixel is non-opaque, else `RGB24`); the provider exposes one Fixed page per frame with `metadata.page_count == fixed.page_count`; canvas, per-frame duration/rectangle/blend/dispose, loop and background are available through the internal `qwimage_webp_animation_*` sequence hooks (IR duration fields are not yet exposed through the Core IR). No VP8 inter frames, 10/12-bit, lossy encode, animation encode or metadata payloads. |
| `jp2` | `.jp2`, `.j2k`, `.j2c`, `.jpf`, `.jpx` | magic | no | JP2 container/raw codestream; tiles/precincts/MQ/5-3 and 9-7; 8-bit Gray/RGB24 output (16鈫?); first resolution only; partial ICC/palette; alpha returns RGBA32 without distinguishing premultiplied cdef; no encode. |
| `psd` | `.psd` | magic | no | 8/16-bit RGB, Photoshop-inverted CMYK, Lab, gray; ZIP and other compressions; composite plus N layers exposed through frame indices (index 0 composite, 1..N layers); no write. |
| `tga` | `.tga` | magic for common no-ID/no-colormap headers (types 2/3/9/10) | yes | **Standalone `quirewise-tga` package** via `src/adapters/tga_adapter.c`; in-tree codec/writer removed. Uncompressed/RLE; colormapped/truecolor/grayscale; 15/16/24/32-bit; top-left/bottom-left/right origins; alpha composited over white; write is uncompressed 24-bit truecolor. |
| `qoi` | `.qoi` | magic | yes | **Standalone `quirewise-qoi` package** via `src/adapters/qoi_adapter.c`; in-tree codec/writer removed. `qoif` signature; 3/4 channels; QOI_OP_* operations; default write uses RGB literals plus end marker; the historical optimized writer stays an explicit package API. |
| `ppm` | `.ppm` | extension/hint (P1鈥揚6 magic maps to `pnm`) | yes | **Standalone `quirewise-pnm` package**; P1鈥揚6 family; write emits P6 RGB; `pnm` is a write alias and shared read path. |
| `hdr` | `.hdr` | magic | yes | Radiance RGBE RLE and flat; +0.5 mantissa rule; 2.2 display gamma; write converts sRGB to linear Radiance. |
| `sgi` | `.sgi` | extension/hint | yes | 8/16-bit (16鈫?); write is uncompressed 8-bit RGB, planar, bottom-up. |
| `pcx` | `.pcx` | extension/hint | yes | 1-bit, 4/8-bit indexed, 24-bit; RLE; write is RLE 8-bit RGB. |
| `dcm` | `.dcm`, `.dicom` | magic | no | Native pixel data plus encapsulated JPEG, JPEG 2000 and RLE transfer syntaxes; multi-frame exposed through frame indices (native and offset table); no write. |
| `ico` | `.ico` | magic | no | **Standalone `quirewise-ico` package** via `src/adapters/ico_adapter.c`; in-tree codec removed. Picks the largest entry only; embedded PNG/DIB entries; raw entry metadata readable; no write. |
| `dds` | `.dds` | magic | yes | Uncompressed RGB, DXT1/3/5, BC4/BC5; write is uncompressed RGB. |
| `pfm` | `.pfm` | magic | no | `PF`/`Pf`, 32-bit float RGB/gray 鈫?RGB24; no write. |
| `ras` | `.ras`, `.sun` | magic | yes | 1-bit, 4/8-bit indexed, 24-bit; write is Sun RAS. |
| `wbmp` | `.wbmp` | extension/hint | no | 1-bit; no magic; no write. |
| `xbm` | `.xbm` | magic | no | 1-bit; no write. |
| `xpm` | `.xpm` | magic | no | X11 colour names; no write. |
| `pam` | `.pam` | magic | yes | **Standalone `quirewise-pnm` package**; P7; RGBA/CMYK tuples composited/converted to RGB24; write is PAM. |
| `pnm` | `.pnm`, `.pbm`, `.pgm` | magic | (via `ppm`) | **Standalone `quirewise-pnm` package**; P1鈥揚6; write only through the `ppm` target (P6). |
| `cur` | `.cur` | magic | no | **Standalone `quirewise-ico` package** via `src/adapters/ico_adapter.c`; same directory logic as ICO; largest entry; embedded PNG/DIB entries; CUR hotspot bytes exposed read-only by the package and ignored by decoding; no write. |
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
| `dib` | `.dib` | extension/hint | no | **Standalone `quirewise-bmp` package** via `src/adapters/bmp_adapter.c`; headerless DIB 12/40/52/56/108/124, 1/4/8/16/24/32-bit, RLE4/RLE8, exact-size rule; no write. |
| `palm` | `.palm` | extension/hint | no | 1-bit/4-bit; no write. |
| `xwd` | `.xwd` | magic (header size 100 + version 7/8) | no | 1/8/24/32-bit; no write. |
| `sixel` | `.sixel` | extension/hint | no | DEC SIXEL; no write. |
| `imtxt` | `.imtxt` | magic (`# ImageMagick pixel enumeration:`) | no | ImageMagick TXT; no write. |
| `viff` | `.viff` | extension/hint (shares `AB 01` header with XV; magic maps to `xv`) | no | RGB/RGBA; no write. |
| `otb` | `.otb` | extension/hint | no | Bilevel OTB; no write. |
| `mat` | `.mat` | magic (`MATLAB 5.0 MAT-file`) | no | RGB/gray/compressed; no write. |
| `ff` | `.ff`, `.farbfeld` | extension/hint | yes | farbfeld RGBA16 鈫?RGB24; write is farbfeld. |
| `dcx` | `.dcx` | magic | no | Multi-page PCX; pages exposed through frame indices; no write. Detection now matches the public probe (previously `qwimage_pixels_probe` returned 0 for DCX). |
| `apng` | `.apng` | PNG signature (detected as `png`); `.apng` extension hint | no | **Frame composition.** All IDAT/fdAT chunks of a frame are assembled; frames are composed at canvas offsets with blend SOURCE/OVER and dispose NONE/BACKGROUND/PREVIOUS and straight alpha preserved (`RGBA32` when the container or composed canvas carries alpha, `GRAY8`/`RGB24` otherwise). `frame_count` = `acTL num_frames`, which must equal the number of `fcTL` chunks; inconsistent/truncated/CRC-invalid/sequence-invalid animations fail (no silent one-page success), and the provider fails instead of dropping pages. When the first `fcTL` follows `IDAT`, the default PNG image stays the static default and frame 0 is the first animation frame. Limits: canvas 鈮?32768 per side, 鈮?20,000,000 pixels, 鈮?80,000,000 bytes, 鈮?4096 frames, 鈮?1,000,000,000 total frame pixels. No APNG write. |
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
- `tiff`: standalone `quirewise-tiff` encoder with the historical defaults 鈥?  classic little-endian single strip, Deflate (tag 8) when it shrinks the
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
| `icns` | moved out | **Not in Image (unwired).** The PNG-chunk parser moved to the standalone `quirewise-icns` package for direct verification only; it is not registered or counted, and Image no longer contains an ICNS implementation. |
| `pcd` | removed | **Removed .** Was a pure placeholder (probe always 0, decode always `UNSUPPORTED`); removed with its declaration, dispatch hooks and extension hint. |

The only remaining placeholder is the RAW decoder in
`src/formats/image/optional_codec_stubs.c`, which always returns `UNSUPPORTED`
and is not a capability. AVIF/HEIC decoding and encoding are the standalone
`quirewise-heif` package reached through `src/adapters/heif_adapter.c`; WebP
and JPEG XL are the standalone packages listed in section 2. The dead AVIF/HEIC
encode placeholders and the unreferenced `codec_bits.{c,h}` helper were removed
once every in-tree user was migrated.

## 5. 鍚庣画鎵╁睍娓呭崟 / Extension roadmap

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
  backlog 鈥?owned by the TIFF package, **not** counted as supported 鈥?is tracked as
  X01鈥揦21 in `quirewise-tiff` `docs/capabilities.md`: JPEG write (X01), alpha
  write (X02), PlanarConfiguration=2 read (X03), 12-bit/mixed-depth read
  (X04), 16-bit/float output decode API (X05), palette/CMYK/YCbCr write (X06),
  float/2/4/32/64-bit write (X07), predictor-3 write (X08), tiled CCITT/low
  depth read/write (X09), T6Options/T4Options handling (X10), SubIFD/EXIF
  (X11), ICC (X12), JPEG arithmetic/12-bit/lossless (X13), non-1脳1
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
- **GIF**: cross-frame composition/disposal, transparent-index straight
  alpha (RGBA32 when any composed pixel is non-opaque, RGB24 otherwise),
  public timing and multi-page provider pages are implemented;
  `qwimage_pixels_encode_gif_animation`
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
- **PNG/WebP/GIF alpha policy**: PNG, WebP and GIF preserve straight RGBA32
  (GIF returns RGBA32 only when the composed frame has a non-opaque pixel,
  else RGB24); JP2 alpha is passed through without unpremultiplying.
- **Sample depth**: every decode output is 8-bit per channel; higher bit
  depths are reduced by the codec's documented rounding rule.
- **No colour management** is performed by Image.

## 6. M6-1 browse additions (ABI v1, additive)

All previous declarations and semantics are unchanged. `pixels.h` now also
declares read-only helpers for browsing; they do not alter any decode, encode,
provider or Core behaviour.

### 6.1 Parse-only description: `qwimage_pixels_info[_from]`

`qwimage_pixels_info(data, size, &info)` describes encoded bytes without
allocating or decoding pixels. `qwimage_pixels_info_from(reader, &info)` does
the same through a positional `QwImagePixelsReader` (exact `size` plus
`read_at(context, offset, dst, len, &got)`); it materialises the range through
the reader, never asks past `size`, counts `bytes_requested`/`bytes_read` and
applies these rules: a host error is returned as `QW_STATUS_ERR_IO`; a short
read inside the declared range is `QW_STATUS_ERR_IO`; a stream that ends before
its declared size is classified `CORRUPT`. `qwimage_pixels_reader_read_all`
exposes the same materialisation to callers that need the bytes.

`QwImagePixelsInfo.detect` is `UNKNOWN`, `SUPPORTED`, `KNOWN_UNSUPPORTED` or
`CORRUPT`; the call returns `QW_STATUS_OK` whenever classification completed.
The info path covers **PNG/APNG, JPEG, GIF, WebP and TIFF**. Every other
registered Image format is `KNOWN_UNSUPPORTED` (its registry id is returned,
the remaining fields stay zero). A recognised browse format with a malformed
or truncated header is `CORRUPT`; empty input is `CORRUPT`. A header with
valid dimensions larger than the decoder limits (e.g. a 100000 x 100000 PNG
IHDR) is `SUPPORTED` with those dimensions so the caller can apply its own
limit before decoding.

Fields: stored `width`/`height`; `display_width`/`display_height` after
orientation; raw `orientation` tag (0 absent), `orientation_applied` (1 when
the decoder already returns upright pixels: TIFF/HEIF; 0 for JPEG whose EXIF
tag the caller applies: TIFF is the only info-supported decoder that applies
orientation itself; HEIF is outside the info path); `bit_depth`; source
`channels`; `out_format` (the
`QwImagePixelFormat` the default decode returns); `alpha` semantics and
`alpha_preserved`; `sequence_kind`; `default_role`; `has_cover`;
`frame_count` (indices of `qwimage_pixels_decode_frame`); `animation_frame_count`;
`page_count`; `layer_count`; `has_loop`/`loop_count`; `operations` bits
(`DECODE`, `FRAME`, `TIMING`, `REDUCED_SCALE` for JPEG, `ORIENTATION` when a
non-default tag is present; `EMBEDDED_THUMB` and `REGION_NATIVE` are never
set in this version).

APNG: `format` is `apng` when an `acTL` chunk is present; `frame_count` and
`animation_frame_count` are `acTL.num_frames`. When the first `fcTL` follows
`IDAT` the default image is a cover outside the animation:
`has_cover=1`, `default_role=COVER`, and `frame_count` still counts only the
animation frames (the cover is the default decode verb). Otherwise
`default_role=ANIMATION_FRAME`. `has_loop` is always 1 for APNG and
`loop_count` is `num_plays` (0 = infinite). `acTL` count/frame mismatch or a
missing `IEND` is `CORRUPT`.

`qwimage_pixels_frame_info[_from]` reports per-frame facts without decoding:
`QwImagePixelsFrameInfo` {kind `DEFAULT/COVER/ANIMATION/PAGE/LAYER/COMPOSITE`,
display width/height, stored width/height, frame-rect offset and size, delay
and loop facts}. `frame_index` values are `0..frame_count-1`;
`QWIMAGE_PIXELS_DEFAULT_FRAME` (0xffffffff) selects the default/cover image.
TIFF pages report their own dimensions (the frozen corpus gives 6x4, 3x5 and
8x2); APNG frames report their `fcTL` bounding box and delays; animated WebP
reports its ANMF rectangle/duration; GIF reports its image descriptor
rectangle and delays. Single images report `DEFAULT` with the display
dimensions. GIF `offset_x/offset_y/rect_*` come from the frame descriptor.

### 6.2 EXIF orientation, resampling and thumbnails

`qwimage_pixels_apply_orientation(image, exif)` applies EXIF 1..8 in place with
the Pillow `ImageOps.exif_transpose` mapping (2 flip left-right, 3 rotate 180,
4 flip top-bottom, 5 transpose, 6 rotate 90 CW, 7 transverse, 8 rotate 90 CCW;
5..8 swap width/height). Bytes (RGB/gray, and straight RGBA including RGB
under A=0) move verbatim; no premultiplication or colour change. 0 is a
no-op; >8 is invalid and leaves the image unchanged.

`qwimage_pixels_resample(src, width, height, format, options, out)` resamples
the whole image. NEAREST uses the exact integer centre mapping
`src_x = min(sw-1, floor((2*dx+1)*sw / (2*dw)))`; AREA/BILINEAR use the
Quirewise Pixel sampler through the private adapter (premultiplied-space
filtering, straight output). An alpha-bearing source requires RGBA32
destination. Destination budgets are checked before allocation; cancel is
polled before and per destination row. No native region/row decode exists:
`REGION_NATIVE` is never advertised and region work is decode-then-crop.

`qwimage_pixels_decode_thumbnail(data, size, options, out, info)` returns a
tight top-down RGBA32 straight-alpha thumbnail (GRAY8/RGB24 expanded with
A=255): contain within `box_width x box_height` on display-oriented dims,
never upscale, `dst = max(1, floor(dim*f + 0.5))`; default NEAREST mapping is
the frozen `min(sw-1, floor((2*dx+1)*sw / (2*dst_w)))`. AUTO (default)
applies the stored orientation; RAW ignores it. The only implemented source
is `FULL_DECODE_SAMPLED` (one full decode of the selected frame plus
sampling); REDUCED_DECODE and EMBEDDED are not implemented and never
reported. `QWIMAGE_PIXELS_DEFAULT_FRAME` selects the default/cover image.
Output is codec pixel samples only: no ICC, gamma or other colour management
(`colour_policy = 0`).

`qwimage_pixels_decode_thumbnail_stats` also fills `QwImagePixelsStats`
(input bytes, decoded pixels/bytes, output bytes, composed frames, decode
calls). `peak_scratch_bytes` is `UINT64_MAX` with
`QWIMAGE_PIXELS_STATS_SCRATCH_UNKNOWN`: codec scratch is not accounted.
`QWIMAGE_PIXELS_STATS_INPUT_EXACT` is set only for reader input.

### 6.3 Known limitations (explicit, per input)

* **GIF transparency is preserved as straight alpha (M6-1).** Transparent
  indices leave the canvas untouched; the initial canvas and disposal 2 use
  the frame palette's transparency entry as RGB under alpha 0 (or the
  logical-screen background for non-transparent frames); a decoded frame is
  RGBA32 when any pixel is non-opaque and RGB24 otherwise. Info reports
  `alpha=STRAIGHT` + `alpha_preserved=1` + `out_format=RGBA32` for an input
  with a transparency flag.
* **TIFF ExtraSamples=1 and =2 are both preserved as straight RGBA32 (M7).**
  `ExtraSamples=2` (unassociated) copies RGB verbatim and the alpha byte
  verbatim. `ExtraSamples=1` (associated) is de-premultiplied to straight:
  `a8 == 0` yields RGB 0 (original colour unrecoverable), otherwise
  `colour = min(255, floor((2*c8*255 + a8) / (2*a8)))` (round-half-up), and
  the alpha byte is the stored alpha. De-premultiplication is lossy at low
  alpha; the source file is never modified. Both report `channels=4`,
  `out_format=RGBA32` (`output_channels=4`), `alpha_preserved=1`; info sets
  `alpha=ASSOCIATED` when any page is associated and `alpha=STRAIGHT` for
  unassociated-only sources. The flag is **source-level** (pages inspected
  through positional IFD reads); per-page dimensions come from
  `qwimage_pixels_frame_info`. `channels`/`bit_depth` are page-0 header values.
* JPEG EXIF orientation is reported raw and never applied by
  `qwimage_pixels_decode*`; the thumbnail AUTO path applies it (and
  `qwimage_pixels_apply_orientation` is available to callers). TIFF reports
  `orientation_applied=1` because its decoder returns upright pixels.
* `qwimage_pixels_info_from` materialises the declared range through the
  reader before parsing; prefix-only reads are not implemented in this
  version.
* Metadata beyond orientation facts (ICC, XMP, PNG text chunks) is still
  not exposed; no colour management is performed.

## 7. M6-2 region read (decode-then-crop only)

`pixels.h` adds `QwImagePixelsRegionRequest` + `qwimage_pixels_region_request_init`,
`QwImagePixelsRegionInfo`, the `QwImagePixelsRegionPath` enum and
`qwimage_pixels_decode_region` / `_ex` / `_from`. All are additive.

### 7.1 Request and coordinate policy

`frame_index` is `0..frame_count-1`, or `QWIMAGE_PIXELS_DEFAULT_FRAME` for the
default/cover image (APNG cover). `x,y,width,height` is a nonempty rectangle
that must fit entirely inside the selected frame in the chosen orientation
space; it is never clipped. `orientation` is `QWIMAGE_ORIENTATION_POLICY_RAW`
(default, 0: pixels as the frame decoder returns them 鈥?stored orientation for
JPEG; TIFF/HEIF already return upright pixels and report
`info.orientation_applied == 1`) or `QWIMAGE_ORIENTATION_POLICY_AUTO` (1:
apply the EXIF orientation first, so the rectangle addresses
display-oriented pixels, Pillow `exif_transpose` mapping). RAW never applies
EXIF. An invalid rectangle, frame index, orientation policy or struct size
returns `QW_STATUS_ERR_INVALID_ARGUMENT` (Image has no separate OUT_OF_RANGE
status). Unknown/known-unsupported input returns `UNSUPPORTED`; recognised
but malformed input returns `FORMAT`. Failures zero the output image.

### 7.2 Path and output

The only path is `QWIMAGE_REGION_PATH_FULL_DECODE_THEN_CROP = 1`. Every
request decodes the selected frame in full and then copies the rectangle;
`QWIMAGE_REGION_PATH_NATIVE_REGION` is defined for forward compatibility and
is **never returned or advertised**. There is no native region/row decoder.

Output is a new tightly packed, top-down, straight RGBA32 raster of exactly
`width x height` (GRAY8/RGB24 are expanded to RGBA with A=255; RGBA bytes are
copied verbatim). `RegionInfo` reports `path`, the request `frame_index`,
`width/height` (== rectangle), `source_width/source_height` (frame dimensions
the rectangle was cut from), `orientation_applied` (raw tag applied by AUTO;
RAW reports 0) and `colour_policy = 0` (codec samples, no ICC/gamma).

### 7.3 Budget pre-flight (before codec allocation)

All four limits are optional (0 = no extra cap) and are evaluated from the
header/frame info **before any codec allocation or decode call**:

* `max_dimension`: both frame dimensions must be `<= max_dimension`;
* `max_pixels`: full-frame `width*height <= max_pixels`;
* `max_decoded_bytes`: full-frame `width*height*out_channels <= max_decoded_bytes`
  (`out_channels` from `info.out_format`: GRAY8 1, RGB24 3, RGBA32 4);
* `max_output_bytes`: rectangle `width*height*4 <= max_output_bytes`.

Exceeding a limit returns `QW_STATUS_ERR_RESOURCE_LIMIT`, zeroes the output,
and fills stats with `decode_calls == 0`, `decoded_bytes == 0`,
`output_bytes == 0` (struct_size/flags/input totals remain). The same input
can be retried with a smaller rectangle or larger budget. The same values
are also passed to the underlying decode options (`max_width`, `max_height`,
`max_pixels`, `max_decoded_bytes`) so the codec-level limits agree.

### 7.4 Stats

On success: `decode_calls = 1`; `decoded_pixels/decoded_bytes` are the full
decoded frame before cropping (after the optional orientation transform the
pixel/byte count is unchanged); `output_pixels/output_bytes` are the
returned rectangle; `composed_frames = frame_index + 1` for an animation
frame addressed by index, else 0. Input totals/requested/read come from the
buffer (size; `INPUT_EXACT` not set) or from the reader (`INPUT_EXACT` set,
counters equal `reader->bytes_requested/bytes_read`). `peak_scratch_bytes` is
`UINT64_MAX` with `SCRATCH_UNKNOWN` 鈥?codec scratch is not accounted.

### 7.5 Coverage and limits

Region reads cover all info-SUPPORTED formats: PNG/APNG (every animation
frame; the cover via `QWIMAGE_PIXELS_DEFAULT_FRAME`), GIF (composed RGBA32
frames incl. transparency/disposal), animated WebP frames, TIFF pages
(per-page dimensions/orientation), JPEG (RAW stored pixels or AUTO display
pixels). `qwimage_pixels_decode_region_from` materialises the whole reader
range through `qwimage_pixels_reader_read_all` first (same short-read rules
and counters as info_from: in-range short 鈫?ERR_IO; EOF-short 鈫?corrupt),
then behaves exactly like `_ex`, with reader byte counters in stats.

Not implemented and never claimed: native region/row decode, reduced-scale
region decode, embedded thumbnails, colour management. Region == crop of
the SDK's own full decode byte-exact (lead-corpus probe 922 checks; new
`image_region_test` covers PNG/APNG incl. a generated cover, GIF, animated
WebP, TIFF pages, JPEG EXIF RAW/AUTO, OOB/overflow rejection, budget
pre-flight `decode_calls == 0`, the 100000x100000 header-limited PNG and
reader equality).

## 8. M6-3 prep: cooperative cancellation and measured composition counters

No public signature changed. `qwimage_pixels_decode_ex` /
`qwimage_pixels_decode_frame_ex` now install a thread-local cancel hook
(the existing `QwImagePixelsCancelFn`/context) around the codec call; an
internal `qwimage_decode_cancel_poll()` is called from hot compose loops.
Outside a public decode call, or with no hook, it returns 0.

Cancel is polled inside:

* APNG frame composition: before each composed frame and after its frame
  data decode (per frame, so a cancelled animation stops before the next
  frame);
* GIF: every frame-walk iteration, the LZW decoder every 16,384 emitted
  indices, and the frame paint loop every 16,384 pixels;
* animated WebP: immediately before and after the WebP render call and every
  65,536 pixels in the alpha scan / RGB24 conversion loop; the render itself
  is inside the WebP package and is not interruptible there;
* resampling and region copy already polled per destination row.

The existing before/after checks remain. Cancellation returns
`QW_STATUS_ERR_CANCELLED`, frees any partial work, and publishes no output
(`out_image` stays zeroed). Probe on the lead corpus (last frame of each
animation): callbacks until success 18 (blend/dispose APNG, 5 frames), 9
(cover APNG frame 1), 16 (both GIFs), 6 (animated WebP), i.e. more than the
old before/after pair; cancelling at callback 2 or 3 returns CANCELLED with
`pixels == NULL`.

`QwImagePixelsStats.composed_frames` from thumbnail and region calls is now
**measured** by the compose loops, not computed from `frame_index + 1`:
APNG counts successfully composited frames (frame 4 of the 5-frame animation
鈫?5; cover frame 1 鈫?2; cover default image 鈫?0 because it uses the still
decode path); GIF counts frames walked and painted (frame 3 鈫?4); animated
WebP reports `index + 1` after a successful render (frame 3 鈫?4). Still
decode paths report 0. `decode_calls` and `decoded_pixels/bytes` are
unchanged.

Not done in this prep: external codec row/strip/scan loops (PNG/JPEG/TIFF
and the PNG frames inside APNG) still poll only before/after the codec
call; no allocator hooks were added; there is no new public
decode-with-stats signature (existing thumbnail/region stats carry the
measured value); no executor/cache. Scratch remains unaccounted
(`UINT64_MAX`, `SCRATCH_UNKNOWN`).

## 9. M6-4 frozen multi-frame / multi-page capability matrix (corpus v1)

Measured from `qwimage_pixels_info`, `qwimage_pixels_frame_info`,
`qwimage_pixels_animation_timing` and `decode_frame` after the straight-alpha
GIF/TIFF changes; evidence `a/m6-4-matrix.json`, `a/m6-4-verification.json`
(206/206 facts, all 19 animation frames + 3 TIFF pages + cover byte-exact).
Frame rectangles below are `(offset_x, offset_y, rect_width, rect_height)`
in the decoded canvas; the lead corpus lists the same rectangle as
`[x0, y0, x1, y1]` exclusive-end.

| source | format / sequence | frame_count / animation_frame_count / page_count | default_role / has_cover | loop_count / has_loop | frame kinds | delays (ms) | dims, frame rects, output |
|---|---|---|---|---|---|---|---|
| anim-blend-dispose-8x6.png | apng / ANIMATION | 5 / 5 / 0 | ANIMATION_FRAME / 0 | 3 / 1 | ANIMATION 脳5 | 100, 200, 300, 100, 50 | canvas 8脳6; (0,0,8,6),(1,1,4,3),(3,2,4,3),(0,0,8,6),(0,0,3,2); RGBA32 脳5 |
| cover-plus-anim-8x6.png | apng / ANIMATION | 2 / 2 / 0 | COVER / 1 | 1 / 1 | ANIMATION 脳2 | 200, 300 | canvas 8脳6; (0,0,8,6),(2,1,4,3); RGBA32 脳2. The default image is a separate 8脳6 **cover** (default sentinel frame kind COVER, `has_delay=0`): `decode()` returns the cover byte-exact; the cover is **not** counted in `frame_count` / `animation_frame_count` (2, not 3) |
| anim-12x8-dispose2.gif | gif / ANIMATION | 4 / 4 / 0 | ANIMATION_FRAME / 0 | 3 / 1 | ANIMATION 脳4 | 80, 160, 240, 100 | 12脳8; (0,0,12,8) 脳4; RGBA32 脳4 (straight alpha) |
| anim-12x8-optimized.gif | gif / ANIMATION | 4 / 4 / 0 | ANIMATION_FRAME / 0 | 0 / 1 (infinite) | ANIMATION 脳4 | 60, 120, 180, 90 | 12脳8; (0,0,12,8) 脳4; frame 0 RGBA32, frames 1鈥? RGB24 (fully opaque; compared to the RGBA reference with A=255) |
| anim-12x8-lossless.webp | webp / ANIMATION | 4 / 4 / 0 | ANIMATION_FRAME / 0 | 2 / 1 | ANIMATION 脳4 | 70, 140, 210, 280 | 12脳8; (0,0,12,8) 脳4; RGBA32 脳4. The still `decode()` verb returns UNSUPPORTED for animated WebP; use `decode_frame` |
| pages-3.tif | tiff / PAGES | 3 / 0 / 3 | PAGE / 0 | 0 / 0 | PAGE 脳3 | none (`has_delay=0`); `animation_timing` 鈫?UNSUPPORTED | pages 6脳4, 3脳5, 8脳2; (0,0,w,h) each; RGBA32, RGBA32, RGB24. ExtraSamples=2 straight alpha preserved; page 2 has no alpha. `animation_frame_count=0` (not an animation) |
| static PNG / JPEG (and content-identical aliases) | png or jpg / SINGLE | 1 / 0 / 0 | ONLY / 0 | 0 / 0 | DEFAULT 脳1 | none (`has_delay=0`) | one image; output format per `info.out_format` (PNG RGBA32/RGB24/GRAY8 as applicable; JPEG RGB24); orientation raw for JPEG with display dims in info |

Corpus classification: 31 inputs 鈫?25 SUPPORTED (18 single-image items:
6 PNG + 9 JPEG + 3 aliases; 2 APNG, 2 GIF, 1 animated WebP, 1 TIFF),
5 CORRUPT (`empty.bin`, `png-signature-only.bin`, `truncated.png`,
`truncated.jpg`, `zero-dim.png`) and 1 UNKNOWN (`unknown.bin`).
`huge-100000x100000.png` is header-SUPPORTED with those dims but full
decode without a budget fails; use region/thumbnail limits to refuse it
pre-flight. Non-animation formats report `animation_timing` UNSUPPORTED and
`has_loop=0`; static/TIFF frames report `has_delay=0` and kind DEFAULT or
PAGE.

Blend/dispose evidence: APNG SOURCE/OVER and dispose NONE/BACKGROUND/PREVIOUS,
GIF disposal/transparency and WebP composition are verified through
**composed-frame equality** 鈥?each decoded frame is byte-exact to the lead
reference (19/19 animation frames, 3/3 TIFF pages, 1/1 cover); those
references were produced independently with Pillow applying the container
blend/dispose rules. Raw per-frame dispose_op/blend_op are not exposed by
`QwImagePixelsFrameInfo` (its public layout is unchanged); they are only in
the lead reference metadata used to generate the expected composed pixels.
The frozen timeline expectation (APNG 100/200/300/100/50 loops 3; cover
200/300 loops 1; GIF dispose2 80/160/240/100 loops 3; optimized
60/120/180/90 loops 0 infinite; WebP 70/140/210/280 loops 2; static/TIFF not
animated) matches the measured facts exactly. Remaining limits:
`frame_info` exposes no raw blend/dispose fields; still images have no
timeline (UNSUPPORTED).

## M7 positional streaming, sessions and cost plans

`include/quirewise/image/pixels.h` appends the M7 streaming surface
(`QwImagePixelsStreamRequest/Info`, `QwImagePixelsStreamPlan`,
`QwImagePixelsStreamSession`); the full contract, cost formulas, sampling
tie rule, fallback table and examples are in
[streaming.md](streaming.md).  Streamed native paths exist for non-animated PNG
(non-interlaced checkpointed rows and static Adam7 seven-pass scans),
uncompressed 24/32-bit BMP `BI_RGB`, baseline JPEG (through
the quirewise-jpeg positional stream API) and TIFF/BigTIFF strips/tiles
(through the quirewise-tiff positional stream API).  Animated PNG, orientation tags 2..8, multi-frame requests, unsupported BMP layouts
and progressive/unsupported JPEG codings are explicit fallbacks
(`supported = 0`, `fallback` set); the Image stream entry never silently
full-decodes.  M7 adds no ICC or gamma transform: streamed pixels are codec
RGBA8 values, colour-space chunks/profiles are skipped and the source file
is preserved.  Unsupported sample layouts are diagnosed rather than
approximated.

TIFF ExtraSamples=1 (associated alpha) is de-premultiplied to straight
RGBA8 (M7 change from the earlier flatten-over-white behaviour): `a8 == 0`
yields RGB 0, otherwise `colour = min(255, floor((2*c8*255 + a8)/(2*a8)))`;
the alpha byte is preserved.  ExtraSamples=2 stays straight and no alpha
returns 255.  De-premultiplication is lossy at low alpha and unrecoverable at
zero alpha; the original resource is never modified.  Streamed TIFF/
BigTIFF pages support 64-bit offsets, multi-page selection through
`frame_index`, strip/tile layouts with uncompressed/PackBits/LZW/Deflate/
CCITT G3/G4/JPEG-in-TIFF compression, and report their working set and
index caps in the plan.


## M7 animation cancellation and long-container open

Image registers its thread-local decode cancel hook
(`qwimage_decode_cancel_poll`) with the WebP package's
`qwwebp_animation_set_cancel` for every borrowed/owned animation, so a jump to
a distant frame can be interrupted between frames and inside canvas
fill/composite/snapshot loops; `QW_WEBP_ERR_CANCELLED` maps to
`QW_STATUS_ERR_CANCELLED`, no partial page is published, and the next request
is unaffected.  GIF/APNG composition already polls the same hook per frame.
Image's positional reader info now also covers animated GIF and WebP: RIFF
VP8X/ANIM/ANMF headers (WebP) and logical-screen/extension/image-descriptor
blocks with LZW sub-block skipping (GIF) are scanned without loading the whole
container, so >256 KiB (and multi-megabyte) long animations open with the
correct frame count and dimensions.
