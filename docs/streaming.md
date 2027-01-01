# Positional streaming regions, sessions and cost plans (M7)

This document is the public contract for the M7 streaming surface in
`include/quirewise/image/pixels.h`.  It is append-only on top of the M6
browse API: the existing whole-image `_from` calls keep their behaviour and
ABI.  The new request/info fields and the `QwImagePixelsStreamPlan`,
`QwImagePixelsStreamSession` declarations are M7 additions; callers must set
`struct_size` to the size of the header they compile against.

## 1. What is streamed

`qwimage_pixels_stream_plan_from()`, `qwimage_pixels_stream_session_create()`,
`_decode()` and the stateless `qwimage_pixels_decode_stream_from()` read only
the bytes they need through `QwImagePixelsReader.read_at` (positional,
64-bit offsets) and return a tight, top-down, **straight RGBA8** image of
`out_width * out_height * 4` bytes.  `Pixels` is owned by the caller through
the normal `QwImagePixels` release path.  No full compressed input, full
frame or full pixel buffer is allocated on a native stream path.  The entry
never silently falls back to a full decode: layouts without a native path
return `QW_STATUS_ERR_UNSUPPORTED` with `out_info->fallback` set, and the
caller decides whether an explicit full decode fits its own budget.

Native paths in this revision:

| Format | Path (`out_info->path`) | What it reads | Notes |
|---|---|---|---|
| PNG, non-animated (non-interlaced or Adam7) | `SEQUENTIAL_SCAN` (3) | header; non-interlaced rows from the nearest 4 MiB checkpoint to the target bottom; Adam7 scans all seven pass row sequences | checkpoint/session index in the PNG package, 10 MiB index cap; Adam7 keeps no checkpoints (cold == warm == total pass rows) and uses one full-width row of working memory |
| BMP 24/32-bit `BI_RGB` uncompressed | `NATIVE_REGION` (2) | header + only the needed slice of each target row | top-down and bottom-up rows, row padding, direct row seek |
| JPEG baseline (E package `e404b25`+) | `SEQUENTIAL_SCAN` (3) | header + MCU rows from the nearest checkpoint to the target bottom | progressive/multi-scan/CMYK/12-bit/arithmetic sources currently return `FORMAT_NOT_NATIVE` |
| TIFF/BigTIFF (F package `4055837`+) | `NATIVE_REGION` (2) | header/IFD + only the strips or tiles covering the request | uncompressed/PackBits/LZW/Deflate/CCITT G3/G4/JPEG strips or tiles, 64-bit offsets, multi-page |

Explicit fallbacks (`plan.supported == 0`, `plan.fallback`):

| Condition | Fallback |
|---|---|
| interlaced PNG (Adam7) with a PNG package that lacks Adam7 streaming | `QWIMAGE_STREAM_FALLBACK_INTERLACED` (the updated PNG package streams static Adam7 natively) |
| animated PNG or non-default frame | `QWIMAGE_STREAM_FALLBACK_FRAME_KIND` |
| orientation tag 2..8 (JPEG/TIFF/PNG eXIf detected through `info`) | `QWIMAGE_STREAM_FALLBACK_ORIENTATION` |
| format/layout without a native stream path (BMP RLE/bitfields/palette, JPEG progressive or unsupported coding, TIFF unsupported layout, other formats) | `QWIMAGE_STREAM_FALLBACK_FORMAT_NOT_NATIVE` |
| request caps below required cost | `BUDGET_WORKING` / `BUDGET_OUTPUT` (decode returns `RESOURCE_LIMIT` before the first allocation) |

`plan.fallback_*` always carries estimates for a caller-chosen full-decode
fallback: `fallback_input_bytes` (declared source size), `fallback_native_bytes`
(decoded native frame estimate), `fallback_output_bytes` (RGBA output at full
stored size) and `fallback_peak_bytes` (sum).  These are estimates for the
caller's budget decision, not a promise that the fallback path allocates
exactly that much.

## 2. Coordinates, sampling and tie rule

`x, y, width, height` are a window in **stored pixels** (no orientation
applied).  `out_width/out_height` of 0 select the window size.

