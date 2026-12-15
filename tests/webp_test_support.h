#ifndef QUIREWISE_IMAGE_WEBP_TEST_SUPPORT_H
#define QUIREWISE_IMAGE_WEBP_TEST_SUPPORT_H

#include <stddef.h>
#include <stdint.h>

int read_fixture(const char *name, uint8_t **out_bytes, size_t *out_size);
uint64_t checksum(const uint8_t *bytes, size_t size);

int test_vp8_keyframe_header(void);
int test_vp8_bpred_above_right(void);
int test_vp8_probability_context_coverage(void);
int test_vp8_multimb_bpred_fixture(void);
int test_vp8_odd_dimensions(void);
int test_vp8_nonzero_loop_filter(void);
int test_vp8_coverage_vectors(void);
int test_vp8_multipartition_fixture(void);
int test_vp8_additional_partition_counts(void);

#endif /* QUIREWISE_IMAGE_WEBP_TEST_SUPPORT_H */
