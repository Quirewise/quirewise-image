#include "heif_item.h"

#include "../../core/byte_utils.h"

#include <string.h>

typedef struct QwHeifBox {
    const uint8_t *data;
    size_t size;
    size_t next;
    uint32_t type;
} QwHeifBox;

typedef struct QwHeifContext {
    const uint8_t *file;
    size_t file_size;
    const uint8_t *idat;
    size_t idat_size;
    QwHeifItem items[QWIMAGE_HEIF_MAX_ITEMS];
    size_t item_count;
    QwHeifProperty properties[QWIMAGE_HEIF_MAX_PROPERTIES];
    size_t property_count;
    uint32_t primary_id;
    int has_primary;
    uint32_t aux_from;
    uint32_t aux_to;
    int has_aux_ref;
} QwHeifContext;

uint32_t qwimage_heif_fourcc(const char text[4])
{
    return ((uint32_t)(uint8_t)text[0] << 24) |
           ((uint32_t)(uint8_t)text[1] << 16) |
           ((uint32_t)(uint8_t)text[2] << 8) |
           (uint32_t)(uint8_t)text[3];
}

static uint32_t heif_fourcc(const char *text)
{
    return qwimage_heif_fourcc(text);
}

static int heif_read_box(const uint8_t *bytes,
                         size_t end,
                         size_t position,
                         QwHeifBox *box)
{
    uint64_t box_size;
    size_t header_size = 8u;
    if (!bytes || !box || position > end || end - position < 8u) return 0;
    box_size = qwimage_read_u32_be(bytes + position);
    box->type = qwimage_read_u32_be(bytes + position + 4u);
    if (box_size == 1u) {
        if (end - position < 16u) return 0;
        box_size = qwimage_read_u64_be(bytes + position + 8u);
        header_size = 16u;
    } else if (box_size == 0u) {
        box_size = (uint64_t)(end - position);
    }
    if (box->type == heif_fourcc("uuid")) {
        if (header_size > SIZE_MAX - 16u) return 0;
        header_size += 16u;
    }
    if (box_size < header_size || box_size > (uint64_t)(end - position) ||
        box_size > SIZE_MAX) {
        return 0;
    }
    box->data = bytes + position + header_size;
    box->size = (size_t)box_size - header_size;
    box->next = position + (size_t)box_size;
    return 1;
}

static int heif_skip(size_t size, size_t *position, size_t count)
{
    if (!position || *position > size || count > size - *position) return 0;
    *position += count;
    return 1;
}

static int heif_read_uint(const uint8_t *data,
                          size_t size,
                          size_t *position,
                          uint8_t width,
                          uint64_t *out_value)
{
    uint64_t value = 0u;
    if (!data || !position || !out_value || width > 8u ||
        !heif_skip(size, position, width)) {
        return 0;
    }
    for (uint8_t index = 0u; index < width; ++index)
        value = (value << 8) | data[*position - width + index];
    *out_value = value;
    return 1;
}

static QwHeifItem *heif_item_by_id(QwHeifContext *context, uint32_t id)
{
    for (size_t index = 0u; index < context->item_count; ++index) {
        if (context->items[index].id == id) return &context->items[index];
    }
    return NULL;
}

static QwHeifItem *heif_ensure_item(QwHeifContext *context, uint32_t id)
{
    QwHeifItem *item = heif_item_by_id(context, id);
    if (item) return item;
    if (context->item_count >= QWIMAGE_HEIF_MAX_ITEMS) return NULL;
    item = &context->items[context->item_count++];
    memset(item, 0, sizeof(*item));
    item->id = id;
    return item;
}

