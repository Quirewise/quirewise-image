/*
 * Scan-correction module regression test.
 *
 * The scan geometry/tone helpers and their private Gray8 facade moved from
 * src/formats/image + src/internal to src/processing; behaviour is unchanged.
 * These checks pin the correction policy so the codec migrations cannot drop
 * it silently.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "image_processing.h"

#define CHECK(condition)                                                    \
    do {                                                                    \
        if (!(condition)) {                                                 \
            fprintf(stderr, "scan_test: check failed at %s:%d: %s\n",       \
                    __FILE__, __LINE__, #condition);                        \
            return 0;                                                       \
        }                                                                   \
    } while (0)

static int test_abi_and_ownership(void)
{
    uint8_t pixels[16];
    QwGrayImage image;
    QwGrayImage copy;
    uint8_t *adopted;
    size_t i;

    CHECK(qwimage_processing_abi_version() == 1u);
    CHECK(strcmp(qwimage_processing_status_string(QWIMAGE_PROCESSING_OK),
                 "ok") == 0);
    CHECK(strcmp(qwimage_processing_status_string(
                     QWIMAGE_PROCESSING_ERR_INVALID_ARGUMENT),
                 "invalid argument") == 0);
    CHECK(strcmp(qwimage_processing_status_string(
                     QWIMAGE_PROCESSING_ERR_RESOURCE_LIMIT),
                 "image processing resource limit exceeded") == 0);
    CHECK(qwimage_processing_status_string(12345) != NULL);

    for (i = 0u; i < sizeof(pixels); ++i) {
        pixels[i] = (uint8_t)(i * 11u);
    }
    memset(&image, 0, sizeof(image));
    CHECK(qwimage_gray_image_copy(pixels, sizeof(pixels), 4u, 4u, &image) ==
          QWIMAGE_PROCESSING_OK);
    CHECK(image.pixels != NULL && image.size == 16u && image.width == 4u &&
          image.height == 4u);
    CHECK(memcmp(image.pixels, pixels, sizeof(pixels)) == 0);
    CHECK(image.pixels != pixels);

    /* copy/adopt require an empty destination and valid dimensions. */
    CHECK(qwimage_gray_image_copy(pixels, sizeof(pixels), 4u, 4u, &image) ==
          QWIMAGE_PROCESSING_ERR_INVALID_ARGUMENT);
    memset(&copy, 0, sizeof(copy));
    CHECK(qwimage_gray_image_copy(NULL, sizeof(pixels), 4u, 4u, &copy) ==
          QWIMAGE_PROCESSING_ERR_INVALID_ARGUMENT);
    memset(&copy, 0, sizeof(copy));
    CHECK(qwimage_gray_image_copy(pixels, 3u, 4u, 4u, &copy) ==
          QWIMAGE_PROCESSING_ERR_FORMAT);
    CHECK(qwimage_gray_image_copy(pixels, sizeof(pixels), 0u, 4u, &copy) ==
          QWIMAGE_PROCESSING_ERR_INVALID_ARGUMENT);
    CHECK(copy.pixels == NULL);

    adopted = (uint8_t *)malloc(9u);
    CHECK(adopted != NULL);
    memset(adopted, 0x5A, 9u);
    memset(&copy, 0, sizeof(copy));
    CHECK(qwimage_gray_image_adopt(adopted, 9u, 3u, 3u, &copy) ==
          QWIMAGE_PROCESSING_OK);
    CHECK(copy.pixels == adopted && copy.size == 9u && copy.width == 3u);
    qwimage_gray_image_release(&copy);
    CHECK(copy.pixels == NULL && copy.size == 0u && copy.width == 0u);
    qwimage_gray_image_release(NULL);
    qwimage_gray_image_release(&image);
    CHECK(image.pixels == NULL);
    return 1;
}

