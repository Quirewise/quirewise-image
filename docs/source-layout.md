# Source layout, build manifest and pending codec migrations

This document describes the module boundaries of `quirewise-image`, how the
library is built and installed, and which in-tree codec implementations are
scheduled to be replaced by standalone Quirewise codec packages.

## 1. Module boundaries

```
include/quirewise/image/{image.h,pixels.h}   public API (installed)
cmake/sources.cmake                          explicit source manifest
src/provider/      Core provider/registry bridge and read/write verbs
src/registry/      formats, extensions, magic, targets, MIME, read-codec table
src/reader/        decode dispatch, public pixel API, reader operations
src/writer/        public encode API and target dispatch table
src/sequence/      page/frame counting, per-page PNG, indexed frames, WebP animation
src/adapters/      standalone PNG/JPEG/JP2/TIFF/WebP/JXL/HEIF package bridges
src/scan/          public Vision-backed scan session (scan.h installed with Vision)
src/image_pixel_adapter.c  private QwImagePixels -> Quirewise::Pixel adapter
src/formats/<family>/ in-tree codecs: gif, apng, dcx, dicom, psd, exr, tga, qoi, pnm, misc
src/formats/image/ unregistered assets, encoder prototypes and the RAW placeholder
src/core/          shared byte, unicode and natural-sort helpers
src/internal/      private shared header and folder helper
```

Rules that keep the boundaries meaningful:

- **Provider** (`src/provider/image_provider.c`) owns no capability tables. Its
  format, extension, magic, target and MIME data come from the registry, and
  its read/write verbs only adapt Core types to the reader/sequence/registry
  interfaces.
- **Registry** (`src/registry/image_registry.{h,c}`) is the single source of
  truth for what is advertised as readable/writable and for the ordered
  read-codec dispatch table. Adding or removing a format, extension, magic rule
  or write target happens here and nowhere else.
- **Reader** (`src/reader/`) walks the registry's read-codec table; it does not
  keep its own probe chain. `image_api.c` implements the public pixel contract
  (budgets, cancellation, ownership) and delegates frames to the sequence
  module.
- **Writer** (`src/writer/image_encode.c`) implements the public encode contract
  and maps each `QwImageEncodeFormat` to exactly one encoder through an explicit
  table. Target-name mapping for provider transcode/raster lives in the
  registry.
- **Sequence** (`src/sequence/`) owns frame/page counting, per-page PNG
  emission and indexed frame selection. `image_webp_animation.c` is a thin
  adapter over the standalone WebP package's animation compositor; the
  multi-frame work also exposes `qwimage_webp_animation_frame_page()` for indexed frame
  access and the provider pages, while `apng_codec.c` owns APNG fdAT assembly
  and canvas composition. Neither duplicates VP8/VP8L or PNG compositing.
- **Adapters** (`src/adapters/`) translate between Image's plain internal types
  and standalone codec packages (PNG, JPEG, JPEG 2000, TIFF, WebP, JPEG XL,
  HEIF). Formats may include the adapter header; adapters never include
  in-tree format codec headers, and only the packages' public headers are
  included.
  The TIFF adapter additionally has a private
  `tiff_adapter.h` for the `QwTiffPageInfo` metadata bridge so `adapters.h`
  does not pull the package header into every translation unit.
  The HEIF adapter reaches AV1 and HEVC only through the `quirewise-heif`
  public header, never through `quirewise/av1` or `quirewise/hevc` directly.
- **Formats** (`src/formats/<family>/` and `src/formats/image/`) contain the
  in-tree codec implementations. Family directories group codecs by format
  (`gif`, `apng`, `dcx`, `dicom`, `psd`, `exr`, `tga`, `qoi`, `pnm`, `misc`);
  `src/formats/image/` keeps only the unregistered assets, the shared encoder
  prototypes and the RAW placeholder. See
  [format-families.md](format-families.md). Formats depend on the shared
  private header, the small core helper headers and the adapter header where a
  package is required (for example APNG, ICO/MNG embedded PNG). They never
  include provider, reader, writer or registry headers.
  APNG (`src/formats/apng/apng_codec.c`) uses the pixel adapter for
  straight-alpha OVER composition; all other family codecs stay self-contained.