static int heif_parse_infe(QwHeifContext *context, const QwHeifBox *box)
{
    uint8_t version;
    uint32_t id;
    uint32_t type = 0u;
    size_t position;
    QwHeifItem *item;
    if (!box || box->size < 4u) return 0;
    version = box->data[0];
    if (box->data[1] != 0u || box->data[2] != 0u || box->data[3] != 0u)
        return 0;
    if (version == 2u) {
        if (box->size < 12u) return 0;
        id = qwimage_read_u16_be(box->data + 4u);
        type = qwimage_read_u32_be(box->data + 8u);
        position = 12u;
    } else if (version == 3u) {
        if (box->size < 14u) return 0;
        id = qwimage_read_u32_be(box->data + 4u);
        type = qwimage_read_u32_be(box->data + 10u);
        position = 14u;
    } else {
        return 0;
    }
    if (memchr(box->data + position, 0, box->size - position) == NULL)
        return 0;
    item = heif_ensure_item(context, id);
    if (!item) return 0;
    item->type = type;
    return 1;
}

static int heif_parse_iinf(QwHeifContext *context, const QwHeifBox *box)
{
    uint8_t version;
    uint32_t entry_count;
    size_t position;
    uint32_t seen = 0u;
    if (!box || box->size < 6u) return 0;
    version = box->data[0];
    if (version > 1u || box->data[1] != 0u || box->data[2] != 0u ||
        box->data[3] != 0u) {
        return 0;
    }
    if (version == 0u) {
        entry_count = qwimage_read_u16_be(box->data + 4u);
        position = 6u;
    } else {
        if (box->size < 8u) return 0;
        entry_count = qwimage_read_u32_be(box->data + 4u);
        position = 8u;
    }
    if (!entry_count) return 0;
    while (position < box->size) {
        QwHeifBox entry;
        if (!heif_read_box(box->data, box->size, position, &entry) ||
            entry.type != heif_fourcc("infe") ||
            !heif_parse_infe(context, &entry)) {
            return 0;
        }
        position = entry.next;
        ++seen;
    }
    return position == box->size && seen == entry_count;
}

static int heif_parse_pitm(QwHeifContext *context, const QwHeifBox *box)
{
    if (!box || box->size < 6u || box->data[1] != 0u || box->data[2] != 0u ||
        box->data[3] != 0u) {
        return 0;
    }
    if (box->data[0] == 0u) {
        context->primary_id = qwimage_read_u16_be(box->data + 4u);
    } else if (box->data[0] == 1u) {
        if (box->size < 8u) return 0;
        context->primary_id = qwimage_read_u32_be(box->data + 4u);
    } else {
        return 0;
    }
    context->has_primary = 1;
    return 1;
}

