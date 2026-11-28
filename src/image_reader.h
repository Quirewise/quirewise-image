#ifndef QUIREWISE_IMAGE_READER_H
#define QUIREWISE_IMAGE_READER_H

/*
 * Neutral boundary between the v0.4 provider and the restored v0.3 image
 * codecs. Only plain C types cross this boundary; no internal QwImage type is
 * visible to the provider translation unit.
 */

#include <stddef.h>
#include <stdint.h>

/* Mirrors of the QwImageStatus values used by the internal reader. */
#define QWIMAGE_READER_OK 0
#define QWIMAGE_READER_ERR_INVALID_ARGUMENT (-1)
#define QWIMAGE_READER_ERR_OUT_OF_MEMORY (-2)
#define QWIMAGE_READER_ERR_IO (-3)
#define QWIMAGE_READER_ERR_FORMAT (-4)
#define QWIMAGE_READER_ERR_UNSUPPORTED (-5)
#define QWIMAGE_READER_ERR_DECODE (-6)
#define QWIMAGE_READER_ERR_EXTERNAL_DECODER_REQUIRED (-9)
#define QWIMAGE_READER_ERR_RESOURCE_LIMIT (-11)

#ifdef __cplusplus
extern "C" {
#endif

/* Decode just enough to report the pixel dimensions. Returns 0 on success, a
 * internal status value otherwise. */
int qwimage_reader_info(const void *data, size_t size, uint32_t *width,
                        uint32_t *height);

/* Decode `data` and encode it as `target` ("png", "jpg", ...). On success
 * *out is a malloc-owned buffer released with qwimage_reader_free_buffer(). */
int qwimage_reader_transcode(const void *data, size_t size, const char *target,
                             uint8_t **out, size_t *out_size);

void qwimage_reader_free_buffer(void *buffer);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_IMAGE_READER_H */