- sampling 0 or 1 (`QWIMAGE_SAMPLE_NEAREST`): nearest neighbour inside the
  window, mapping output pixel `(ox,oy)` to
  `x + floor((2*ox+1)*width / (2*out_width))` (likewise y), clamped to the
  window's last pixel.  An exact tie rounds **up** (the larger source
  coordinate).  This is the frozen M7 mapping (`D/corpus` v2
  `fit_sampling_revision=v2-integer-formula`), not Pillow's floating-point
  `resize(NEAREST)` tie behaviour.
- sampling 2: rational whole-page scale.  `x = y = 0` is required.
  `scaled_w = max(1, round(width * scale_num / scale_den))` (round-half-up),
  same for height.  Output pixel `ox` uses `scaled_x = scale_origin_x + ox`;
  scaled coordinates outside `[0, scaled_w) x [0, scaled_h)` leave the
  pre-zeroed output transparent black `(0,0,0,0)`; otherwise
  `sx = min(width-1, floor((2*scaled_x+1)*width / (2*scaled_w)))`, likewise
  y with `height` and `scaled_h`, and the window is the whole page.  The
  denominators are the rounded scaled content dimensions per axis, not the
  unrounded scale ratio; this matters when `width*scale_num/scale_den` or
  `height*scale_num/scale_den` is not integral (e.g. 18000x10000 at 8/75 ->
  scaled 1920x1067).  PNG, JPEG, TIFF and BMP streams share this formula, so
  the formats agree pixel-for-pixel on fit views.

Out-of-window/output range requests return `QW_STATUS_ERR_INVALID_ARGUMENT`.
Invalid scale fields (zero numerator/denominator, x/y non-zero in sampling 2)
are rejected.  Overflow of scaled geometry or of `out_w*out_h*4` returns
`RESOURCE_LIMIT`.

## 3. Costs, reservation and budgets

`QwImagePixelsStreamPlan` (returned without allocating codec buffers; PNG/TIFF/
BMP plans on a session perform no source reads, JPEG plans run the package's
non-allocating header probe):

| Field | Meaning |
|---|---|
| `working_bytes` | per-call transient peak: row/block buffers, codec scratch, fixed inflate/JPEG/TIFF state.  Same value cold or warm; excludes output and session-resident index. |
| `session_bytes` | fixed session overhead: `sizeof(Image session)` rounded plus the package session's `*_session_fixed_bytes()` when applicable, plus 1 KiB Image overhead upper bound. |
| `index_limit_bytes` | hard cap of the session's growable index: PNG 10 MiB, JPEG 1 MiB, TIFF 8 MiB, BMP 0.  Sessions never exceed it. |
| `index_bytes` | current resident index bytes (informational; <= limit). |
| `output_bytes` | `out_width * out_height * 4` (0 when unsupported). |
| `cold_rows_scanned` / `warm_rows_scanned` | estimate of source rows/decoded block rows; warm uses the session's nearest checkpoint where the package exposes it.  Informational; do not use it to size memory. |
| `fallback_*` | full-decode fallback estimates (section 1). |

Reservation formula for the native path:

```
session_bytes + index_limit_bytes + working_bytes + output_bytes
```

per concurrent call, plus the caller's own output-block cache and in-flight
results.  The same formula holds for cold and warm sessions.  `decode()` checks
`max_working_bytes` against `working_bytes` and `max_output_bytes` against
`output_bytes` **before** allocating the output image or codec row buffers and
returns `RESOURCE_LIMIT` with `fallback = BUDGET_WORKING/BUDGET_OUTPUT`.
Package decoders repeat the check before their own per-block allocations.