static int heif_parse_iloc(QwHeifContext *context, const QwHeifBox *box)
{
    uint8_t version;
    uint8_t offset_size;
    uint8_t length_size;
    uint8_t base_offset_size;
    uint8_t index_size;
    uint32_t item_count;
    size_t position;
    if (!box || box->size < 8u) return 0;
    version = box->data[0];
    if (version > 2u || box->data[1] != 0u || box->data[2] != 0u ||
        box->data[3] != 0u) {
        return 0;
    }
    offset_size = (uint8_t)(box->data[4] >> 4);
    length_size = (uint8_t)(box->data[4] & 0x0fu);
    base_offset_size = (uint8_t)(box->data[5] >> 4);
    index_size = (uint8_t)(box->data[5] & 0x0fu);
    if ((offset_size != 0u && offset_size != 4u && offset_size != 8u) ||
        (length_size != 0u && length_size != 4u && length_size != 8u) ||
        (base_offset_size != 0u && base_offset_size != 4u &&
         base_offset_size != 8u) ||
        (version == 0u && index_size != 0u) ||
        (index_size != 0u && index_size != 4u && index_size != 8u)) {
        return 0;
    }
    position = 6u;
    if (version == 2u) {
        if (box->size - position < 4u) return 0;
        item_count = qwimage_read_u32_be(box->data + position);
        position += 4u;
    } else {
        if (box->size - position < 2u) return 0;
        item_count = qwimage_read_u16_be(box->data + position);
        position += 2u;
    }
    if (!item_count || item_count > QWIMAGE_HEIF_MAX_ITEMS) return 0;
    for (uint32_t index = 0u; index < item_count; ++index) {
        uint64_t raw_id;
        uint64_t base_offset = 0u;
        uint64_t value;
        uint16_t construction_method = 0u;
        uint16_t data_reference_index;
        uint16_t extent_count;
        QwHeifItem *item;
        if (!heif_read_uint(box->data, box->size, &position,
                            version == 2u ? 4u : 2u, &raw_id)) {
            return 0;
        }
        if (version >= 1u) {
            if (!heif_read_uint(box->data, box->size, &position, 2u, &value))
                return 0;
            construction_method = (uint16_t)value;
            if ((construction_method & 0xfff0u) != 0u ||
                (construction_method & 0x000fu) > 1u) {
                return 0;
            }
        }
        if (!heif_read_uint(box->data, box->size, &position, 2u, &value))
            return 0;
        data_reference_index = (uint16_t)value;
        if (data_reference_index != 0u) return 0;
        if (!heif_read_uint(box->data, box->size, &position, base_offset_size,
                            &base_offset)) {
            return 0;
        }
        if (!heif_read_uint(box->data, box->size, &position, 2u, &value))
            return 0;
        extent_count = (uint16_t)value;
        if (!extent_count || extent_count > QWIMAGE_HEIF_MAX_EXTENTS)
            return 0;
        item = heif_ensure_item(context, (uint32_t)raw_id);
        if (!item || item->extent_count != 0u) return 0;
        item->construction_method = (uint8_t)construction_method;
        item->base_offset = base_offset;
        for (uint16_t extent = 0u; extent < extent_count; ++extent) {
            uint64_t extent_index = 0u;
            uint64_t extent_offset;
            uint64_t extent_length;
            if (version >= 1u && index_size != 0u &&
                !heif_read_uint(box->data, box->size, &position, index_size,
                                &extent_index)) {
                return 0;
            }
            (void)extent_index;
            if (!heif_read_uint(box->data, box->size, &position, offset_size,
                                &extent_offset) ||
                !heif_read_uint(box->data, box->size, &position, length_size,
                                &extent_length)) {
                return 0;
            }
            if (extent_length > SIZE_MAX) return 0;
            item->extents[extent].offset = (size_t)extent_offset;
            item->extents[extent].length = (size_t)extent_length;
        }
        item->extent_count = extent_count;
    }
    return position == box->size;
}

static int heif_parse_ipco(QwHeifContext *context, const QwHeifBox *box)
{
    size_t position = 0u;
    while (position < box->size) {
        QwHeifBox property;
        if (!heif_read_box(box->data, box->size, position, &property))
            return 0;
        if (context->property_count < QWIMAGE_HEIF_MAX_PROPERTIES) {
            QwHeifProperty *entry =
                &context->properties[context->property_count++];
            entry->type = property.type;
            entry->data = property.data;
            entry->size = property.size;
        }
        position = property.next;
    }
    return position == box->size;
}

static int heif_parse_ipma(QwHeifContext *context, const QwHeifBox *box)
{
    uint8_t version;
    uint32_t flags;
    uint32_t entry_count;
    size_t position = 8u;
    if (!box || box->size < 8u) return 0;
    version = box->data[0];
    flags = ((uint32_t)box->data[1] << 16) | ((uint32_t)box->data[2] << 8) |
            box->data[3];
    if (version > 1u || (flags & ~1u) != 0u) return 0;
    entry_count = qwimage_read_u32_be(box->data + 4u);
    if (!entry_count || entry_count > QWIMAGE_HEIF_MAX_ITEMS) return 0;
    for (uint32_t entry = 0u; entry < entry_count; ++entry) {
        uint64_t raw_id;
        uint8_t association_count;
        QwHeifItem *item;
        if (!heif_read_uint(box->data, box->size, &position,
                            version == 0u ? 2u : 4u, &raw_id)) {
            return 0;
        }
        item = heif_ensure_item(context, (uint32_t)raw_id);
        if (!item || position >= box->size) return 0;
        association_count = box->data[position++];
        for (uint8_t association = 0u; association < association_count;
             ++association) {
            uint64_t value;
            uint16_t property_index;
            if (!heif_read_uint(box->data, box->size, &position,
                                (flags & 1u) ? 2u : 1u, &value)) {
                return 0;
            }
            property_index = (uint16_t)(value & ((flags & 1u) ? 0x7fffu : 0x7fu));
            if (property_index == 0u ||
                property_index > context->property_count) {
                return 0;
            }
            if (item->association_count < QWIMAGE_HEIF_MAX_ASSOCIATIONS) {
                item->associations[item->association_count++] =
                    property_index - 1u;
            }
        }
    }
    return position == box->size;
}

