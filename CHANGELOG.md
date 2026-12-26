# Changelog

## 0.10.0

- GIF encoder budget failures: `GifBuffer` now distinguishes the 64 MiB
  output cap from allocation failure, and both the still encoder and
  `qwimage_pixels_encode_gif_animation()` return
  `QW_STATUS_ERR_RESOURCE_LIMIT` (with zeroed animation outputs) when the
  output/compressed budget is exhausted. `image_gif_compose_test` now
  exercises the 64 MiB animation output budget with repeated incompressible
  4096x1 GRAY8 frames and asserts `RESOURCE_LIMIT` (**183→185 checks**);
  `gif_encode.c` comments and `docs/capabilities.md` no longer claim GIF
  has no animation write support.
- Animated GIF write: new public `qwimage_pixels_encode_gif_animation()`
  (pixels.h) encodes same-size GRAY8 or RGB24 borrowed frames to a GIF89a
  with a fixed 256-entry global palette, full-canvas frames, disposal 1,
  no transparency, per-frame delays rounded to centiseconds and a
  NETSCAPE2.0 loop count (0 infinite). The existing GIF index helper now
  respects row stride for GRAY8/RGB24; `image_gif_compose_test` round-trips
  three frames (100/25/250 ms rounded to 100/30/250 ms, loop=2), decodes
  each palette-exact color, checks invalid frame/loop inputs with zeroed
  outputs, covers GRAY8 animation identity colors and padded-stride
  GRAY8/RGB24 still GIF inputs (155→**183 checks**). README/capabilities
  updated; no other
  encoder or composition behavior changed.
- `image_frame_index_test` now includes `gif_dispose_4x4.gif` in its
  provider-pagination matrix (four frames; page PNG emission equals
  `decode_frame` for the composed disposal frames); README's stale GIF
  composition backlog note was updated to the implemented behavior.
- Animation timing query: new `qwimage_pixels_animation_timing()` (pixels.h)
  returns a frame's delay in milliseconds plus loop count and `has_loop` for
  GIF (GCE centiseconds x10, NETSCAPE2.0/ANIMEXTS1.0 loop), APNG (fcTL
  delay_num/delay_den floor to ms, acTL num_plays) and animated WebP (ANMF
  duration/loop); non-animation inputs return `QW_STATUS_ERR_UNSUPPORTED`,
  out-of-range frames `INVALID_ARGUMENT` with outputs zeroed.
  `image_gif_compose_test` checks GIF 100 ms/infinite-loop, APNG 40 ms/loop 0
  and WebP 100/120/140 ms/loop 2 (135→**149 checks**). README/docs/pixels.h
  and the private sequence contract were updated; encoders and composition
  APIs are unchanged.
- GIF animation composition/disposal: `qwimage_gif_decode_frame()` now
  composes frames onto the logical screen canvas instead of returning each
  frame independently against the background. It walks preceding frames,
  applies partial-frame offsets and transparent-pixel skipping, and applies
  graphic-control disposal method 2 (clear the frame rectangle to the logical
  screen background) and method 3 (restore the previous canvas); methods 0/1
  (and reserved 4..7) leave the canvas unchanged. Frame 0/default decode keeps
  its previous result for full-canvas opaque frames. New
  `image_gif_compose_test` and `tests/data/formats/gif_dispose_4x4.gif` cover
  frames 0..3 with blue/green/yellow partial frames and disposal 2/3;
  `image_public_api_test` and `image_frame_index_test` continue to pass.
  Delay/loop metadata exposure remains unchanged.
- Optional QWIR image dialect (`Quirewise::ImageIr`, off by default): building
  with `-DQUIREWISE_IMAGE_BUILD_IR_DIALECT=ON` adds
  `include/quirewise/image/image_ir.h`, the `quirewise_image_ir` library and
  the `qwir_image_register_dialect()` entry point. It registers the
  `org.quirewise.image` version-1 `Canvas` (OBJECT), `Rgba8Image` (RESOURCE)
  and `Placement` (OBJECT) types with their exact required properties and
  links `Quirewise::Ir` only; the default build, install set and exported
  targets are unchanged. The dialect header documents pixel origin, straight
  RGBA8 semantics, placement ordering/overwrite rules and sharing identity.
  `tests/image_ir_test.c` builds the 32x16 host fixture and verifies the
  dialect through the public IR API, QWIR text/binary round trips and
  structural rejections.
