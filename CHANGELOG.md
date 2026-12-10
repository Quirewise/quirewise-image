# Changelog

## 0.10.0 - 2026-12-10

- JPEG 2000 alpha: QwImagePixelFormat gains QWIMAGE_PIXEL_RGBA32 and
  qwimage_decode maps RGBA32 pages to it (4 channels) instead of rejecting
  them; the JP2 profile matrix test expects RGBA32 for alpha fixtures.
