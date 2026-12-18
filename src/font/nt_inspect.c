#include "font/nt_font_internal.h"

#define STAT NT_TAG('S', 'T', 'A', 'T')
#define BASE NT_TAG('B', 'A', 'S', 'E')
#define GSUB NT_TAG('G', 'S', 'U', 'B')
#define GPOS NT_TAG('G', 'P', 'O', 'S')
#define GDEF NT_TAG('G', 'D', 'E', 'F')

typedef struct NtStat {
    nt_font_table_view axes;
    nt_font_table_view values;
    size_t stride;
    size_t value_count;
} NtStat;

static nt_status stat_directory(const nt_font_face *face, NtStat *stat)
{
    nt_font_table_view table = nt_font_table(face, STAT);
    if (!table.data)
        return NT_ERR_NOT_FOUND;
    if (table.size < 18 || nt_be16(table.data) != 1)
        return NT_ERR_INVALID_FONT;
    size_t stride = nt_be16(table.data + 4);
    size_t axes = nt_be16(table.data + 6);
    size_t values = nt_be16(table.data + 12);
    stat->stride = stride;
    stat->value_count = values;
    stat->axes = nt_span_slice(table, nt_be32(table.data + 8), axes * stride);
    stat->values = nt_span_tail(table, nt_be32(table.data + 14));
    if (stride < 8 || (axes && !stat->axes.data) || values > stat->values.size / 2)
        return NT_ERR_INVALID_FONT;
    return NT_OK;
}

size_t nt_font_face_stat_axis_count(const nt_font_face *face)
{
    NtStat stat;
    return face && stat_directory(face, &stat) == NT_OK ? stat.axes.size / stat.stride : 0;
}

size_t nt_font_face_stat_value_count(const nt_font_face *face)
{
    NtStat stat;
    return face && stat_directory(face, &stat) == NT_OK ? stat.value_count : 0;
}

nt_status nt_font_face_stat_axis_at(const nt_font_face *face, size_t index, nt_font_stat_axis *out)
{
    if (!face || !out)
        return NT_ERR_INVALID_ARGUMENT;
    NtStat stat;
    nt_status status = stat_directory(face, &stat);
    if (status != NT_OK)
        return status;
    if (index >= stat.axes.size / stat.stride)
        return NT_ERR_NOT_FOUND;
    const uint8_t *axis = stat.axes.data + index * stat.stride;
    *out = (nt_font_stat_axis){nt_be32(axis), (uint16_t)nt_be16(axis + 4),
                               (uint16_t)nt_be16(axis + 6)};
    return NT_OK;
}

nt_status nt_font_face_stat_value_at(const nt_font_face *face, size_t index,
                                     nt_font_stat_value *out, nt_font_stat_coord *coords,
                                     size_t cap, size_t *out_count)
{
    if (!face || !out_count)
        return NT_ERR_INVALID_ARGUMENT;
    *out_count = 0;
    NtStat stat;
    nt_status status = stat_directory(face, &stat);
    if (status != NT_OK)
        return status;
    size_t values = stat.value_count;
    if (index >= values)
        return NT_ERR_NOT_FOUND;
    size_t offset = nt_be16(stat.values.data + 2 * index);
    nt_font_table_view record = nt_span_tail(stat.values, offset);
    if (offset < values * 2 || record.size < 8)
        return NT_ERR_INVALID_FONT;
    uint32_t format = nt_be16(record.data);
    if (!format || format > 4)
        return NT_ERR_UNSUPPORTED;
    size_t count = format == 4 ? nt_be16(record.data + 2) : 1;
    static const uint8_t min_size[] = {0, 12, 20, 16, 8};
    if (record.size < min_size[format] || !count || (format == 4 && count > (record.size - 8) / 6))
        return NT_ERR_INVALID_FONT;
    *out_count = count;
    if (coords && cap < count)
        return NT_ERR_BUFFER_TOO_SMALL;
    const uint8_t *p = record.data;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *coord = format == 4 ? p + 8 + i * 6 : p + 2;
        uint32_t axis = nt_be16(coord);
        if (axis >= stat.axes.size / stat.stride)
            return NT_ERR_INVALID_FONT;
    }
    if (coords) {
        for (size_t i = 0; i < count; ++i) {
            const uint8_t *coord = format == 4 ? p + 8 + i * 6 : p + 2;
            const uint8_t *value = format == 4 ? coord + 2 : p + 8;
            coords[i] = (nt_font_stat_coord){(uint16_t)nt_be16(coord), nt_signed32(nt_be32(value))};
        }
    }
    if (out) {
        *out = (nt_font_stat_value){.format = (uint16_t)format,
                                    .flags = (uint16_t)nt_be16(p + 4),
                                    .name_id = (uint16_t)nt_be16(p + 6)};
        if (format != 4) {
            int32_t nominal = nt_signed32(nt_be32(p + 8));
            out->min_16d16 = format == 2 ? nt_signed32(nt_be32(p + 12)) : nominal;
            out->max_16d16 = format == 2 ? nt_signed32(nt_be32(p + 16)) : nominal;
            out->linked_16d16 = format == 3 ? nt_signed32(nt_be32(p + 12)) : nominal;
        }
    }
    return NT_OK;
}

