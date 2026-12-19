#ifndef QUIREWISE_IMAGE_ENCODE_PROTOTYPES_H
#define QUIREWISE_IMAGE_ENCODE_PROTOTYPES_H

#include "quirewise/image/pixels.h"

#include <stddef.h>
#include <stdint.h>

/* QwImagePixels-based encoders (the legacy public writers). */
int qwimage_tga_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);
int qwimage_pam_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);
int qwimage_mtv_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);
int qwimage_avs_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);
int qwimage_qoi_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);
int qwimage_ppm_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);
int qwimage_miff_encode(const QwImagePixels *image, uint8_t **out_data,
                        size_t *out_size);
int qwimage_gif_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);
int qwimage_hdr_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);
int qwimage_sgi_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);
int qwimage_pcx_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);
int qwimage_dds_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);
int qwimage_ras_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);
int qwimage_jpeg_encode(const QwImagePixels *image, uint8_t **out_data,
                        size_t *out_size);
int qwimage_farbfeld_encode(const QwImagePixels *image, uint8_t **out_data,
                            size_t *out_size);
int qwimage_aai_encode(const QwImagePixels *image, uint8_t **out_data,
                       size_t *out_size);

#endif /* QUIREWISE_IMAGE_ENCODE_PROTOTYPES_H */