- Multi-frame composition and pagination: APNG frames are now
  composed properly. `src/formats/apng/apng_codec.c` parses the full chunk
  stream, assembles all IDAT/fdAT chunks of a frame, decodes each frame
  through `quirewise-png` and composites onto a transparent canvas with
  `fcTL` offsets, blend SOURCE/OVER and dispose NONE/BACKGROUND/PREVIOUS,
  preserving straight alpha. `acTL num_frames` must equal the actual `fcTL`
  count; mismatches, missing frame data, bad sequence numbers and bad CRCs
  fail instead of returning a page. The baseline APNG failure samples now give the 2×1
  red+blue second frame for both single and split fdAT. WebP animation frame
  count and indexed frames are wired through the WebP package into
  `image_sequence_page_count`/`decode_frame`/`page_png` and the provider
  (`metadata.page_count == fixed.page_count`, one Fixed page per frame; the
  still verb keeps returning `UNSUPPORTED` for animated containers).
  The provider no longer skips a page that fails to render; page-count and
  per-page errors fail the read. GIF/TIFF/DICOM/DCX/PSD/APNG/WebP index
  semantics are documented in `pixels.h`, `README.md` and
  `docs/format-families.md`. New tests: `image_apng_compose_test`,
  `image_webp_animation_provider_test`, `image_frame_index_test`; the
  baseline APNG failure fixtures are registered in `tests/data/formats/` and `PROVENANCE.md`.
  APNG writing and frame-duration metadata in the Core IR remain open.
- WebP: static WebP decoding, static lossless encoding and animated-frame
  access now delegate to the standalone `quirewise-webp` package (1.0.0,
  `Quirewise::Webp`). The in-tree `webp_*` codec sources (parser, VP8, VP8L,
  ALPH, encoder, frame helper), the duplicated animation compositor and the
  VP8 white-box tests were removed; `src/adapters/webp_adapter.c` and
  `src/sequence/image_webp_animation.c` are thin adapters over the package
  public header. Still decode preserves alpha: transparent stills become
  straight `RGBA32` (no white compositing), opaque stills `RGB24`; `RGBA32`
  can now be written to the `webp` target via lossless VP8L. Animated input is
  rejected by the still verb; canvas/frame metadata and RGBA/RGB24 snapshots
  are exposed through the internal sequence hooks for the later multi-frame work, which wires
  provider page count/frame access and the multi-page silent-drop fix (see the
  multi-frame entry above).
- JPEG XL: decoding now delegates to the standalone `quirewise-jxl`
  package (0.9.0, `Quirewise::Jxl`); the in-tree `jxl_*.{c,h}` decoder and the
  dead `qwimage_jxl_encode_page` `-5` placeholder were removed. Supported
  lossless Modular streams (bare, `jxlc`/`jxlp`, ANS/prefix, 8-bit Image
  output as RGB24) decode to the libjxl references; VarDCT/lossy,
  alpha/extra channels, palette and every other unsupported subset are
  detected as JPEG XL and rejected with `UNSUPPORTED`. Image keeps its
  20-target write table (no JXL write target); the package's real lossless
  encoder output is verified to decode through Image. `codec_bits` stays
  in-tree for AV1/HEVC (deleted later with the HEIF migration).
- WebP/JPEG XL tests: `quirewise_image_webp_animation_test` now exercises the WebP-package-backed
  animation hooks (11-frame VP8L, 3-frame VP8 100/120/140 ms, blend/dispose/
  background/alpha fixtures, legacy RGB24 goldens, RGBA snapshots, random
  access, malformed/truncated/limits and deterministic mutation);
  `quirewise_image_webp_jxl_adapter_test` covers static/transparent WebP,
  RGBA32 encode round-trip, JXL containers/grayscale/unsupported rejection and
  the provider surface. `tests/data/webp` keeps all 41 legacy fixtures (plus
  four WebP composition/metadata fixtures); `tests/data/formats/jxl_*` keeps
  the shared corpus sample and adds JXL-package container, grayscale and unsupported fixtures.
  CTest: 67/67 (the 60 pre-existing tests plus WebP package 2, JXL package 4 and the new adapter test).
- HEIF, AVIF and HEIC: AVIF/HEIC decode and encode now go through the standalone
  `quirewise-heif` package (AV1 via `quirewise-av1`, HEVC via
  `quirewise-hevc`). The in-tree AV1, HEVC and HEIF implementations
  (`av1_*`, `hevc_*`, `image_avif.c`, `image_heic.c`, `heif_*`, the AVIF/HEIC
  encode placeholders and the AV1 table generators) were removed; the new
  `src/adapters/heif_adapter.c` maps HEIF items and statuses onto Image's page
  and `QwStatus` contracts. `QwImageEncodeFormat` gains `QWIMAGE_ENCODE_AVIF`
  (lossless) and `QWIMAGE_ENCODE_HEIC` (8-bit 4:2:0 QP 26) appended after the
  original 20 values; the write-target registry grows from 20 to 22 entries.
  15 independent `irot`/`imir`/`clap` fixtures, 58 negative fixtures, the
  independent YUV references and the new `quirewise_image_heif_integration_test`
  pin the migration; CTest: 61/61. `codec_bits.{c,h}` is retained per the
  layering pending-migration list. Builds now require the installed
  `QuirewiseHeif` package on `CMAKE_PREFIX_PATH`; the finalization work later
  deleted the then-unreferenced `codec_bits.{c,h}` and the dead AVIF/HEIC
  placeholders.
- Layering: sources are reorganized into `src/{provider,registry,reader,writer,sequence,adapters,formats,core,internal}`
  with explicit boundaries; the `file(GLOB_RECURSE src/v03/*.c)` build is
  replaced by the explicit manifest in `cmake/sources.cmake`. Public headers
  remain `quirewise/image/image.h` and `quirewise/image/pixels.h`; ABI is
  unchanged. See `docs/source-layout.md`.