static int heif_parse_iprp(QwHeifContext *context, const QwHeifBox *box)
{
    size_t position = 0u;
    int has_ipco = 0;
    int has_ipma = 0;
    while (position < box->size) {
        QwHeifBox child;
        if (!heif_read_box(box->data, box->size, position, &child)) return 0;
        if (child.type == heif_fourcc("ipco")) {
            if (has_ipco || !heif_parse_ipco(context, &child)) return 0;
            has_ipco = 1;
        }
        position = child.next;
    }
    position = 0u;
    while (position < box->size) {
        QwHeifBox child;
        if (!heif_read_box(box->data, box->size, position, &child)) return 0;
        if (child.type == heif_fourcc("ipma")) {
            if (has_ipma || !heif_parse_ipma(context, &child)) return 0;
            has_ipma = 1;
        }
        position = child.next;
    }
    return has_ipco && has_ipma;
}

static int heif_parse_iref(QwHeifContext *context, const QwHeifBox *box)
{
    uint8_t version;
    uint32_t flags;
    size_t position = 4u;
    if (!box || box->size < 4u) return 0;
    version = box->data[0];
    flags = ((uint32_t)box->data[1] << 16) | ((uint32_t)box->data[2] << 8) |
            box->data[3];
    if (version > 1u || flags != 0u) return 0;
    while (position < box->size) {
        QwHeifBox reference;
        size_t cursor;
        uint64_t from_id;
        uint64_t count;
        if (!heif_read_box(box->data, box->size, position, &reference))
            return 0;
        cursor = 0u;
        if (!heif_read_uint(reference.data, reference.size, &cursor,
                            version == 0u ? 2u : 4u, &from_id) ||
            !heif_read_uint(reference.data, reference.size, &cursor, 2u,
                            &count)) {
            return 0;
        }
        for (uint64_t index = 0u; index < count; ++index) {
            uint64_t to_id;
            if (!heif_read_uint(reference.data, reference.size, &cursor,
                                version == 0u ? 2u : 4u, &to_id)) {
                return 0;
            }
            if (reference.type == heif_fourcc("auxl") &&
                !context->has_aux_ref) {
                context->aux_from = (uint32_t)from_id;
                context->aux_to = (uint32_t)to_id;
                context->has_aux_ref = 1;
            }
        }
        if (cursor != reference.size) return 0;
        position = reference.next;
    }
    return position == box->size;
}

static int heif_parse_meta(QwHeifContext *context, const QwHeifBox *box)
{
    size_t position = 4u;
    int has_hdlr = 0;
    int has_pitm = 0;
    int has_iloc = 0;
    int has_iinf = 0;
    int has_iprp = 0;
    if (!box || box->size < 4u || box->data[0] > 1u) return 0;
    while (position < box->size) {
        QwHeifBox child;
        if (!heif_read_box(box->data, box->size, position, &child)) return 0;
        if (child.type == heif_fourcc("hdlr")) {
            if (has_hdlr || child.size < 12u ||
                memcmp(child.data + 8u, "pict", 4u) != 0) {
                return 0;
            }
            has_hdlr = 1;
        } else if (child.type == heif_fourcc("pitm")) {
            if (has_pitm || !heif_parse_pitm(context, &child)) return 0;
            has_pitm = 1;
        } else if (child.type == heif_fourcc("iloc")) {
            if (has_iloc || !heif_parse_iloc(context, &child)) return 0;
            has_iloc = 1;
        } else if (child.type == heif_fourcc("iinf")) {
            if (has_iinf || !heif_parse_iinf(context, &child)) return 0;
            has_iinf = 1;
        } else if (child.type == heif_fourcc("iprp")) {
            if (has_iprp || !heif_parse_iprp(context, &child)) return 0;
            has_iprp = 1;
        } else if (child.type == heif_fourcc("iref")) {
            if (!heif_parse_iref(context, &child)) return 0;
        } else if (child.type == heif_fourcc("idat")) {
            if (context->idat || child.size == 0u) return 0;
            context->idat = child.data;
            context->idat_size = child.size;
        }
        position = child.next;
    }
    return position == box->size && has_hdlr && has_pitm && has_iloc &&
           has_iinf && has_iprp;
}

