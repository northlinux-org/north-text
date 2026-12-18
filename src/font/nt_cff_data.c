#include "font/nt_cff_data.h"

#include "gen/nt_cff_names.inc"

#include <string.h>

#define TYPE2_STACK 513u

static uint32_t cff_integer(const uint8_t *data, size_t bytes)
{
    uint32_t value = 0;
    for (size_t i = 0; i < bytes; ++i) {
        value = (value << 8u) | data[i];
    }
    return value;
}

static bool cff_index(NtReader *reader, bool cff2, NtCffIndex *index)
{
    *index = (NtCffIndex){0};
    size_t count_size = cff2 ? 4 : 2;
    const uint8_t *count_ptr = nt_read_bytes(reader, count_size);
    if (!count_ptr) {
        return false;
    }
    uint32_t count = cff_integer(count_ptr, count_size);
    if (!count) {
        return true;
    }
    const uint8_t *width_ptr = nt_read_bytes(reader, 1);
    if (!width_ptr || *width_ptr < 1 || *width_ptr > 4 ||
        count >= (reader->span.size - reader->cursor) / *width_ptr) {
        return false;
    }
    uint8_t width = *width_ptr;
    const uint8_t *offsets = nt_read_bytes(reader, ((size_t)count + 1) * width);
    uint32_t first = cff_integer(offsets, width);
    uint32_t end = cff_integer(offsets + (size_t)count * width, width);
    if (first != 1 || end < first) {
        return false;
    }
    const uint8_t *data = nt_read_bytes(reader, end - 1u);
    if (!data) {
        return false;
    }
    *index = (NtCffIndex){offsets, {data, end - 1u}, count, width};
    return true;
}

nt_font_table_view nt_cff_object(const NtCffIndex *index, uint32_t item)
{
    if (item >= index->count) {
        return (nt_font_table_view){0};
    }
    const uint8_t *offset = index->offsets + (size_t)item * index->width;
    uint32_t first = cff_integer(offset, index->width);
    uint32_t end = cff_integer(offset + index->width, index->width);
    return first && end >= first ? nt_span_slice(index->data, first - 1u, end - first)
                                 : (nt_font_table_view){0};
}

bool nt_cff_small_integer(NtReader *reader, uint32_t op, int32_t *out)
{
    if (op >= 32 && op <= 246) {
        *out = (int32_t)op - 139;
        return true;
    }
    if (op >= 247 && op <= 254) {
        const uint8_t *low = nt_read_bytes(reader, 1);
        if (!low) {
            return false;
        }
        int32_t high = op <= 250 ? (int32_t)op - 247 : (int32_t)op - 251;
        int32_t amount = high * 256 + *low + 108;
        *out = op <= 250 ? amount : -amount;
        return true;
    }
    if (op == 28) {
        const uint8_t *bytes = nt_read_bytes(reader, 2);
        if (bytes) {
            *out = nt_signed16(nt_be16(bytes));
        }
        return bytes != NULL;
    }
    return false;
}

static bool dict_real(NtReader *reader, double *out)
{
    double magnitude = 0;
    double divisor = 1;
    unsigned exponent = 0;
    int exponent_sign = 0;
    bool negative = false;
    bool decimal = false;
    bool digits = false;
    bool exponent_digits = false;
    const uint8_t *byte;
    while ((byte = nt_read_bytes(reader, 1))) {
        const unsigned nibbles[] = {(unsigned)*byte >> 4u, (unsigned)*byte & 15u};
        for (size_t i = 0; i < 2; ++i) {
            unsigned nibble = nibbles[i];
            if (nibble == 15) {
                if (!digits || (exponent_sign && !exponent_digits))
                    return false;
                double value = magnitude / divisor;
                for (unsigned j = 0; j < exponent; ++j)
                    value = exponent_sign < 0 ? value / 10 : value * 10;
                *out = negative ? -value : value;
                return value <= 1e100;
            }
            if (nibble <= 9) {
                if (exponent_sign) {
                    exponent = exponent * 10 + nibble;
                    if (exponent > 308)
                        return false;
                    exponent_digits = true;
                } else {
                    if (magnitude > 1e100 || divisor > 1e100)
                        return false;
                    magnitude = magnitude * 10 + nibble;
                    if (decimal)
                        divisor *= 10;
                    digits = true;
                }
            } else if (nibble == 10 && !decimal && !exponent_sign) {
                decimal = true;
            } else if ((nibble == 11 || nibble == 12) && digits && !exponent_sign) {
                exponent_sign = nibble == 11 ? 1 : -1;
            } else if (nibble == 14 && !digits && !decimal && !negative) {
                negative = true;
            } else {
                return false;
            }
        }
    }
    return false;
}