static int test_tone_and_geometry(void)
{
    QwGrayImage image;
    uint8_t uniform[64];
    size_t i;

    /* Uniform mid-light page: the illumination normaliser is idempotent. */
    memset(uniform, 200, sizeof(uniform));
    memset(&image, 0, sizeof(image));
    CHECK(qwimage_gray_image_copy(uniform, sizeof(uniform), 8u, 8u, &image) ==
          QWIMAGE_PROCESSING_OK);
    CHECK(qwimage_gray_image_normalize_illumination(&image) ==
          QWIMAGE_PROCESSING_OK);
    CHECK(image.width == 8u && image.height == 8u && image.size == 64u);
    for (i = 0u; i < sizeof(uniform); ++i) {
        CHECK(image.pixels[i] == 200u);
    }
    qwimage_gray_image_release(&image);

    /* Uniform dark page: target is lifted to 128 with a background floor 80,
     * giving 64*128/80 = 102 (pinned policy, unchanged by the move). */
    memset(uniform, 64, sizeof(uniform));
    memset(&image, 0, sizeof(image));
    CHECK(qwimage_gray_image_copy(uniform, sizeof(uniform), 8u, 8u, &image) ==
          QWIMAGE_PROCESSING_OK);
    CHECK(qwimage_gray_image_normalize_illumination(&image) ==
          QWIMAGE_PROCESSING_OK);
    for (i = 0u; i < sizeof(uniform); ++i) {
        CHECK(image.pixels[i] == 102u);
    }
    qwimage_gray_image_release(&image);

    /* Deskew keeps a blank page unchanged (no reliable text angle). */
    memset(uniform, 255, sizeof(uniform));
    memset(&image, 0, sizeof(image));
    CHECK(qwimage_gray_image_copy(uniform, sizeof(uniform), 8u, 8u, &image) ==
          QWIMAGE_PROCESSING_OK);
    CHECK(qwimage_gray_image_deskew(&image) == QWIMAGE_PROCESSING_OK);
    CHECK(image.width == 8u && image.height == 8u && image.size == 64u);
    for (i = 0u; i < sizeof(uniform); ++i) {
        CHECK(image.pixels[i] == 255u);
    }
    /* Perspective/dewarp on a blank page are no-ops. */
    CHECK(qwimage_gray_image_correct_perspective(&image) ==
          QWIMAGE_PROCESSING_OK);
    CHECK(qwimage_gray_image_dewarp(&image) == QWIMAGE_PROCESSING_OK);
    CHECK(image.width == 8u && image.height == 8u && image.size == 64u);
    qwimage_gray_image_release(&image);

    /* Crop: a 16x16 dark block (8..23) on a white 32x32 page, padding 2,
     * yields a 20x20 crop starting at (6,6). */
    {
        uint8_t page[32u * 32u];
        uint32_t y;
        uint32_t x;
        for (y = 0u; y < 32u; ++y) {
            for (x = 0u; x < 32u; ++x) {
                page[y * 32u + x] = (y >= 8u && y < 24u && x >= 8u && x < 24u)
                                        ? 0u
                                        : 255u;
            }
        }
        memset(&image, 0, sizeof(image));
        CHECK(qwimage_gray_image_copy(page, sizeof(page), 32u, 32u, &image) ==
              QWIMAGE_PROCESSING_OK);
        CHECK(qwimage_gray_image_crop(&image, 2u) == QWIMAGE_PROCESSING_OK);
        CHECK(image.width == 20u && image.height == 20u &&
              image.size == 400u);
        CHECK(image.pixels[0] == 255u);
        CHECK(image.pixels[10u * 20u + 10u] == 0u);
        CHECK(image.pixels[11u * 20u + 11u] == 0u);
        CHECK(image.pixels[19u * 20u + 19u] == 255u);
        qwimage_gray_image_release(&image);
    }

    /* Split: white left half / black right half on a 16x8 page. The darkest
     * column in the search window is x=6, so LEFT is 6x8 (all white) and
     * RIGHT is 10x8 (columns 6..15). */
    {
        uint8_t page[16u * 8u];
        uint32_t y;
        uint32_t x;
        QwGrayImage left;
        QwGrayImage right;
        for (y = 0u; y < 8u; ++y) {
            for (x = 0u; x < 16u; ++x) {
                page[y * 16u + x] = x < 8u ? 255u : 0u;
            }
        }
        memset(&image, 0, sizeof(image));
        CHECK(qwimage_gray_image_copy(page, sizeof(page), 16u, 8u, &image) ==
              QWIMAGE_PROCESSING_OK);
        memset(&left, 0, sizeof(left));
        CHECK(qwimage_gray_image_split_copy(&image, QW_GRAY_IMAGE_SPLIT_LEFT,
                                            &left) == QWIMAGE_PROCESSING_OK);
        CHECK(left.width == 6u && left.height == 8u && left.size == 48u);
        for (i = 0u; i < left.size; ++i) {
            CHECK(left.pixels[i] == 255u);
        }
        memset(&right, 0, sizeof(right));
        CHECK(qwimage_gray_image_split_copy(&image, QW_GRAY_IMAGE_SPLIT_RIGHT,
                                            &right) == QWIMAGE_PROCESSING_OK);
        CHECK(right.width == 10u && right.height == 8u && right.size == 80u);
        CHECK(right.pixels[0] == 255u && right.pixels[1] == 255u);
        CHECK(right.pixels[2] == 0u && right.pixels[9] == 0u);
        qwimage_gray_image_release(&left);
        qwimage_gray_image_release(&right);
        qwimage_gray_image_release(&image);
    }

    /* Invalid states are rejected without corrupting the caller's value. */
    {
        QwGrayImage empty;
        QwGrayImage out;
        memset(&empty, 0, sizeof(empty));
        memset(&out, 0, sizeof(out));
        CHECK(qwimage_gray_image_normalize_illumination(NULL) ==
              QWIMAGE_PROCESSING_ERR_INVALID_ARGUMENT);
        CHECK(qwimage_gray_image_deskew(&empty) ==
              QWIMAGE_PROCESSING_ERR_INVALID_ARGUMENT);
        CHECK(qwimage_gray_image_crop(&empty, 0u) ==
              QWIMAGE_PROCESSING_ERR_INVALID_ARGUMENT);
        CHECK(qwimage_gray_image_split_copy(&empty, QW_GRAY_IMAGE_SPLIT_LEFT,
                                            &out) ==
              QWIMAGE_PROCESSING_ERR_INVALID_ARGUMENT);
        CHECK(qwimage_gray_image_split_copy(NULL, QW_GRAY_IMAGE_SPLIT_LEFT,
                                            &out) ==
              QWIMAGE_PROCESSING_ERR_INVALID_ARGUMENT);
        CHECK(out.pixels == NULL);
    }
    return 1;
}

int main(void)
{
    int failures = 0;
    if (!test_abi_and_ownership()) ++failures;
    if (!test_tone_and_geometry()) ++failures;
    if (failures != 0) {
        fprintf(stderr, "scan_test: %d section(s) failed\n", failures);
        return 1;
    }
    puts("scan_test: ok");
    return 0;
}
