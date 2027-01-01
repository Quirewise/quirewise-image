# Image build profiles, adapter declarations and ALG3 boundary (M8-A2)

This document is the M8-A2 contract for compile-time format selection, the
runtime capability/adapter declarations, detection precedence/diagnostics and
the boundary to the later ImgProc/Vision scan integration. It does not replace
per-format codec limits in [capabilities.md](capabilities.md).

## 1. Profiles and per-format switches

`QUIREWISE_IMAGE_PROFILE` selects one of:

| Profile | Formats | Dependency intent |
|---|---|---|
| `Minimal` | none | public model and basic operations only; no codec package is searched or linked |
| `Basic` | png, jpg, bmp, gif | PNG, JPEG, BMP/DIB and GIF packages (plus their declared dependencies) |
| `Standard` | Basic + tiff, webp, apng, mng, jng, ico, cur, jp2, jxl, avif, heic, psd, psb, tga, qoi, ppm, pnm, pam, dds, hdr, xbm, xpm, wbmp, dib, ff | mainstream, animation and multi-page formats; no MIFF/LZMA/BZip2 dependency |
| `Professional` | Standard + exr, pfm, dcm, fits, vicar, dpx, sgi, pcx, miff, ras, cal, cin, dcx, viff, otb, mat, wpg, palm, pdb, xv, ipl, pgx, vips (52 formats) | professional/legacy formats; 19 write targets |
| `Full` (default) | Professional + sf3, art, pict, fl32, aai, avs, mtv, xwd, sixel, imtxt (62 formats) + experimental RAW/XCF/PIC assets | preserves the published v0.4 capability set; 22 write targets |
| `Custom` | exact list from `QUIREWISE_IMAGE_FORMATS` (comma/semicolon separated) or the `QUIREWISE_IMAGE_FORMAT_<ID>` cache switches | per-format; package/source closure is derived |

`QUIREWISE_IMAGE_FORMATS` takes precedence over individual
`QUIREWISE_IMAGE_FORMAT_<ID>` switches when non-empty. Unknown ids and an empty
Custom selection are configure errors. `ppm`/`pam` automatically add the shared
`pnm` reader. Format switches are also exposed as `QUIREWISE_IMAGE_FORMAT_<ID>`
for Custom builds.

