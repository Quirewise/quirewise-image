# Precision, metadata and APNG write

This page documents the additive Image surface for native 16-bit precision,
metadata/colour retention and APNG writing.  The legacy 8-bit pixel contract in
`pixels.h` is unchanged.

## Native 16-bit raster (`precision.h`)

`QwImagePixels16` holds host-endian `uint16_t` samples with no implicit
reduction to 8 bits.  Formats: `GRAY16`, `GRAY_ALPHA32`, `RGB48`, `RGBA64`.
`stride` is samples per row (`width * channels`) and `count` is the total
`uint16_t` sample count.

- `qwimage_pixels16_decode()` / `_ex()` decode a 16-bit PNG (IHDR bit depth 16,
  colour types 0/2/4/6) through `quirewise-png`.  Non-16-bit or non-PNG input
  returns an explicit error and never a rounded raster.  Gray/RGB images with
  `tRNS` are promoted to `RGBA64` with alpha 0/65535 by the PNG reader.
- `qwimage_pixels16_encode()` writes a 16-bit PNG at native precision (exact
  sample round-trip).  `format` may be `NULL`, `"png"` or `"PNG"`; any other
  target returns `UNSUPPORTED`.
- `qwimage_pixels16_region()` and `qwimage_pixels16_rotate()` are bit-exact
  permutations (rectangular copy and clockwise quarter turns).  They are not
  resampling or colour conversion; no 16-bit resample/filter/colour transform
  is offered yet (recorded as a public capability gap at Pixel/ImgProc).
- `qwimage_pixels_decode_loss()` runs the legacy 8-bit decode and fills
  `QwImagePixelsDecodeLoss`: `source_bit_depth`, `source_color_type`,
  `downconverted_16_to_8` (a 16-bit PNG that the 8-bit contract rounded) and
  `metadata_not_exposed` (ancillary chunks the pixel contract does not
  surface).  The old `qwimage_pixels_decode()` behaviour is unchanged.

### Lossless 16-bit edit session

`QwImagePixels16Edit` keeps the original raster and encoded PNG, the current
state and an undo stack (up to 16 states):

- `qwimage_pixels16_edit_create()` / `_create_from_png()` start a session;
  `_from_png` retains the original encoded bytes unchanged.
- `_rotate()` (quarter turns) and `_crop()` commit a new snapshot with a new
  `current_id`; failure leaves the session unchanged.
- `_undo()` restores the previous state; a further edit starts from the
  restored state.  `_current_copy()`, `_original_copy()` and
  `_original_png_copy()` expose the current state, the pre-edit raster and the
  original encoded bytes.
- `_region()` copies a region of the current state; `_encode_png()` encodes
  the current state as a 16-bit PNG that re-opens bit-exactly.

Because every operation is a lossless permutation or crop, unchanged samples
remain bit-identical to the original; the original snapshot and encoded bytes
are never overwritten by an edit.

## Metadata and colour (`metadata.h`)

Image exposes the PNG metadata model under Image-owned types so consumers do
not depend on PNG headers directly.  All format rules (chunk validation,
resource limits, safe-to-copy rules, byte-for-byte payload preservation) stay
in `quirewise-png`.

- `qwimage_metadata_open()` / `_open_ex()` validate the PNG skeleton (CRC of
  every chunk) and known ancillary chunks.  Malformed known chunks return
  `FORMAT`; for example a bad `iCCP` CRC, a wrong compression method, a bad
  declared ICC size or missing `acsp`, a zero `gAMA`, out-of-range `sBIT`,
  duplicate single-occurrence chunks, colour chunks after `PLTE`/`IDAT`,
  `mDCV` without `cICP`, malformed text keywords or an `eXIf` payload without
  a TIFF header are diagnosed, never silently accepted.
- `_info()` reports width/height/bit depth/colour type, `present_mask`, the
  raw integer `gAMA`/`cHRM`/`sBIT`/`sRGB`/`cICP`/HDR fields, ICC profile size
  and name.  `_count()`/`_chunk()` enumerate retained chunks in file order,
  `_text()` decodes `tEXt`/`zTXt`/`iTXt`, `_icc_profile()` returns the
  inflated ICC profile bytes.
- `_remove()` removes every retained chunk whose kind bit is in
  `remove_mask`.  Each removed kind must also be authorized in
  `allow_loss_mask`, otherwise the call returns `INVALID_ARGUMENT` and the
  handle is unchanged; silent stripping is impossible.
- `_embed_bound()`/`_embed()` insert retained chunks into an already encoded
  PNG without changing pixel bytes.  Colour/HDR chunks are placed after IHDR,
  the remaining ancillary chunks before the first IDAT.  Chunks whose fourth
  type byte is uppercase (unsafe to copy after image data may have changed)
  require `QWIMAGE_META_EMBED_COPY_UNSAFE_CHUNKS`; without it the call fails
  with `INVALID_ARGUMENT` and the caller may remove them with explicit loss
  authorization first.
- `qwimage_pixels_encode_png_with_metadata()` and
  `qwimage_pixels16_encode_png_with_metadata()` encode a raster with the PNG
  writer and embed the retained metadata in one call.

No colour transform is applied by this surface: ICC application, gamma
correction and HDR tone mapping are not performed; the chunks are reported,
preserved, removed with authorization or embedded for downstream consumers.

## APNG write (`apng_write.h`)

Image schedules an animation request (`QwImageApngOptions`/`QwImageApngFrame`:
canvas size, colour type 0/2/4/6, bit depth 8 or 16, loop count, default-image
policy, frame geometry, delays, dispose/blend operations, optional `tRNS` for
gray/RGB and optional `max_fdat_payload`).  `qwimage_apng_bound()`,
`qwimage_apng_encode()` and `qwimage_apng_encode_alloc()` delegate every APNG
format rule to the `quirewise-png` 8-bit and 16-bit APNG writers: acTL/fcTL
sequencing, fdAT numbering and splitting, CRC and deterministic output.

- `default_image_in_animation = 1`: `frames[0]` supplies the IDAT image and is
  also animation frame 0; `default_samples` is ignored.
- `default_image_in_animation = 0`: `default_samples` supplies the IDAT image
  and every frame is an fdAT frame.
- All frames use the canvas colour type and bit depth.  Samples are tight,
  row-major: bytes for bit depth 8, host-endian `uint16_t` values for bit
  depth 16 (`samples_size` is the byte size).
- On failure `*out_size` is 0 and no partial PNG is promised.

This surface is the write half of the APNG ownership split; read/frame parsing
and composition remain in `quirewise-png` and Image's existing pixel/APNG
decode paths.