- **Core** (`src/core/`) contains only byte/unicode/sort helpers; it has no
  dependency on any other Image module.
- **Pixel adapter** (`src/image_pixel_adapter.c` + private
  `src/internal/image_pixel_adapter.h`) maps `QwImagePixels` onto the
  standalone `Quirewise::Pixel` package (conversion, sampling and source-over
  composition). It implements no generic pixel algorithm itself and is not
  installed.
- **Scan** (src/scan/) is the public Vision-backed scan session
  (quirewise/image/scan.h), built by default; the M7 Legacy
  src/processing/ helpers are retired and no longer built (M7 remains the
  fallback). See [format-families.md](format-families.md) section 5.
- **Internal** (`src/internal/`) holds the shared private header
  (`image_internal.h`) and the private folder-listing helper. They are not
  part of the public contract; `image_folder.h` is never installed.

No format, extension, magic rule, MIME type or target list is duplicated
outside `src/registry/image_registry.c`.

## 2. Explicit source manifest

`CMakeLists.txt` includes `cmake/sources.cmake` and compiles exactly the files
listed there. `file(GLOB ...)` is not used; a clean build is deterministic and
a new source file must be added to the manifest explicitly. `tests/`, `tools/`
and `examples/` are test/tooling assets and are not part of the library
sources.

When adding a source:

1. add the file under the appropriate `src/` boundary directory;
2. add it to the matching variable in `cmake/sources.cmake`;
3. update this document and `docs/capabilities.md` if the public capability
   surface changes.

## 3. Build, test and install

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

`QUIREWISE_HEIF_SOURCE_DIR` is intentionally not supported: the HEIF, AV1 and
HEVC codecs are consumed as installed CMake packages (`QuirewiseHeif 0.1`
with `find_dependency(QuirewiseAv1 0.1)` and `quirewise-hevc 0.1`), so build
and install `quirewise-av1`, `quirewise-hevc` and `quirewise-heif` into a
shared prefix first. Image links `Quirewise::HeifStatic` for static builds
(`QUIREWISE_BUILD_SHARED=OFF`) and `Quirewise::Heif` for shared builds.

Installed layout:

- `include/quirewise/image/image.h`, `include/quirewise/image/pixels.h` (plus
  the public headers of the declared dependencies);
- `lib/libquirewise_image.a` (or the platform shared library) and its
  dependencies;
- `lib/cmake/QuirewiseImage/` package files exporting `Quirewise::Image`.

Private headers under `src/` and this document are not installed. Downstream
projects consume the package with `find_package(QuirewiseImage CONFIG
REQUIRED)` and link `Quirewise::Image`. `examples/minimal_consumer.c` is a
public-header-only consumer.

## 4. Old path → new path mapping

The pre-layering tree was collected from `src/v03/**` with a recursive glob.
The mapping is:

| Old path | New path |
| --- | --- |
| `src/image_provider.c` | `src/provider/image_provider.c` |
| `src/image_reader.c`, `src/image_reader.h` | `src/reader/image_reader.{c,h}` |
| `src/image_pages.c` | `src/sequence/image_pages.c` |
| `src/v03/image/src/core/*` | `src/core/*` |
| `src/v03/image/src/formats/image/image_internal.h` | `src/internal/image_internal.h` |
| `.../formats/image/image_api.c`, `image_decode.c` | `src/reader/image_api.c`, `src/reader/image_decode.c` |
| `.../formats/image/image_encode.c` | `src/writer/image_encode.c` |
| `.../formats/image/png_decoder.c` | `src/adapters/png_adapter.c` |
| `.../formats/image/image_folder_parser.c` | `src/internal/image_folder.c` |
| `.../formats/image/image_processing_api.c` | `src/processing/image_processing.c` |
| `.../formats/image/image_name.c`, `image_name.h` | removed; name-hint logic now lives in the registry extension table |
| `.../formats/image/*` (all other codecs and headers) | `src/formats/image/*`, then grouped by family (below) |

Changes after the layering:

| Old path | Current path |
| --- | --- |
| `src/formats/image/tiff_parse.c`, `tiff_decode.c`, `tiff_decode.h`, `tiff_private.h` | removed; `src/adapters/tiff_adapter.{c,h}` + `quirewise-tiff` |
| `src/writer/image_encode.c` TIFF block | removed; `qwimage_tiff_encode` in `src/adapters/tiff_adapter.c` |
| `src/formats/image/{gif_codec,gif_encode}.c` | `src/formats/gif/` |
| `src/formats/image/apng_codec.c` | `src/formats/apng/` |
| `src/formats/image/dcx_codec.c` | `src/formats/dcx/` |
| `src/formats/image/dcm_codec.c` | `src/formats/dicom/` |
| `src/formats/image/psb_codec.c` | `src/formats/psd/` |
| `src/formats/image/{exr_codec,exr_dwa,exr_piz}.c` | `src/formats/exr/` |
| `src/formats/image/tga_codec.c` | `src/formats/tga/` |
| `src/formats/image/qoi_codec.c` | `src/formats/qoi/` |
| `src/formats/image/pnm_codec.c` | `src/formats/pnm/` |
| `src/formats/image/*` (44 other single-file codecs incl. `xpm_color_names.{c,h}`) | `src/formats/misc/` |
| `src/formats/image/scan_{geometry,advanced_geometry,tone}.{c,h}` | `src/processing/` |
| `src/internal/image_processing.{c,h}` | `src/processing/` |

New files introduced by the layering and later migrations:

- `src/registry/image_registry.{h,c}` — registry tables and accessors;
- `src/adapters/adapters.h`, `jpeg_adapter.c`, `jp2_adapter.c`,
  `tiff_adapter.{c,h}`, `webp_adapter.c`, `jxl_adapter.c`, `heif_adapter.c` —
  package adapter boundary;
- `src/sequence/image_sequence.h`, `image_webp_animation.c` — sequence API and
  the WebP animation hooks (an adapter over the standalone package's
  `qwwebp_animation_*` API);
- `src/processing/*` — private scan-correction module;
- `src/image_pixel_adapter.c`, `src/internal/image_pixel_adapter.h` — private
  `QwImagePixels` -> `Quirewise::Pixel` adapter (the pixel adapter);
- `docs/source-layout.md`, `docs/capabilities.md` — this document and the
  capability statement; `docs/format-families.md` — family/index/scan
  semantics.

The former `src/formats/image/webp_frame.c` and the old in-tree WebP
animation implementation were removed together with the WebP codec sources.

## 5. Codec migration status

All seven standalone codec packages are wired in and consumed through their
installed public headers; the in-tree implementations they replace were
removed after equivalence and installation-consumer evidence. The registry
entry for each family is the switch point: a migration adds an adapter that
calls the standalone public header, updates the read-codec table and/or
write-target table, and only then removes the in-tree sources, the matching
`tests/data` corpus and the private declarations.