- Registry: formats, extensions, content signatures, write targets, MIME types
  and the ordered read-codec table now live in `src/registry/image_registry.c`.
  `qwimage_pixels_name_is_supported` is derived from the registry extension
  table and now accepts the added `avs`, `mtv`, `xwd`, `sixel`, `imtxt`,
  `viff`, `otb`, `mat`, `j2c/jpf/jpx`, `dicom` and `farbfeld` hints while
  rejecting unregistered `.pic`, `.icns`, `.xcf`, `.pcd`, `.rgb`, `.rgba` and
  `.bw` hints.
- Detection: common no-ID/no-colormap TGA headers are detected as `tga`
  instead of `cur`; XWD, MATLAB and ImageMagick-TXT gain content signatures;
  the public probe now agrees with the registry for DCX and other formats that
  were previously omitted. The WebP probe is signature-based so malformed
  WebP containers reach the decoder and report `FORMAT` instead of
  `UNSUPPORTED`.
- Unregistered assets: the pure `pcd` placeholder was removed; `raw` remains
  signature-only with a placeholder decoder and is not advertised; `xcf`/`pic`
  decoders remain decode-only/experimental; `icns` stays unwired. None are
  counted as supported. All in-tree codecs have since migrated to their
  standalone packages (AV1/HEIF, HEVC/HEIC, WebP, JPEG XL and TIFF); only the
  unregistered assets, shared encoder prototypes and the RAW placeholder remain
  in `src/formats/image/`. See `docs/capabilities.md` and
  `docs/source-layout.md`.
- Tests: new `quirewise_image_registry_test` covers table consistency, one
  probe+decode sample per registered format, detection/extension fixes,
  provider routing and negative paths. CTest: 60/60.
- Pixel adapter: add the private `QwImagePixels` -> `Quirewise::Pixel` (Quirewise Pixel) adapter
  (`src/image_pixel_adapter.c`, `src/internal/image_pixel_adapter.h`) with
  area-aligned sampling policies (`AREA` for the general path, `BILINEAR` for
  interior magnification, `NEAREST`), white-flatten and source-over
  composition helpers, explicit `Quirewise::Pixel` dependency and hand-vector
  tests. The legacy page-raster path is unchanged in this change; PDF raster
  integration is tracked separately and sequence composition is covered by the multi-frame work.
- PNG: static PNG decoding/encoding now delegates to the standalone
  `quirewise-png` package through its public API. Alpha/tRNS PNGs decode to
  straight `QWIMAGE_PIXEL_RGBA32` (no white compositing), and RGBA32 encodes
  to PNG colour type 6; see the README "PNG codec" and extension-roadmap
  sections.
- PNG: removed the duplicate in-tree PNG decoder/encoder and the unused
  `qwimage_png_write_page_stream_payload` declaration; APNG local frames /
  multiple `fdAT` and transparent PNG-to-PDF write-back remain open work.
- TIFF: TIFF/BigTIFF decoding, single-page encoding and page metadata now
  delegate to the standalone `quirewise-tiff` package through
  `src/adapters/tiff_adapter.{c,h}`; the in-tree TIFF reader/writer and the
  TIFF write block in `image_encode.c` were removed. A new dependency
  (`Quirewise::Tiff`, `find_dependency(QuirewiseTiff)`) is installed and
  exported. Multi-page index remains IFD order; alpha-over-white keeps the
  historical formula; provider magic now also recognises BigTIFF (`II+\0`,
  `MM\0+`) so `qw_read` routes BigTIFF sources without a hint. Error
  classification follows the TIFF package: corrupt/cyclic directories report `FORMAT`
  (old: `DECODE`), out-of-range pages `INVALID_ARGUMENT`; the documented
  CCITT WhiteIsZero and CMYK+JPEG corrections apply.
- Format families: codecs grouped into family directories under `src/formats/`
  (`gif`, `apng`, `dcx`, `dicom`, `psd`, `exr`, `tga`, `qoi`, `pnm`, `misc`);
  the Gray8 scan-correction helpers moved to the private `src/processing/`
  module (behaviour unchanged, pinned by `image_scan_test`). See
  `docs/format-families.md`. `raw` (probe only), `xcf`/`pic` (experimental)
  and `icns` (unwired) are kept and documented as not supported.
- TIFF/format-family tests: new `quirewise_image_tiff_adapter_test` (metadata, multi-page
  frames against per-page references, error mapping, alpha/endian samples,
  BigTIFF provider routing, page ranges, provider write, encode round trips,
  the TIFF package multi-page write) and `quirewise_image_scan_test`; the format matrix
  gained `gray4_16x12.tif`, `packbits_rgb_24x16.tif` and `palette4_16x12.tif`.

### Initial capabilities

- JPEG 2000 alpha: QwImagePixelFormat gains QWIMAGE_PIXEL_RGBA32 and
  qwimage_decode maps RGBA32 pages to it (4 channels) instead of rejecting
  them; the JP2 profile matrix test expects RGBA32 for alpha fixtures.
