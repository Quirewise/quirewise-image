#ifndef QUIREWISE_IMAGE_ADAPTERS_H
#define QUIREWISE_IMAGE_ADAPTERS_H

/*
 * Private adapter boundary between Image's reader/writer/sequence modules and
 * the codec implementations.
 *
 * Adapters map the standalone Quirewise codec packages (PNG, JPEG, JPEG 2000,
 * TIFF, WebP, JPEG XL and HEIF) onto Image's internal page/pixel contract.
 * HEIF carries both AVIF (AV1) and HEIC (HEVC) containers. Only the package
 * public headers are included here; no package-private type or header crosses
 * this boundary.
 *
 * Adapter entry points always use Image's plain C types (QwPageImage,
 * QwImagePixels) and the shared QwStatus values. WebP still images return
 * straight RGBA32 when the container carries alpha and RGB24 otherwise;
 * animated WebP containers are rejected by the still verb and are exposed
 * only through the sequence hooks in src/sequence/image_sequence.h. JPEG XL
 * decode returns 8-bit RGB24 for the supported lossless Modular subset.
 */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/image/pixels.h"
#include "quirewise/types/page.h"

#ifdef __cplusplus
extern "C" {
#endif

/* --- PNG: standalone quirewise-png package ------------------------------- */
int qwimage_png_probe(const void *data, size_t size);
int qwimage_png_dimensions(const void *data, size_t size,
                           uint32_t *out_width, uint32_t *out_height);
int qwimage_png_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);

/* --- BMP/DIB: standalone quirewise-bmp package --------------------------- */
/* BMP files and raw DIBs decode to RGB24 through the libbmp IMAGE profile
 * (the lenient historical Image acceptance set). The encoder is the
 * historical 24-bit BI_RGB writer. */
int qwimage_bmp_probe(const void *data, size_t size);
int qwimage_bmp_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);
int qwimage_bmp_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);
int qwimage_dib_probe(const void *data, size_t size);
int qwimage_dib_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);

/* --- PNM/PPM/PAM: standalone quirewise-pnm package ----------------------- */
int qwimage_pnm_probe(const void *data, size_t size);
int qwimage_pam_probe(const void *data, size_t size);
int qwimage_pnm_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);
int qwimage_ppm_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);
int qwimage_pam_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);

/* --- QOI: standalone quirewise-qoi package ------------------------------- */
int qwimage_qoi_probe(const void *data, size_t size);
int qwimage_qoi_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);
int qwimage_qoi_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);

/* --- TGA: standalone quirewise-tga package ------------------------------- */
int qwimage_tga_probe(const void *data, size_t size);
int qwimage_tga_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);
int qwimage_tga_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);

/* --- GIF: standalone quirewise-gif package ------------------------------- */
int qwimage_gif_probe(const void *data, size_t size);
int qwimage_gif_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);
int qwimage_gif_decode_frame(const void *data, size_t size,
                             size_t frame_index, QwPageImage *out_page);
int qwimage_gif_frame_count(const uint8_t *data, size_t size,
                            size_t *out_count);
int qwimage_gif_timing(const uint8_t *data, size_t size, size_t frame_index,
                       uint32_t *out_delay_ms, uint32_t *out_loop_count,
                       int *out_has_loop);
int qwimage_gif_info(const uint8_t *data, size_t size,
                     size_t *out_frame_count, uint32_t *out_loop_count,
                     int *out_has_loop, int *out_has_transparency);
int qwimage_gif_frame_rect(const uint8_t *data, size_t size,
                           size_t frame_index, uint32_t *out_left,
                           uint32_t *out_top, uint32_t *out_width,
                           uint32_t *out_height);
int qwimage_gif_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);

/* --- JPEG: standalone quirewise-jpeg package ----------------------------- */
/* Boolean signature probe with dimension validation; 1 when decodable. */
int qwimage_jpeg_probe(const void *data, size_t size);
int qwimage_jpeg_decode_page(const void *data, size_t size,
                             QwPageImage *out_page);