static bool tags_fit(nt_font_table_view list, size_t count_at)
{
    return nt_span_fits(list, count_at, 2) &&
           nt_be16(list.data + count_at) <= (list.size - count_at - 2) / 6;
}

static size_t find_tag_offset(nt_font_table_view list, size_t count_at, uint32_t tag)
{
    size_t count = nt_be16(list.data + count_at);
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *record = list.data + count_at + 2 + 6 * i;
        if (nt_be32(record) == tag)
            return nt_be16(record + 4);
    }
    return 0;
}

nt_status nt_font_face_baseline(const nt_font_face *face, bool vertical, uint32_t script_tag,
                                uint32_t baseline_tag, int32_t *out_design_units)
{
    if (!face || !out_design_units)
        return NT_ERR_INVALID_ARGUMENT;
    nt_font_table_view table = nt_font_table(face, BASE);
    if (!table.data)
        return NT_ERR_NOT_FOUND;
    if (table.size < 8 || nt_be16(table.data) != 1)
        return NT_ERR_INVALID_FONT;
    size_t offset = nt_be16(table.data + (vertical ? 6 : 4));
    if (!offset)
        return NT_ERR_NOT_FOUND;
    nt_font_table_view axis = nt_span_tail(table, offset);
    if (axis.size < 4)
        return NT_ERR_INVALID_FONT;
    nt_font_table_view tags = nt_span_tail(axis, nt_be16(axis.data));
    nt_font_table_view scripts = nt_span_tail(axis, nt_be16(axis.data + 2));
    if (!tags_fit(scripts, 0))
        return NT_ERR_INVALID_FONT;
    size_t script_offset = find_tag_offset(scripts, 0, script_tag);
    if (!script_offset)
        script_offset = find_tag_offset(scripts, 0, NT_TAG('D', 'F', 'L', 'T'));
    if (!script_offset)
        return NT_ERR_NOT_FOUND;
    nt_font_table_view script = nt_span_tail(scripts, script_offset);
    if (script.size < 6)
        return NT_ERR_INVALID_FONT;
    size_t values_offset = nt_be16(script.data);
    if (!values_offset)
        return NT_ERR_NOT_FOUND;
    nt_font_table_view values = nt_span_tail(script, values_offset);
    if (values.size < 4 || nt_be16(values.data + 2) > (values.size - 4) / 2)
        return NT_ERR_INVALID_FONT;
    size_t count = nt_be16(values.data + 2);
    size_t index = nt_be16(values.data);
    if (baseline_tag) {
        if (!nt_be16(axis.data))
            return NT_ERR_NOT_FOUND;
        if (tags.size < 2 || nt_be16(tags.data) > (tags.size - 2) / 4 ||
            nt_be16(tags.data) != count)
            return NT_ERR_INVALID_FONT;
        index = 0;
        while (index < count && nt_be32(tags.data + 2 + index * 4) != baseline_tag)
            ++index;
        if (index == count)
            return NT_ERR_NOT_FOUND;
    }
    if (index >= count)
        return NT_ERR_INVALID_FONT;
    size_t coordinates = nt_be16(values.data + 4 + 2 * index);
    if (!coordinates)
        return NT_ERR_NOT_FOUND;
    nt_font_table_view coordinate = nt_span_tail(values, coordinates);
    if (coordinate.size < 4)
        return NT_ERR_INVALID_FONT;
    uint32_t format = nt_be16(coordinate.data);
    if (!format || format > 3 || (format == 2 && coordinate.size < 8) ||
        (format == 3 && coordinate.size < 6))
        return NT_ERR_INVALID_FONT;
    *out_design_units = nt_signed16(nt_be16(coordinate.data + 2));
    return NT_OK;
}