static bool dict_number(NtReader *reader, uint32_t op, double *out, bool *integer)
{
    *integer = op != 30;
    if (op == 30) {
        return dict_real(reader, out);
    }
    if (op == 29) {
        const uint8_t *data = nt_read_bytes(reader, 4);
        if (!data)
            return false;
        *out = nt_signed32(nt_be32(data));
        return true;
    }
    int32_t value;
    if (!nt_cff_small_integer(reader, op, &value))
        return false;
    *out = value;
    return true;
}

static bool dict_offsets(uint32_t op, const double *args, const bool *integer, size_t count,
                         NtCffDict *dict, bool cff2, bool private_dict)
{
    uint32_t *field = NULL;
    switch (op) {
    case 15:
        if (!cff2 && !private_dict)
            field = &dict->charset;
        break;
    case 17:
        if (!private_dict)
            field = &dict->charstrings;
        break;
    case 18:
        if (!private_dict) {
            if (count != 2 || !integer[0] || !integer[1] || args[0] < 0 || args[1] < 0) {
                return false;
            }
            dict->private_size = (uint32_t)args[0];
            dict->private_offset = (uint32_t)args[1];
        }
        break;
    case 19:
        if (private_dict)
            field = &dict->subrs;
        break;
    case 22:
        if (cff2 && private_dict)
            field = &dict->vsindex;
        break;
    case 24:
        if (cff2 && !private_dict)
            field = &dict->vstore;
        break;
    case 0xC07:
        if (!private_dict) {
            if (count != 6)
                return false;
            for (size_t i = 0; i < count; ++i)
                dict->matrix[i] = args[i];
            dict->has_matrix = true;
        }
        break;
    case 0xC06:
        if (!cff2 && !private_dict && (count != 1 || args[0] != 2))
            return false;
        break;
    case 0xC24:
        if (!private_dict)
            field = &dict->fd_array;
        break;
    case 0xC25:
        if (!private_dict)
            field = &dict->fd_select;
        break;
    default:
        break;
    }
    if (field) {
        if (count != 1 || !integer[0] || args[0] < 0) {
            return false;
        }
        *field = (uint32_t)args[0];
    }
    return true;
}

static bool parse_dict(nt_font_table_view data, bool cff2, bool private_dict, NtCffDict *dict)
{
    NtReader reader = {data, 0};
    double args[TYPE2_STACK];
    bool integer[TYPE2_STACK];
    size_t count = 0;
    while (reader.cursor < data.size) {
        uint32_t op = *nt_read_bytes(&reader, 1);
        if (op == 28 || op == 29 || op == 30 || op >= 32) {
            if (count == TYPE2_STACK || !dict_number(&reader, op, &args[count], &integer[count])) {
                return false;
            }
            ++count;
            continue;
        }
        if (op == 12) {
            const uint8_t *escaped = nt_read_bytes(&reader, 1);
            if (!escaped)
                return false;
            op = 0xC00u | *escaped;
        }
        if (!dict_offsets(op, args, integer, count, dict, cff2, private_dict)) {
            return false;
        }
        count = 0;
    }
    return data.data && !count;
}

static bool select_dict(nt_font_table_view select, uint32_t glyph, uint32_t glyph_count,
                        uint32_t *out)
{
    if (!select.size) {
        return false;
    }
    unsigned format = select.data[0];
    if (format == 0) {
        if (glyph_count > select.size - 1)
            return false;
        *out = select.data[1u + glyph];
        return true;
    }
    if (format != 3 && format != 4) {
        return false;
    }
    size_t width = format == 3 ? 2 : 4;
    size_t fd_width = format == 3 ? 1 : 2;
    size_t record_size = width + fd_width;
    if (select.size < 1 + 2 * width) {
        return false;
    }
    uint32_t count = cff_integer(select.data + 1, width);
    if (!count || count > (select.size - 1 - 2 * width) / record_size) {
        return false;
    }
    const uint8_t *records = select.data + 1 + width;
    if (cff_integer(records, width) ||
        cff_integer(records + count * record_size, width) != glyph_count) {
        return false;
    }
    size_t first = 0;
    size_t end = count;
    while (first + 1 < end) {
        size_t mid = first + (end - first) / 2;
        if (cff_integer(records + mid * record_size, width) <= glyph) {
            first = mid;
        } else {
            end = mid;
        }
    }
    *out = cff_integer(records + first * record_size + width, fd_width);
    return true;
}