Actual per-call numbers (S-PNG324, 12000x9000 RGB8, 128 MiB budget, Windows
x64, warm page cache): PNG `working_bytes = 239,073`, `session_bytes =
1,052,224`, `index_limit_bytes = 10,485,760`, fit output `8,294,400`; after a
full fit scan (1.05 s warm on Windows) the index held 77 checkpoints /
8,464,741 bytes.  A cold fit read 323,899,924 bytes in 309 one-MiB reads
and inflated 8,996 rows; 1:1 tiles at the centre/bottom resumed from later
checkpoints and a 1/3-scale 256x256 tile inflated 842 rows (30.4 MB, 99 ms)
instead of the full 9,000 rows.  A no-cache 5x5x4 grid of 256 tiles had
P95 51/73/114/139 ms for scales 1/1, 1/2, 1/3 and 1/4 (max 140 ms).

`qwimage_pixels_stream_session_bytes()` returns the actual fixed bytes of a
created session (Image session + package session when present); it is at most
`plan.session_bytes`.

## 4. Sessions, reuse, cancellation, concurrency

- A session owns the package stream session (PNG/JPEG/TIFF) and caches the
  parsed header.  PNG/JPEG/TIFF checkpoints let a later 1:1 tile resume at the
  nearest recorded row/block boundary instead of scanning from row 0.  BMP is
  stateless (0 fixed/index bytes beyond the Image session header).
- A session is **not thread-safe**.  Serialise calls on one session (B
  serialises per view and may use separate sessions for concurrent jobs).
  A session does not own the reader: `read_at`, `context` and `size` must stay
  valid and unchanged until `qwimage_pixels_stream_session_release()`.
- `cancel` is polled by every package at read boundaries, per row/MCU
  row/block, and in sampling loops; cancellation returns
  `QW_STATUS_ERR_CANCELLED`, leaves no output published at the Image layer
  and does not write the index.  The next request on the same session works.
- Cancelled, failed or budget-refused calls leave `out_image` zeroed/empty at
  the Image layer; callers must not publish partial output.

## 5. Format-specific notes and limitations

**PNG.**  Interlaced and animated sources are unsupported by the stream path.
Opening reads the header only (static PNG stops at the first IDAT; the reader
is 1 MiB read-ahead (256 KiB cap while opening)).  Early stop happens at DEFLATE block boundaries, so
`rows_scanned` may exceed the target bottom by the rows in the crossing block
(at most about two rows for the stored-block corpus).  A full-image request
validates every chunk CRC, IEND and the Adler-32 trailer; a resumed decode
does not re-verify the CRC prefix of the IDAT chunk containing the resume
point.  ICC/gAMA/sRGB and other colour chunks are skipped and no colour
transform is applied (codec RGBA8 values); 16-bit samples are rounded to 8
bits.

**BMP.**  Streamed subset: uncompressed `BI_RGB` 24/32-bit, positive or
negative height, row padding.  Only the x-byte range actually needed for the
request is read from each needed row; 32-bit `BI_RGB` ignores the unused
alpha byte and returns A=255 (matching the existing full decoder).  `BI_RLE8`,
`BI_RLE4`, `BI_BITFIELDS`/`ALPHABITFIELDS`, palettes and 1/4/8/16-bit BMPs are
explicit `FORMAT_NOT_NATIVE` fallbacks and are left to the caller's full
decode path.  The BMP header/streamability decision, row offset/stride and
BGR(A)->RGBA row conversion come from the public `quirewise-bmp`
`quirewise/bmp/stream.h` helpers; Image keeps the positional reader, cache,
window/scale mapping, budgets, cancellation and fallback policy.

**JPEG.**  Baseline interleaved and grayscale sources stream through the
quirewise-jpeg package's positional region API.  Progressive, multi-scan,
CMYK/YCCK, 12-bit and arithmetic sources currently report
`FORMAT_NOT_NATIVE` (the package will add progressive paths; Image's mapping
will pick them up without an interface change).  EXIF orientation is not
applied; orientation 2..8 is `FALLBACK_ORIENTATION` and must be handled by the
caller's upright full decode.  The package's probe validates the request and
reports the per-request working set; the JPEG plan reads the header
(no heap allocation) on each call and does not update `QwImagePixelsReader`
byte counters for those probe reads.  Colour conversion uses the Jpeg
package's YCbCr/RGB/Adobe rules; no ICC transform is applied.  With the
baseline quality fix (`c6f42d5`) the JPEG stream agrees with the frozen
reference within T-JPEG max absolute difference <= 4.