static nt_status layout_list(const nt_font_face *face, uint32_t tag, size_t header_offset,
                             nt_font_table_view *list)
{
    if (tag != GSUB && tag != GPOS)
        return NT_ERR_INVALID_ARGUMENT;
    nt_font_table_view table = nt_font_table(face, tag);
    if (!table.data)
        return NT_ERR_NOT_FOUND;
    if (table.size < 10 || nt_be16(table.data) != 1)
        return NT_ERR_INVALID_FONT;
    size_t offset = nt_be16(table.data + header_offset);
    if (offset < 10)
        return NT_ERR_INVALID_FONT;
    *list = nt_span_tail(table, offset);
    return tags_fit(*list, 0) ? NT_OK : NT_ERR_INVALID_FONT;
}

static nt_status copy_tags(nt_font_table_view list, size_t count_at, uint32_t *out, size_t cap,
                           size_t *out_count)
{
    size_t count = nt_be16(list.data + count_at);
    *out_count = count;
    if (out && cap < count)
        return NT_ERR_BUFFER_TOO_SMALL;
    if (out) {
        for (size_t i = 0; i < count; ++i)
            out[i] = nt_be32(list.data + count_at + 2 + 6 * i);
    }
    return NT_OK;
}

static nt_status layout_script(const nt_font_face *face, uint32_t tag, uint32_t script_tag,
                               nt_font_table_view *script)
{
    nt_font_table_view list;
    nt_status status = layout_list(face, tag, 4, &list);
    if (status != NT_OK)
        return status;
    size_t offset = find_tag_offset(list, 0, script_tag);
    if (!offset)
        return NT_ERR_NOT_FOUND;
    *script = nt_span_tail(list, offset);
    return tags_fit(*script, 2) ? NT_OK : NT_ERR_INVALID_FONT;
}

nt_status nt_font_face_ot_scripts(const nt_font_face *face, uint32_t tag, uint32_t *out, size_t cap,
                                  size_t *out_count)
{
    if (!face || !out_count)
        return NT_ERR_INVALID_ARGUMENT;
    *out_count = 0;
    nt_font_table_view list;
    nt_status status = layout_list(face, tag, 4, &list);
    return status == NT_OK ? copy_tags(list, 0, out, cap, out_count) : status;
}

nt_status nt_font_face_ot_languages(const nt_font_face *face, uint32_t tag, uint32_t script_tag,
                                    uint32_t *out, size_t cap, size_t *out_count)
{
    if (!face || !out_count)
        return NT_ERR_INVALID_ARGUMENT;
    *out_count = 0;
    nt_font_table_view script;
    nt_status status = layout_script(face, tag, script_tag, &script);
    return status == NT_OK ? copy_tags(script, 2, out, cap, out_count) : status;
}