nt_status nt_cff_font_init(const nt_font_face *face, bool cff2, NtCffFont *out)
{
    uint32_t tag = cff2 ? NT_TAG('C', 'F', 'F', '2') : NT_TAG('C', 'F', 'F', ' ');
    nt_font_table_view data = nt_font_table(face, tag);
    size_t size = cff2 ? 5 : 4;
    if (data.size < size || data.data[0] != (cff2 ? 2 : 1) || data.data[2] < size) {
        return NT_ERR_INVALID_FONT;
    }
    *out = (NtCffFont){.table = data, .cff2 = cff2};
    NtReader reader = {data, data.data[2]};
    nt_font_table_view top;
    if (cff2) {
        size_t length = nt_be16(data.data + 3);
        top = nt_span_slice(data, reader.cursor, length);
        if (!nt_read_bytes(&reader, length))
            return NT_ERR_INVALID_FONT;
    } else {
        NtCffIndex names;
        NtCffIndex top_index;
        if (!cff_index(&reader, false, &names) || names.count != 1 ||
            !cff_index(&reader, false, &top_index) || top_index.count != 1 ||
            !cff_index(&reader, false, &out->strings))
            return NT_ERR_INVALID_FONT;
        top = nt_cff_object(&top_index, 0);
    }
    if (!parse_dict(top, cff2, false, &out->top) || !out->top.charstrings ||
        !cff_index(&reader, cff2, &out->globals))
        return NT_ERR_INVALID_FONT;
    NtReader char_reader = {data, out->top.charstrings};
    if (!cff_index(&char_reader, cff2, &out->glyphs) ||
        out->glyphs.count != face->metrics.glyph_count)
        return NT_ERR_INVALID_FONT;
    if (out->top.vstore) {
        nt_font_table_view block = nt_span_tail(data, out->top.vstore);
        if (block.size < 2)
            return NT_ERR_INVALID_FONT;
        uint32_t length = nt_be16(block.data);
        out->store = length == 65535u ? nt_span_tail(block, 2) : nt_span_slice(block, 2, length);
        if (!out->store.data)
            return NT_ERR_INVALID_FONT;
    }
    return NT_OK;
}

nt_status nt_cff_program(const NtCffFont *font, uint32_t glyph, NtCffProgram *out)
{
    nt_font_table_view data = font->table;
    *out = (NtCffProgram){.code = nt_cff_object(&font->glyphs, glyph)};
    if (!out->code.data)
        return NT_ERR_INVALID_FONT;
    bool cff2 = font->cff2;
    NtCffDict dict = font->top;
    if (!cff2 && dict.has_matrix) {
        out->has_matrix = true;
        for (size_t i = 0; i < 6; ++i)
            out->matrix[i] = dict.matrix[i];
    }
    if (dict.fd_array) {
        uint32_t chosen = 0;
        NtReader reader = {data, dict.fd_array};
        NtCffIndex fonts;
        if (!cff_index(&reader, cff2, &fonts) ||
            (dict.fd_select && !select_dict(nt_span_tail(data, dict.fd_select), glyph,
                                            font->glyphs.count, &chosen)) ||
            (!dict.fd_select && fonts.count != 1))
            return NT_ERR_INVALID_FONT;
        dict = (NtCffDict){0};
        if (!parse_dict(nt_cff_object(&fonts, chosen), cff2, false, &dict))
            return NT_ERR_INVALID_FONT;
        if (!cff2 && dict.has_matrix) {
            double top[6] = {1, 0, 0, 1, 0, 0};
            if (out->has_matrix) {
                for (size_t i = 0; i < 6; ++i)
                    top[i] = out->matrix[i];
            }
            for (size_t i = 0; i < 6; i += 2) {
                double x = dict.matrix[i];
                double y = dict.matrix[i + 1];
                out->matrix[i] = top[0] * x + top[2] * y;
                out->matrix[i + 1] = top[1] * x + top[3] * y;
            }
            out->matrix[4] += top[4];
            out->matrix[5] += top[5];
            out->has_matrix = true;
        }
    }
    if (dict.private_size) {
        nt_font_table_view private_dict =
            nt_span_slice(data, dict.private_offset, dict.private_size);
        NtCffDict properties = {0};
        if (!parse_dict(private_dict, cff2, true, &properties))
            return NT_ERR_INVALID_FONT;
        out->vsindex = properties.vsindex;
        if (properties.subrs) {
            if (properties.subrs < dict.private_size ||
                properties.subrs > data.size - dict.private_offset)
                return NT_ERR_INVALID_FONT;
            NtReader subrs = {data, (size_t)dict.private_offset + properties.subrs};
            if (!cff_index(&subrs, cff2, &out->locals))
                return NT_ERR_INVALID_FONT;
        }
    }
    return NT_OK;
}