static int heif_resolve_payload(QwHeifContext *context,
                                const QwHeifItem *item,
                                const uint8_t **out_data,
                                size_t *out_size)
{
    size_t total = 0u;
    const uint8_t *first = NULL;
    const uint8_t *base;
    size_t base_size;
    if (!item || !out_data || !out_size || item->extent_count == 0u) return 0;
    if (item->construction_method == 0u) {
        base = context->file;
        base_size = context->file_size;
    } else {
        base = context->idat;
        base_size = context->idat_size;
    }
    if (!base || item->base_offset > SIZE_MAX) return 0;
    for (size_t index = 0u; index < item->extent_count; ++index) {
        size_t extent_length = item->extents[index].length;
        size_t extent_offset = item->extents[index].offset;
        size_t absolute;
        if ((size_t)item->base_offset > SIZE_MAX - extent_offset) return 0;
        absolute = (size_t)item->base_offset + extent_offset;
        if (absolute > base_size || extent_length > base_size - absolute)
            return 0;
        if (index != 0u) {
            size_t expected = (size_t)item->base_offset +
                              item->extents[index - 1u].offset +
                              item->extents[index - 1u].length;
            if (expected != absolute) return 0;
        } else {
            first = base + absolute;
        }
        if (total > SIZE_MAX - extent_length) return 0;
        total += extent_length;
    }
    *out_data = first;
    *out_size = total;
    return 1;
}

static const QwHeifProperty *heif_item_property(const QwHeifContext *context,
                                                const QwHeifItem *item,
                                                uint32_t type)
{
    if (!context || !item) return NULL;
    for (size_t index = 0u; index < item->association_count; ++index) {
        uint32_t property_index = item->associations[index];
        if (property_index >= context->property_count) continue;
        if (context->properties[property_index].type == type)
            return &context->properties[property_index];
    }
    return NULL;
}

static int heif_read_ispe(const QwHeifProperty *property,
                          uint32_t *out_width,
                          uint32_t *out_height)
{
    if (!property || property->size != 12u || property->data[0] != 0u)
        return 0;
    *out_width = qwimage_read_u32_be(property->data + 4u);
    *out_height = qwimage_read_u32_be(property->data + 8u);
    return *out_width != 0u && *out_height != 0u;
}