nt_status nt_font_face_ot_features(const nt_font_face *face, uint32_t tag, uint32_t script_tag,
                                   uint32_t language_tag, uint32_t *out, size_t cap,
                                   size_t *out_count)
{
    if (!face || !out_count)
        return NT_ERR_INVALID_ARGUMENT;
    *out_count = 0;
    nt_font_table_view features;
    nt_status status = layout_list(face, tag, 6, &features);
    if (status != NT_OK)
        return status;
    if (!script_tag)
        return copy_tags(features, 0, out, cap, out_count);
    nt_font_table_view script;
    status = layout_script(face, tag, script_tag, &script);
    if (status != NT_OK)
        return status;
    size_t offset = language_tag ? find_tag_offset(script, 2, language_tag) : nt_be16(script.data);
    if (!offset)
        return NT_ERR_NOT_FOUND;
    nt_font_table_view language = nt_span_tail(script, offset);
    if (language.size < 6 || nt_be16(language.data + 4) > (language.size - 6) / 2)
        return NT_ERR_INVALID_FONT;
    uint32_t required = nt_be16(language.data + 2);
    size_t count = nt_be16(language.data + 4);
    size_t feature_count = nt_be16(features.data);
    for (size_t i = 0; i < count; ++i) {
        if (nt_be16(language.data + 6 + 2 * i) >= feature_count)
            return NT_ERR_INVALID_FONT;
    }
    if (required != UINT16_MAX && required >= feature_count)
        return NT_ERR_INVALID_FONT;
    *out_count = count + (size_t)(required != UINT16_MAX);
    if (out && cap < *out_count)
        return NT_ERR_BUFFER_TOO_SMALL;
    if (out) {
        size_t pos = 0;
        if (required != UINT16_MAX)
            out[pos++] = nt_be32(features.data + 2 + (size_t)required * 6);
        for (size_t i = 0; i < count; ++i) {
            size_t index = nt_be16(language.data + 6 + 2 * i);
            out[pos++] = nt_be32(features.data + 2 + index * 6);
        }
    }
    return NT_OK;
}

static bool broken_table(const nt_font_face *face, uint32_t tag, nt_font_table_view table)
{
    if (tag == GDEF) {
        if (table.size < 12 || nt_be16(table.data) != 1)
            return true;
        uint32_t version = nt_be16(table.data + 2);
        return version > 3 || (version >= 2 && table.size < 14) ||
               (version == 3 && table.size < 18);
    }
    if (tag == GSUB || tag == GPOS) {
        nt_font_table_view list;
        return !table.data || table.size < 10 || layout_list(face, tag, 4, &list) != NT_OK ||
               layout_list(face, tag, 6, &list) != NT_OK ||
               nt_be16(table.data + 8) > table.size - 2;
    }
    if (tag == STAT) {
        NtStat stat;
        return stat_directory(face, &stat) != NT_OK;
    }
    if (tag == NT_TAG('n', 'a', 'm', 'e')) {
        return table.size < 6 || (nt_be16(table.data + 2) && !nt_font_face_name_count(face));
    }
    if (tag == NT_TAG('f', 'v', 'a', 'r')) {
        return table.size < 16 || !nt_font_face_axis_count(face);
    }
    if (tag == NT_TAG('O', 'S', '/', '2')) {
        if (table.size < 2)
            return true;
        const uint8_t lengths[] = {78, 86, 96, 96, 96, 100};
        uint32_t version = nt_be16(table.data);
        return table.size < lengths[version < 6 ? version : 5];
    }
    return false;
}

nt_status nt_font_face_validate(const nt_font_face *face, nt_font_validation_report *out)
{
    if (!face || !out)
        return NT_ERR_INVALID_ARGUMENT;
    *out = (nt_font_validation_report){0};
    size_t count = nt_font_face_table_count(face);
    for (size_t i = 0; i < count; ++i) {
        nt_font_table_info info;
        if (nt_font_face_table_at(face, i, &info) != NT_OK)
            return NT_ERR_INTERNAL;
        uint32_t tag = info.tag;
        if (tag == NT_TAG('m', 'o', 'r', 'x') || tag == NT_TAG('k', 'e', 'r', 'x') ||
            tag == NT_TAG('t', 'r', 'a', 'k') || tag == NT_TAG('S', 'i', 'l', 'f')) {
            if (!out->unsupported_tables++)
                out->first_unsupported_tag = tag;
        } else if (broken_table(face, tag,
                                nt_span_slice(face->font->blob, info.offset, info.size))) {
            if (!out->malformed_tables++)
                out->first_malformed_tag = tag;
        }
    }
    if (out->malformed_tables)
        return NT_ERR_INVALID_FONT;
    return out->unsupported_tables ? NT_ERR_UNSUPPORTED : NT_OK;
}