int qwimage_jpeg_encode(const QwImagePixels *image, uint8_t **out_data,
                        size_t *out_size);

/* --- JPEG 2000: standalone quirewise-jp2 package -------------------------- */
int qwimage_jp2_probe(const void *data, size_t size);
int qwimage_jp2_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);

/* --- TIFF: standalone quirewise-tiff package ----------------------------- */
/* Page index = IFD chain order (0 .. page_count-1); decode emits 8-bit
 * GRAY8/RGB24 with orientation applied; encode writes one static page with
 * the historical Image defaults (classic little-endian single strip, Deflate
 * when it shrinks). Rows may be padded in QwImagePixels; the adapter packs
 * them before calling the package. */
int qwimage_tiff_probe(const void *data, size_t size);
int qwimage_tiff_page_count(const uint8_t *data, size_t size,
                            size_t *out_count);
int qwimage_tiff_decode_page(const uint8_t *data, size_t size,
                             size_t page_index, QwPageImage *out_page);
int qwimage_tiff_encode(const QwImagePixels *image, uint8_t **out_data,
                        size_t *out_size);

/* --- WebP: standalone quirewise-webp package ------------------------------ */
/* Cheap RIFF/WEBP signature probe; structural validation happens in decode
 * (a malformed container reports FORMAT from qwimage_webp_decode_page). */
int qwimage_webp_probe(const void *data, size_t size);
/* Still image only: straight RGBA32 when alpha is present, RGB24 otherwise.
 * Animated containers are rejected as UNSUPPORTED (sequence hooks own frame
 * access). */
int qwimage_webp_decode_page(const void *data, size_t size,
                             QwPageImage *out_page);
/* Lossless VP8L write from GRAY8, RGB24 or RGBA32. */
int qwimage_webp_encode(const QwImagePixels *image, uint8_t **out_data,
                        size_t *out_size);

/* --- JPEG XL: standalone quirewise-jxl package ---------------------------- */
/* Signature/container probe; decode is the lossless Modular subset only and
 * returns RGB24. Unsupported subsets report UNSUPPORTED, malformed input
 * reports FORMAT. */
int qwimage_jxl_probe(const void *data, size_t size);
int qwimage_jxl_decode_page(const void *data, size_t size,
                            QwPageImage *out_page);

/* --- HEIF: standalone quirewise-heif package (AVIF + HEIC) ---------------- */
/* The container's primary item selects the codec engine inside the HEIF
 * package: 'av01' items are decoded through quirewise-av1 and 'hvc1'/'hev1'
 * items through quirewise-hevc. The probes stay disjoint so the ordered
 * read-codec table routes an AVIF container to the AVIF entry and a HEIC
 * container to the HEIC entry. Decode maps HEIF status codes onto QwStatus:
 * malformed/truncated/unsupported-structure inputs report FORMAT,
 * unsupported bit depths/codec subsets report UNSUPPORTED and exceeded
 * resource limits report RESOURCE_LIMIT. */
int qwimage_avif_probe(const void *data, size_t size);
int qwimage_avif_decode_page(const void *data, size_t size,
                             QwPageImage *out_page);
int qwimage_heic_probe(const void *data, size_t size);
int qwimage_heic_decode_page(const void *data, size_t size,
                             QwPageImage *out_page);

/* Write targets: AVIF is lossless (RGB24 round-trips byte-exactly), HEIC is
 * 8-bit 4:2:0 lossy at the package default QP (HEVC has no lossless mode).
 * Both take GRAY8 or RGB24 (GRAY8 is expanded to RGB24 first). HEIC pads odd
 * or sub-8 dimensions by edge replication to an even coded grid of at least
 * 8x8 and records the original visible rectangle with a clean aperture. The
 * returned buffer is allocated with malloc() and released through
 * qwimage_pixels_buffer_release(). */
int qwimage_avif_encode(const QwImagePixels *image, uint8_t **out_data,
                        size_t *out_size);
int qwimage_heic_encode(const QwImagePixels *image, uint8_t **out_data,
                        size_t *out_size);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_ADAPTERS_H */