static nt_status predefined_sid(uint32_t charset, uint32_t glyph, uint32_t *out)
{
    if (!charset) {
        if (glyph >= 229)
            return NT_ERR_INVALID_FONT;
        *out = glyph;
    } else {
        const uint16_t *list = charset == 1 ? cff_expert_charset : cff_expert_subset;
        size_t count = charset == 1 ? sizeof(cff_expert_charset) / sizeof(list[0])
                                    : sizeof(cff_expert_subset) / sizeof(list[0]);
        if (glyph >= count)
            return NT_ERR_INVALID_FONT;
        *out = list[glyph];
    }
    return NT_OK;
}

static nt_status charset_lookup(const NtCffFont *font, uint32_t glyph, uint32_t sid, uint32_t *out)
{
    bool reverse = glyph == UINT32_MAX;
    uint32_t charset = font->top.charset;
    if (!reverse && !glyph) {
        *out = 0;
        return NT_OK;
    }
    if (charset <= 2) {
        if (!reverse)
            return predefined_sid(charset, glyph, out);
        for (uint32_t i = 1; i < font->glyphs.count; ++i) {
            uint32_t value;
            nt_status status = predefined_sid(charset, i, &value);
            if (status != NT_OK)
                return status;
            if (value == sid) {
                *out = i;
                return NT_OK;
            }
        }
        return NT_ERR_NOT_FOUND;
    }
    NtReader reader = {font->table, charset};
    const uint8_t *format_ptr = nt_read_bytes(&reader, 1);
    if (!format_ptr || *format_ptr > 2)
        return NT_ERR_INVALID_FONT;
    uint32_t format = *format_ptr;
    uint32_t start_glyph = 1;
    while (start_glyph < font->glyphs.count) {
        const uint8_t *record = nt_read_bytes(&reader, 2u + format);
        if (!record)
            return NT_ERR_INVALID_FONT;
        uint32_t first = nt_be16(record);
        uint32_t span =
            format == 0 ? 1u : (format == 1 ? 1u + record[2] : 1u + nt_be16(record + 2));
        if (span > font->glyphs.count - start_glyph || span - 1u > UINT16_MAX - first)
            return NT_ERR_INVALID_FONT;
        if (!reverse && glyph >= start_glyph && glyph - start_glyph < span) {
            *out = first + glyph - start_glyph;
            return NT_OK;
        }
        if (reverse && sid >= first && sid - first < span) {
            *out = start_glyph + sid - first;
            return NT_OK;
        }
        start_glyph += span;
    }
    return NT_ERR_NOT_FOUND;
}

nt_status nt_cff_glyph_name(const nt_font_face *face, uint32_t glyph, nt_font_table_view *out)
{
    if (face->metrics.outline_kind != NT_OUTLINE_CFF)
        return NT_ERR_NOT_FOUND;
    NtCffFont font;
    nt_status status = nt_cff_font_init(face, false, &font);
    if (status != NT_OK || font.top.fd_array)
        return status != NT_OK ? status : NT_ERR_NOT_FOUND;
    uint32_t sid;
    status = charset_lookup(&font, glyph, 0, &sid);
    if (status != NT_OK)
        return status;
    const size_t standard = sizeof(cff_standard_strings) / sizeof(cff_standard_strings[0]);
    if (sid < standard) {
        const char *name = cff_standard_strings[sid];
        *out = (nt_font_table_view){(const uint8_t *)name, strlen(name)};
    } else {
        *out = nt_cff_object(&font.strings, sid - (uint32_t)standard);
    }
    return out->data ? NT_OK : NT_ERR_INVALID_FONT;
}

nt_status nt_cff_seac_glyph(const NtCffFont *font, uint32_t code, uint32_t *out)
{
    if (font->cff2 || font->top.fd_array || code > 255 || !cff_standard_encoding[code])
        return NT_ERR_INVALID_FONT;
    return charset_lookup(font, UINT32_MAX, cff_standard_encoding[code], out);
}