A format switch controls the registry row, extension/magic rules, probe/decode
dispatch, write target, public build query and the adapter declaration. The
package/source closure is derived: a disabled package (for example
`QuirewiseJpeg`) is not searched and its import library does not appear in the
installed `QuirewiseImageTargets` link interface or the generated package
config/imports. Some enabled formats legitimately pull a package transitively:
`apng`/`mng`/`ico`/`cur` need the PNG package; `dcm` needs JPEG and JP2; `jng`
needs JPEG; `exr`/`psd`/`psb`/`mat` need Deflate; `miff` needs
Deflate/LZMA/BZip2; `cal` needs CCITT; `tiff` needs CCITT through the TIFF
package; `avif`/`heic` need HEIF. Those dependencies are present only when a
format that requires them is enabled (or when the package itself is selected
by an enabled format's transitive dependency). `QUIREWISE_IMAGE_ENABLE_SCAN`
(default ON) controls the public scan session (`src/scan`); with the default
Vision backend it links Vision, disabling it (Off) never links Vision, and all
read/write paths stay intact either way.
Every configure writes `image-build-manifest.json` into the build tree and
(through `cmake --install`) to
`${CMAKE_INSTALL_DATAROOTDIR}/doc/quirewise-image/image-build-manifest.json`.
It is the exact combination list: profile, formats, write targets, direct
runtime packages, experimental codecs, scan helpers and IR-dialect state.

## 2. Runtime capability and adapter declarations

Public headers `quirewise/image/build.h` and `quirewise/image/adapter.h` expose:

- `qwimage_build_profile()`, `qwimage_build_format_enabled(id)`,
  `qwimage_build_format_count()/_at()` and
  `qwimage_build_target_count()/_at()` — authoritative build/profile queries;
- `qwimage_format_info_init()`, `qwimage_format_info(id, out)` and
  `qwimage_format_info_at(index, out)` — a per-adapter declaration with flags
  `PROBE`, `VARIANTS`, `METADATA`, `REGION_DECODE`, `SEQUENCE`,
  `WRITE_TARGET`, `NATIVE_PAYLOAD`, `LIMITS`, plus variant names, generic
  Image pixel-budget maxima and a limitation summary.

Declarations describe what the compiled adapter implements. They are truthful
about partial coverage: only `png`, `jpg`, `gif`, `webp`, `tiff`, `bmp` carry
the metadata flag; here `METADATA` means the header/geometry facts exposed by
`QwImagePixelsInfo` (dimensions, orientation, page/frame counts, alpha mode,
loop facts) and does not promise ICC profiles, XMP/EXIF payload access or
PNG text chunks, which remain outside this ABI; only `png`, `bmp`, `jpg`, `tiff` carry the region-decode
flag (the native streaming path); only `apng`, `gif`, `webp`, `tiff`, `psd`,
`psb`, `dcm`, `dcx` carry the sequence flag; only the 22 write targets carry
`WRITE_TARGET`. `NATIVE_PAYLOAD` means a single-page source keeps its original
encoded bytes as an immutable native block in the Core Fixed view; multi-page
sources expose one Fixed page per selected page rendered as PNG (the limits
string says so). This is an edit/snapshot boundary, not a promise that every
codec has a native byte-level editor.

`qwimage_format_info()` accepts the canonical id and the aliases `jpeg`,
`pjpg`, `tif`, `heif`, `hif`; a disabled/unknown format returns
`QW_STATUS_ERR_UNSUPPORTED` after validating and clearing the caller record.
The Core provider descriptor (`formats`, `extensions`, `magic`), the public
build queries and the write-provider registration all use the same compiled
selection. `qwi_format_capabilities()` in the Image SDK is gated by
`qwimage_build_format_enabled()`; a format absent from the Image build returns
the same `QWI_E_NOT_FOUND` as an unknown format.

## 3. Content, suffix and explicit hint precedence

The adapter/registry contract is deterministic:

1. **Content** (magic/structural probe) has highest priority for byte reads.
   `qwimage_pixels_probe()`, `qwimage_pixels_info()` and `qwimage_pixels_decode()`
   never dispatch to a disabled format.
2. **Explicit format hint** is used only when content is not recognised. If a
   recognised content format differs from the explicit hint, the read uses the
   content format (the hint does not override it) and the provider reports an
   `image/format_hint_conflict` warning.
3. **Filename suffix** is only a hint and never overrides content or an
explicit hint. A conflicting suffix produces an
`image/format_suffix_conflict` warning; when content is unknown, the
explicit hint wins over the suffix.
Only a suffix that belongs to a **compiled/enabled** format is a registered
conflict; a suffix for a disabled format is not recognised (`name_is_supported`
= false) and therefore produces no suffix-conflict warning, while an explicit
hint conflict is still reported.

The Core `qw_read` path performs content detection before provider dispatch;
the Image provider rechecks the chosen format against content and reports the
warnings above. `qwimage_pixels_name_is_supported()` is derived from the
enabled extension table, so a disabled suffix returns false. Diagnostics are
warnings on the Core report; the read still succeeds with the winning format,
and its MIME type/name are derived from that winning format. Explicit provider
requests for a disabled target return `UNSUPPORTED` with an
unsupported/unrecognised diagnostic; there is no fallback to another format.

## 4. Native payload and snapshot boundary

The provider stores the original encoded bytes of a single-page source in a
Fixed image block (the adapter test asserts byte identity and `image/png` MIME
when content is PNG). Adapters operate on borrowed byte spans and public
Quirewise types only; they never receive Image-private objects and the QWIR
layer never rewrites codecs. Image/Core own the arena, immutable blocks,
shared references, copies, undo and old snapshots. Multi-page sources create
one immutable PNG Fixed page per selected page; the original multi-page
container is used while pages are produced and is not retained as a single
editable block. Streaming readers operate on the source bytes under the same
registry selection and report a fallback plan rather than decoding a disabled
format.

## 5. ALG3 engineering-rotation and scan integration boundary

This A2 boundary is defined now; actual migration is ALG3 work:

- **Detection/estimation** belongs to `quirewise-vision` (Image does not call
  it for read/write). **Geometry/rotation/perspective/remap/flatten pixel
  transforms** belong to `quirewise-imgproc` (reusing Pixel/Geometry/Color),
  not to Image or the format codecs.
- Image coordinates the image project: source bytes, previews, applying a
  transform, undo, old snapshots, failure recovery and budgets. A scan command
  may call Vision for a detection result and ImgProc for pixel application,
  but Image/PDF must not reimplement those algorithms and PDF must not link
  Image.
- The integration is a compile-time optional feature: QUIREWISE_IMAGE_ENABLE_SCAN
  (default ON) is the master switch and QUIREWISE_IMAGE_SCAN_BACKEND
  (Off/Vision, default Vision) selects the scan implementation. Vision (the
  only built backend) compiles the public quirewise/image/scan.h session from
  src/scan, links Vision PRIVATE, and installs scan.h; Off omits the
  session and does not link Vision. The M7 Legacy helpers (src/processing/)
  are retired and no longer built; the whole M7 baseline is the fallback.
  Independent of the scan backend, ALG3 Image Phase A makes **ImgProc a
  mandatory direct dependency** of Image for the public generic pixel
  transforms (quirewise/image/transform.h, quarter-turn rotation backed by
  ImgProc); the package config carries ind_dependency(QuirewiseImgproc 0.1
  CONFIG), the manifest lists Imgproc and its runtime dependencies
  Geometry/Color, and the installed headers include transform.h. Thus every
  Image build (including Off) requires ImgProc/Geometry/Color in addition to
  the previous Core/Types/Pixel packages; only Vision remains specific to
  the Vision scan backend. The link interface therefore no longer matches
  the pre-ALG3 A2 baseline; this is an intentional Phase A change.
  Vision combination and ALG3/Phase 4 verification are separate.
- Vision/ImgProc results are plain coordinate/field data (angles, corners,
  homography parameters, displacement fields) in the image's display
  coordinate system; Image alone applies them to pixels and owns the changed
  snapshot. Low-confidence/absent detections never alter the original image
  and never delete a page.

## 6. Building and verification

```powershell
# Full (default) with the published capability set
cmake -S . -B build/full -G Ninja -DQUIREWISE_BUILD_SHARED=ON -DBUILD_TESTING=ON `
  -DCMAKE_PREFIX_PATH="<installed dependency prefix>"
# Minimal with no format package lookup (ImgProc/Geometry/Color still required)
cmake -S . -B build/minimal -G Ninja -DQUIREWISE_IMAGE_PROFILE=Minimal `
  -DQUIREWISE_IMAGE_ENABLE_SCAN=OFF -DCMAKE_PREFIX_PATH="<core/types/pixel/imgproc/geometry/color prefix>"
# Single PNG
cmake -S . -B build/png -G Ninja -DQUIREWISE_IMAGE_PROFILE=Custom `
  -DQUIREWISE_IMAGE_FORMATS=png -DCMAKE_PREFIX_PATH="<prefix>"
# Mixed custom
cmake -S . -B build/mixed -G Ninja -DQUIREWISE_IMAGE_PROFILE=Custom `
  -DQUIREWISE_IMAGE_FORMATS="png;jpg;tiff;webp;exr;gif" -DCMAKE_PREFIX_PATH="<prefix>"
```

`image_build_config_test` runs for every profile and checks profile/format/
target/provider/extension/magic/declaration consistency, plus probe/decode
acceptance of enabled PNG/JPEG/BMP/GIF fixtures and rejection of disabled
ones. The historical full-corpus tests run only when the Full profile is
selected; `image_adapter_contract_test` checks declaration truthfulness,
content-vs-hint/suffix precedence, warning codes and native payload identity.
External C11 and C++17 consumers under `examples/build_config_consumer/` use
only an installed prefix (`find_package(QuirewiseImage CONFIG REQUIRED)`), and
the A2 evidence records consumer builds, DLL imports, exported package config
dependencies and static/shared package sizes for every profile. Full
combinations and every profile are re-verified together at A10.