| Format family | In-tree status | Standalone package | Notes |
| --- | --- | --- | --- |
| AV1 / AVIF | **migrated**: `av1_*.c/.h`, `image_avif.c`, `heif_parser.c`, `heif_item.{c,h}` and the old AVIF encode placeholder removed; `src/adapters/heif_adapter.c` added | `quirewise-av1`, `quirewise-heif` | AVIF decode/encode via `quirewise-heif` -> `quirewise-av1`; HEIF container code lives in the package. |
| HEVC / HEIC | **migrated**: `hevc_*.c/.h`, `image_heic.c` and the old HEIC encode placeholder removed | `quirewise-hevc`, `quirewise-heif` | HEIC decode/encode via `quirewise-heif` -> `quirewise-hevc`; no in-tree HEVC/HEIF sources remain. |
| WebP | **wired**: in-tree sources removed; `src/adapters/webp_adapter.c` and `src/sequence/image_webp_animation.c` call `quirewise/webp/webp.h`; read table entry; provider frame count/access | `quirewise-webp` | Static read/encode and animation hooks; the animation reader is internal, not public. |
| JPEG XL | **wired**: in-tree sources removed; `src/adapters/jxl_adapter.c` calls `quirewise/jxl/jxl.h`; read table entry | `quirewise-jxl` | Lossless Modular subset; no Image write target. |
| TIFF | **wired**: in-tree sources removed; `src/adapters/tiff_adapter.{c,h}` calls `quirewise/tiff/tiff.h` | `quirewise-tiff` | Default write rules, multi-page IFD index, alpha formula and error mapping are pinned by `image_tiff_adapter_test`; TIFF-package backlog X01–X21 remains unsupported. |
| BMP / DIB | **wired**: in-tree `src/formats/misc/bmp_decoder.c` and `dib_codec.c` removed; `src/adapters/bmp_adapter.c` calls `quirewise/bmp/bmp.h` for BMP/DIB decode and the 24-bit writer | `quirewise-bmp` | Image uses the package's IMAGE compatibility profile; PDF uses its strict PDF profile through the same package. Icon-embedded DIB remains on the ICO/CUR migration path. |
| PNM / QOI / TGA | **wired**: in-tree `src/formats/{pnm,qoi,tga}/*_codec.c` and the TGA/PAM/QOI/PPM sections of `simple_encode.c` removed; `src/adapters/{pnm,qoi,tga}_adapter.c` call the package public headers | `quirewise-pnm`, `quirewise-qoi`, `quirewise-tga` | Default writers preserve the historical simple bytes; PNM page-encoder and QOI optimized-encoder implementations remain explicit package APIs. |
| ICO / CUR | **wired**: in-tree `src/formats/misc/icon_codec.c` removed; `src/adapters/ico_adapter.c` calls `quirewise/ico/ico.h` (package delegates embedded DIB to `quirewise-bmp` and PNG payloads to `quirewise-png`) | `quirewise-ico` | Read-only; best/largest-area selection and per-entry decode preserved; raw entry/hotspot metadata is a package-only read accessor. |
| GIF | **wired**: in-tree `src/formats/gif/gif_codec.c` and `gif_encode.c` removed; `src/adapters/gif_adapter.c` calls `quirewise/gif/gif.h` and `gif_meta.h` | `quirewise-gif` | Image keeps timeline/scheduling, cancellation/accounting callbacks and the public animation-writer wrapper; GIF decode/encode/metadata rules live in the package. |
| Pixel / sampling | **partly wired**: `src/image_pixel_adapter.c` maps `QwImagePixels` to `Quirewise::Pixel`; scan correction stays in Image (private `src/processing/`, pinned by `image_scan_test`); legacy raster sampling in `src/reader/image_reader.c` | `quirewise-pixel` | Generic pixel helpers live in Pixel; PDF path coverage, hinting, transparency groups and soft masks stay in PDF. |

The WebP and JPEG XL in-tree `webp_*` / `jxl_*` sources (including the
`webp_frame.c` helper), the old WebP animation implementation and the JXL
encode placeholder were removed once the packages passed equivalence. Image
now consumes `quirewise/webp/webp.h` and `quirewise/jxl/jxl.h` through
`src/adapters/{webp,jxl}_adapter.c`, the read table and write table entries in
the registry, and the WebP animation hooks in `src/sequence/`. The WebP tests
and fixtures from `tests/data/webp/` are retained (plus the animation
composition fixtures); the JPEG XL fixtures in `tests/data/formats/jxl_*` are
retained and extended with the container/grayscale/unsupported samples.

HEIF migration notes: the 14 AVIF/HEIC codec fixtures and their RGB24
references remain under `tests/data/formats/` (they are byte-identical to
`quirewise-heif/tests/data/known/`), and the independent HEIF YUV, orientation
and negative corpora copied from the pinned `quirewise-heif` source live under
`tests/data/heif/`. The `avif`/`heic` write targets replace the old placeholder
entry points; `tests/image_heif_integration_test.c` pins the equivalence and
negative status mapping. The dead `codec_bits.{c,h}` helper was deleted with
the last in-tree users.

The only remaining placeholder is the RAW decoder in `optional_codec_stubs.c`;
it always returns `UNSUPPORTED` and is not counted as supported.

Unregistered assets (none counted as supported):

- `raw` — kept as signature-only recognition in `raw_parser.c`; decode
  placeholder; not advertised, not counted as supported.
- `xcf`, `pic` — kept as experimental decoders reachable through `pixels.h`
  decode for backwards compatibility; not registered, not probed, not counted.
  XCF has one crafted in-memory zlib-tile test; PIC has no fixture.
- `icns` — moved to the standalone `quirewise-icns` package (direct verification
  only); Image has no ICNS implementation, dispatch entry or registry entry.
- `pcd` — removed (pure placeholder; probe always returned 0).