**TIFF/BigTIFF.**  Streamed pages read only the strips/tiles that the window
touches (uncompressed, PackBits, LZW, Deflate, CCITT G3/G4, JPEG-in-TIFF).
Classic TIFF and BigTIFF 64-bit offsets are supported, including data beyond
4 GiB.  `frame_index` selects the page (`QWIMAGE_PIXELS_DEFAULT_FRAME` or 0 =
page 0).  Orientation 2..8 is `FALLBACK_ORIENTATION` (stream never rotates).
ExtraSamples=1 (associated alpha) is de-premultiplied: `a8 == 0` yields RGB 0;
otherwise `colour = min(255, floor((2*c8*255 + a8)/(2*a8)))`; the alpha byte is
the stored alpha.  ExtraSamples=2 passes straight; no alpha yields 255.
16-bit and float samples are normalised with the package's existing rule.
De-premultiplication is lossy and, at zero alpha, the original colour is not
recoverable; the source is never modified.  A single strip/tile whose
decompressed size exceeds `max_working_bytes` is refused with
`BUDGET_WORKING` before allocation; there is no implicit page decode.
JPEG-in-TIFF strips include JPEG decoder scratch that the package reports as
scratch-unknown in its stats.

**Colour management and bit depth.**  M7 adds no ICC/gamma transforms.  The
stream paths expose codec RGBA8 values; ICC/gAMA/sRGB chunks or profiles are
ignored/skipped and the source file is untouched.  Unsupported sample layouts
are reported through the package fallbacks above rather than approximated.
Callers that need a colour-managed result must perform it explicitly on the
returned pixels and keep the original resource.

## 6. Example

```c
#include <quirewise/image/pixels.h>

static QwImagePixelsReader reader;   /* filled: size, read_at, context */

QwImagePixelsStreamSession *session = NULL;
QwImagePixelsStreamPlan plan;
QwImagePixelsStreamRequest q;
QwImagePixelsStreamInfo info;
QwImagePixelsStats stats;
QwImagePixels image;
QwStatus st;

qwimage_pixels_stream_request_init(&q);
q.frame_index = QWIMAGE_PIXELS_DEFAULT_FRAME;   /* page 0 for TIFF */
st = qwimage_pixels_stream_session_create(&reader, &session);

/* Fit 1920x1080 viewport. */
q.sampling = 2;
q.x = 0; q.y = 0; q.width = 12000; q.height = 9000;
q.out_width = 1920; q.out_height = 1080;
q.scale_num = 1080; q.scale_den = 9000;
q.scale_origin_x = 240; q.scale_origin_y = 0;
st = qwimage_pixels_stream_plan_from(&reader, session, &q, &plan);
if (st == QW_STATUS_OK && plan.supported) {
    /* Reserve session_bytes + index_limit_bytes + working_bytes + output_bytes,
       then decode.  The session index is populated for later 1:1 tiles. */
    st = qwimage_pixels_stream_session_decode(session, &q, &image, &info, &stats);
}

/* 1:1 tile at the centre: resumes from the nearest checkpoint for PNG/JPEG. */
qwimage_pixels_stream_request_init(&q);
q.x = 5872; q.y = 4372; q.width = 256; q.height = 256;
q.out_width = 256; q.out_height = 256;
st = qwimage_pixels_stream_session_decode(session, &q, &image, &info, &stats);

qwimage_pixels_stream_session_release(session);
```

Run `ctest --test-dir build --output-on-failure` after building with tests enabled.

`tests/image_stream_test.c` covers the Image contract: PNG plan/session,
BMP 24/32-bit row-order/padding/sampling/cancel/budget negatives and
RLE/APNG fallbacks, native static Adam7 streaming (plan, malformed data
refusal and real RGB8/gray4 fixtures), JPEG baseline region decoding against the
frozen `.rgb24` reference (max abs diff <= 4), and BigTIFF/PackBits TIFF full
page + rational sampling against `.rgb24`.