int qwimage_heif_extract(const void *data, size_t size, uint32_t expected_type,
                         QwHeifImageInfo *out_info)
{
    const uint8_t *bytes = (const uint8_t *)data;
    QwHeifContext context;
    QwHeifItem *primary;
    QwHeifItem *alpha = NULL;
    QwHeifBox ftyp;
    size_t position;
    int has_meta = 0;
    int has_mdat = 0;
    const QwHeifProperty *property;

    if (!bytes || !size || !out_info) return 0;
    memset(out_info, 0, sizeof(*out_info));
    memset(&context, 0, sizeof(context));
    context.file = bytes;
    context.file_size = size;

    if (!heif_read_box(bytes, size, 0u, &ftyp) ||
        ftyp.type != heif_fourcc("ftyp") || ftyp.size < 8u) {
        return 0;
    }
    position = ftyp.next;
    while (position < size) {
        QwHeifBox box;
        if (!heif_read_box(bytes, size, position, &box) ||
            box.type == heif_fourcc("ftyp")) {
            return 0;
        }
        if (box.type == heif_fourcc("meta")) {
            if (has_meta || !heif_parse_meta(&context, &box)) return 0;
            has_meta = 1;
        } else if (box.type == heif_fourcc("mdat")) {
            if (box.size == 0u) return 0;
            has_mdat = 1;
        }
        position = box.next;
    }
    if (position != size || !has_meta || (!has_mdat && !context.idat))
        return 0;
    if (!context.has_primary) return 0;

    primary = heif_item_by_id(&context, context.primary_id);
    if (!primary || primary->type != expected_type) return 0;

    if (context.has_aux_ref && context.aux_to == primary->id) {
        QwHeifItem *candidate = heif_item_by_id(&context, context.aux_from);
        if (candidate && candidate->type == heif_fourcc("auxl")) alpha = candidate;
    }
    if (!alpha) {
        for (size_t index = 0u; index < context.item_count; ++index) {
            QwHeifItem *candidate = &context.items[index];
            if (candidate->type != heif_fourcc("auxl")) continue;
            alpha = candidate;
            break;
        }
    }

    if (!heif_resolve_payload(&context, primary, &out_info->payload,
                              &out_info->payload_size) ||
        out_info->payload_size == 0u) {
        return 0;
    }
    out_info->item_type = primary->type;

    property = heif_item_property(&context, primary, heif_fourcc("ispe"));
    if (!property ||
        !heif_read_ispe(property, &out_info->width, &out_info->height)) {
        return 0;
    }

    property = heif_item_property(&context, primary, heif_fourcc("pixi"));
    if (property && property->size >= 6u) {
        uint8_t channel_count = property->data[4];
        if (channel_count > 0u && channel_count <= 4u &&
            property->size >= 5u + channel_count) {
            out_info->channel_count = channel_count;
            for (uint8_t channel = 0u; channel < channel_count; ++channel)
                out_info->bits_per_channel[channel] = property->data[5u + channel];
        }
    }

    property = heif_item_property(&context, primary, heif_fourcc("colr"));
    if (property && property->size >= 11u &&
        memcmp(property->data, "nclx", 4u) == 0) {
        out_info->color_primaries = qwimage_read_u16_be(property->data + 4u);
        out_info->transfer_characteristics =
            qwimage_read_u16_be(property->data + 6u);
        out_info->matrix_coefficients =
            qwimage_read_u16_be(property->data + 8u);
        out_info->full_range = (property->data[10] & 0x80u) != 0u;
    } else if (property && property->size > 4u &&
               (memcmp(property->data, "prof", 4u) == 0 ||
                memcmp(property->data, "rICC", 4u) == 0)) {
        out_info->icc_profile = property->data + 4u;
        out_info->icc_size = property->size - 4u;
    }

    property = heif_item_property(&context, primary, heif_fourcc("av1C"));
    if (!property)
        property = heif_item_property(&context, primary, heif_fourcc("hvcC"));
    if (property && property->size > 0u) {
        out_info->codec_config = property->data;
        out_info->codec_config_size = property->size;
    }

    if (alpha) {
        const QwHeifProperty *alpha_ispe;
        if (!heif_resolve_payload(&context, alpha, &out_info->alpha_payload,
                                  &out_info->alpha_size) ||
            out_info->alpha_size == 0u) {
            return 0;
        }
        alpha_ispe = heif_item_property(&context, alpha, heif_fourcc("ispe"));
        if (alpha_ispe) {
            if (!heif_read_ispe(alpha_ispe, &out_info->alpha_width,
                                &out_info->alpha_height)) {
                return 0;
            }
        } else {
            out_info->alpha_width = out_info->width;
            out_info->alpha_height = out_info->height;
        }
        out_info->has_alpha = 1;
    }
    return 1;
}
