#include "quirewise/image/internal/image.h"

#include "image_internal.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define DCX_MAX_PAGES 1024u
#define DCX_MAGIC_LOW 0x3ADE68B1u

static uint32_t dcx_read_u32_le(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

int qwimage_dcx_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    return data != NULL && size >= 8u &&
           dcx_read_u32_le(bytes) == DCX_MAGIC_LOW;
}

static int dcx_page_range(const uint8_t *bytes, size_t size, size_t index,
                          size_t *out_start, size_t *out_end, size_t *out_count)
{
    size_t table_entries;
    size_t page;
    size_t start = 0u;
    size_t end = 0u;
    size_t count = 0u;
    if (!qwimage_dcx_probe(bytes, size)) {
        return 0;
    }
    table_entries = (size - 4u) / 4u;
    if (table_entries > DCX_MAX_PAGES) {
        table_entries = DCX_MAX_PAGES;
    }
    for (page = 0u; page < table_entries; ++page) {
        uint32_t offset = dcx_read_u32_le(bytes + 4u + page * 4u);
        if (offset == 0u) {
            break;
        }
        if ((size_t)offset >= size) {
            return 0;
        }
        count++;
    }
    if (count == 0u || index >= count) {
        return 0;
    }
    start = dcx_read_u32_le(bytes + 4u + index * 4u);
    if (index + 1u < count) {
        end = dcx_read_u32_le(bytes + 4u + (index + 1u) * 4u);
        if (end <= start || end > size) {
            return 0;
        }
    } else {
        end = size;
    }
    *out_start = start;
    *out_end = end;
    *out_count = count;
    return 1;
}

int qwimage_dcx_page_count(const uint8_t *data, size_t size, size_t *out_count)
{
    size_t start = 0u;
    size_t end = 0u;
    size_t count = 0u;
    if (!dcx_page_range(data, size, 0u, &start, &end, &count)) {
        return QW_STATUS_ERR_FORMAT;
    }
    *out_count = count;
    return QW_STATUS_OK;
}

int qwimage_dcx_decode_page(const void *data, size_t size, size_t page_index,
                            QwBasePageImage *out_page)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t start = 0u;
    size_t end = 0u;
    size_t count = 0u;
    if (!dcx_page_range(bytes, size, page_index, &start, &end, &count)) {
        return QW_STATUS_ERR_FORMAT;
    }
    return qwimage_pcx_decode_page(bytes + start, end - start, out_page);
}