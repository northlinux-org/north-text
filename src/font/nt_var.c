#include "base/nt_fixed.h"
#include "font/nt_font_internal.h"
#include "font/nt_gvar.h"

#include <string.h>

#define FVAR NT_TAG('f', 'v', 'a', 'r')
#define AVAR NT_TAG('a', 'v', 'a', 'r')
#define OPSZ NT_TAG('o', 'p', 's', 'z')
#define HVAR NT_TAG('H', 'V', 'A', 'R')
#define VVAR NT_TAG('V', 'V', 'A', 'R')
#define MVAR NT_TAG('M', 'V', 'A', 'R')

typedef struct NtFvar {
    const uint8_t *axes;
    const uint8_t *instances;
    size_t axis_count;
    size_t axis_size;
    size_t instance_count;
    size_t instance_size;
} NtFvar;

static nt_status read_fvar(const nt_font_face *face, NtFvar *out)
{
    *out = (NtFvar){0};
    nt_font_table_view fvar = nt_font_table(face, FVAR);
    if (!fvar.data) {
        return NT_OK;
    }
    if (fvar.size < 16 || nt_be32(fvar.data) != 0x10000u) {
        return NT_ERR_INVALID_FONT;
    }
    size_t start = nt_be16(fvar.data + 4);
    size_t axes = nt_be16(fvar.data + 8);
    size_t axis_size = nt_be16(fvar.data + 10);
    size_t instances = nt_be16(fvar.data + 12);
    size_t instance_size = nt_be16(fvar.data + 14);
    if (start < 16 || axis_size < 20 || !nt_span_fits(fvar, start, axes * axis_size) ||
        (instances && instance_size < 4 + 4 * axes)) {
        return NT_ERR_INVALID_FONT;
    }
    size_t instance_start = start + axes * axis_size;
    if (!nt_span_fits(fvar, instance_start, instances * instance_size)) {
        return NT_ERR_INVALID_FONT;
    }
    *out = (NtFvar){fvar.data + start, fvar.data + instance_start, axes, axis_size, instances,
                    instance_size};
    return NT_OK;
}

static nt_status read_axis(NtFvar fvar, size_t index, nt_font_axis *out)
{
    if (index >= fvar.axis_count) {
        return NT_ERR_NOT_FOUND;
    }
    const uint8_t *p = fvar.axes + index * fvar.axis_size;
    *out = (nt_font_axis){nt_be32(p),
                          nt_signed32(nt_be32(p + 4)),
                          nt_signed32(nt_be32(p + 8)),
                          nt_signed32(nt_be32(p + 12)),
                          (uint16_t)nt_be16(p + 18),
                          (nt_be16(p + 16) & 1u) != 0};
    return out->min_16d16 <= out->default_16d16 && out->default_16d16 <= out->max_16d16
               ? NT_OK
               : NT_ERR_INVALID_FONT;
}

size_t nt_font_face_axis_count(const nt_font_face *face)
{
    NtFvar fvar;
    return face && read_fvar(face, &fvar) == NT_OK ? fvar.axis_count : 0;
}

nt_status nt_font_face_axis_at(const nt_font_face *face, size_t index, nt_font_axis *out)
{
    if (!face || !out) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    NtFvar fvar;
    nt_status status = read_fvar(face, &fvar);
    return status == NT_OK ? read_axis(fvar, index, out) : status;
}

size_t nt_font_face_named_instance_count(const nt_font_face *face)
{
    NtFvar fvar;
    return face && read_fvar(face, &fvar) == NT_OK ? fvar.instance_count : 0;
}

nt_status nt_font_face_named_instance_at(const nt_font_face *face, size_t index,
                                         nt_font_named_instance *out, nt_variation_coord *coords,
                                         size_t cap, size_t *out_count)
{
    if (!face || !out_count) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    *out_count = 0;
    NtFvar fvar;
    nt_status status = read_fvar(face, &fvar);
    if (status != NT_OK || index >= fvar.instance_count) {
        return status != NT_OK ? status : NT_ERR_NOT_FOUND;
    }
    *out_count = fvar.axis_count;
    if (coords && cap < fvar.axis_count) {
        return NT_ERR_BUFFER_TOO_SMALL;
    }
    const uint8_t *data = fvar.instances + index * fvar.instance_size;
    if (out) {
        uint16_t ps = UINT16_MAX;
        if (fvar.instance_size >= 6 + fvar.axis_count * 4) {
            ps = (uint16_t)nt_be16(data + 4 + fvar.axis_count * 4);
        }
        *out = (nt_font_named_instance){(uint16_t)nt_be16(data), ps};
    }
    if (coords) {
        for (size_t i = 0; i < fvar.axis_count; ++i) {
            coords[i] = (nt_variation_coord){nt_be32(fvar.axes + i * fvar.axis_size),
                                             nt_signed32(nt_be32(data + 4 + 4 * i))};
        }
    }
    return NT_OK;
}

static int32_t fraction_16d16(int32_t numerator, int32_t denominator)
{
    return (int32_t)(((int64_t)numerator * 65536 + denominator / 2) / denominator);
}

static int64_t round_16d16(int64_t value)
{
    int64_t whole = value / 65536;
    int64_t remainder = value % 65536;
    return whole + (remainder >= 32768 ? 1 : (remainder <= -32768 ? -1 : 0));
}

static int32_t region_scalar(const uint8_t *region, const int16_t *coords, size_t count)
{
    int32_t scalar = 65536;
    for (size_t axis = 0; axis < count; ++axis, region += 6) {
        int32_t start = nt_signed16(nt_be16(region));
        int32_t peak = nt_signed16(nt_be16(region + 2));
        int32_t end = nt_signed16(nt_be16(region + 4));
        int32_t coord = coords[axis];
        if (start > peak || peak > end || (start < 0 && end > 0) || !peak || coord == peak) {
            continue;
        }
        if (coord <= start || coord >= end) {
            return 0;
        }
        int32_t ratio = coord < peak ? fraction_16d16(coord - start, peak - start)
                                     : fraction_16d16(end - coord, end - peak);
        scalar = (int32_t)round_16d16((int64_t)scalar * ratio);
    }
    return scalar;
}

nt_status nt_variation_delta(const nt_font_instance *inst, nt_font_table_view store, uint32_t outer,
                             uint32_t inner, int32_t *out)
{
    *out = 0;
    if (outer == 0xFFFFu && inner == 0xFFFFu) {
        return NT_OK;
    }
    if (store.size < 8 || nt_be16(store.data) != 1) {
        return NT_ERR_INVALID_FONT;
    }
    uint32_t data_count = nt_be16(store.data + 6);
    if (outer >= data_count || data_count > (store.size - 8) / 4) {
        return NT_ERR_INVALID_FONT;
    }
    nt_font_table_view regions = nt_span_tail(store, nt_be32(store.data + 2));
    nt_font_table_view data = nt_span_tail(store, nt_be32(store.data + 8 + 4u * (size_t)outer));
    if (regions.size < 4 || data.size < 6 || nt_be16(regions.data) != inst->axis_count) {
        return NT_ERR_INVALID_FONT;
    }
    size_t region_count = nt_be16(regions.data + 2);
    size_t region_size = inst->axis_count * 6;
    uint32_t items = nt_be16(data.data);
    uint32_t words = nt_be16(data.data + 2);
    uint32_t used = nt_be16(data.data + 4);
    bool long_words = (words & 0x8000u) != 0;
    words &= 0x7FFFu;
    if ((region_size && region_count > (regions.size - 4) / region_size) || inner >= items ||
        words > used || used > (data.size - 6) / 2) {
        return NT_ERR_INVALID_FONT;
    }
    size_t first = 6 + (size_t)used * 2;
    size_t row_size = ((size_t)used + words) * (long_words ? 2u : 1u);
    if (row_size && items > (data.size - first) / row_size) {
        return NT_ERR_INVALID_FONT;
    }
    const uint8_t *row = data.data + first + inner * row_size;
    int64_t sum = 0;
    for (uint32_t i = 0; i < used; ++i) {
        uint32_t region = nt_be16(data.data + 6 + 2u * (size_t)i);
        if (region >= region_count) {
            return NT_ERR_INVALID_FONT;
        }
        size_t width = (size_t)(i < words ? 2u : 1u) * (long_words ? 2u : 1u);
        int32_t delta;
        if (width == 4) {
            delta = nt_signed32(nt_be32(row));
        } else if (width == 2) {
            delta = nt_signed16(nt_be16(row));
        } else {
            delta = row[0] < 128u ? row[0] : (int32_t)row[0] - 256;
        }
        row += width;
        sum += (int64_t)delta * region_scalar(regions.data + 4 + region * region_size, inst->coords,
                                              inst->axis_count);
    }
    int64_t result = round_16d16(sum);
    if (result < INT32_MIN || result > INT32_MAX) {
        return NT_ERR_OVERFLOW;
    }
    *out = (int32_t)result;
    return NT_OK;
}

nt_status nt_variation_scalars(const nt_font_instance *inst, nt_font_table_view store,
                               uint32_t index, int32_t *scalars, size_t cap, size_t *out_count)
{
    if (store.size < 8 || nt_be16(store.data) != 1) {
        return NT_ERR_INVALID_FONT;
    }
    size_t entries = nt_be16(store.data + 6);
    if (index >= entries || entries > (store.size - 8) / 4) {
        return NT_ERR_INVALID_FONT;
    }
    nt_font_table_view regions = nt_span_tail(store, nt_be32(store.data + 2));
    nt_font_table_view data = nt_span_tail(store, nt_be32(store.data + 8 + 4u * (size_t)index));
    if (regions.size < 4 || data.size < 6 || nt_be16(regions.data) != inst->axis_count) {
        return NT_ERR_INVALID_FONT;
    }
    size_t region_size = inst->axis_count * 6;
    size_t region_count = nt_be16(regions.data + 2);
    size_t used = nt_be16(data.data + 4);
    if ((region_size && region_count > (regions.size - 4) / region_size) ||
        used > (data.size - 6) / 2 || used > cap) {
        return NT_ERR_INVALID_FONT;
    }
    for (size_t i = 0; i < used; ++i) {
        uint32_t region = nt_be16(data.data + 6 + 2 * i);
        if (region >= region_count) {
            return NT_ERR_INVALID_FONT;
        }
        scalars[i] =
            region_scalar(regions.data + 4 + region * region_size, inst->coords, inst->axis_count);
    }
    *out_count = used;
    return NT_OK;
}

static nt_status mapped_delta(const nt_font_instance *inst, nt_font_table_view table,
                              size_t store_offset, size_t map_offset, uint32_t index, int32_t *out)
{
    uint32_t outer = 0;
    uint32_t inner = index;
    if (map_offset) {
        nt_font_table_view map = nt_span_tail(table, map_offset);
        if (map.size < 4 || map.data[0] > 1 || ((uint32_t)map.data[1] & 0xC0u)) {
            return NT_ERR_INVALID_FONT;
        }
        size_t header = map.data[0] == 0 ? 4 : 6;
        if (map.size < header) {
            return NT_ERR_INVALID_FONT;
        }
        uint32_t count = header == 4 ? nt_be16(map.data + 2) : nt_be32(map.data + 2);
        uint32_t form = map.data[1];
        unsigned bits = (form & 15u) + 1u;
        size_t width = ((form >> 4u) & 3u) + 1u;
        if (!count || count > (map.size - header) / width || bits > width * 8) {
            return NT_ERR_INVALID_FONT;
        }
        const uint8_t *entry = map.data + header + (index < count ? index : count - 1u) * width;
        uint32_t packed = 0;
        for (size_t i = 0; i < width; ++i) {
            packed = (packed << 8u) | entry[i];
        }
        outer = packed >> bits;
        inner = packed & ((1u << bits) - 1u);
    }
    return nt_variation_delta(inst, nt_span_tail(table, store_offset), outer, inner, out);
}

static nt_status map_segment(NtReader *reader, int16_t *coord)
{
    const uint8_t *header = nt_read_bytes(reader, 2);
    if (!header) {
        return NT_ERR_INVALID_FONT;
    }
    size_t count = nt_be16(header);
    const uint8_t *points = nt_read_bytes(reader, count * 4);
    if (!points || count < 3) {
        return NT_ERR_INVALID_FONT;
    }
    int32_t previous = -16385;
    int32_t mapped = 0;
    int32_t result = *coord;
    bool zero = false;
    for (size_t i = 0; i < count; ++i) {
        int32_t from = nt_signed16(nt_be16(points + i * 4));
        int32_t to = nt_signed16(nt_be16(points + i * 4 + 2));
        if (from <= previous || from > 16384 || to < -16384 || to > 16384 ||
            (i == 0 && (from != -16384 || to != -16384)) ||
            (i + 1 == count && (from != 16384 || to != 16384))) {
            return NT_ERR_INVALID_FONT;
        }
        zero = zero || (from == 0 && to == 0);
        if (*coord == from) {
            result = to;
        } else if (i && *coord > previous && *coord < from) {
            int32_t fraction = fraction_16d16(*coord - previous, from - previous);
            result = mapped + (int32_t)round_16d16((int64_t)(to - mapped) * fraction);
        }
        previous = from;
        mapped = to;
    }
    if (!zero) {
        return NT_ERR_INVALID_FONT;
    }
    *coord = (int16_t)result;
    return NT_OK;
}

static nt_status apply_avar(nt_font_instance *inst)
{
    nt_font_table_view avar = nt_font_table(inst->face, AVAR);
    if (!avar.data) {
        return NT_OK;
    }
    if (avar.size < 8 || nt_be16(avar.data + 6) != inst->axis_count) {
        return NT_ERR_INVALID_FONT;
    }
    uint32_t version = nt_be32(avar.data);
    if (version != 0x10000u && version != 0x20000u) {
        return NT_ERR_UNSUPPORTED;
    }
    NtReader reader = {avar, 8};
    for (size_t i = 0; i < inst->axis_count; ++i) {
        nt_status status = map_segment(&reader, &inst->coords[i]);
        if (status != NT_OK) {
            return status;
        }
    }
    if (version == 0x10000u) {
        return NT_OK;
    }
    const uint8_t *offsets = nt_read_bytes(&reader, 8);
    if (!offsets) {
        return NT_ERR_INVALID_FONT;
    }
    uint32_t map = nt_be32(offsets);
    uint32_t store = nt_be32(offsets + 4);
    if (!store || !inst->axis_count) {
        return NT_OK;
    }
    const nt_allocator *alloc = &inst->face->font->allocator;
    size_t bytes = inst->axis_count * sizeof(int16_t);
    int16_t *updated = nt_alloc(alloc, bytes, _Alignof(int16_t));
    if (!updated) {
        return NT_ERR_OUT_OF_MEMORY;
    }
    nt_status status = NT_OK;
    for (uint32_t i = 0; i < inst->axis_count; ++i) {
        int32_t delta;
        status = mapped_delta(inst, avar, store, map, i, &delta);
        if (status != NT_OK) {
            break;
        }
        int64_t value = (int64_t)inst->coords[i] + delta;
        updated[i] = (int16_t)(value < -16384 ? -16384 : (value > 16384 ? 16384 : value));
    }
    if (status == NT_OK) {
        memcpy(inst->coords, updated, bytes);
    }
    nt_free(alloc, updated, bytes);
    return status;
}

static int16_t normalize_axis(nt_font_axis axis, int32_t value)
{
    int64_t delta = (int64_t)value - axis.default_16d16;
    if (!delta) {
        return 0;
    }
    int64_t range = delta < 0 ? (int64_t)axis.default_16d16 - axis.min_16d16
                              : (int64_t)axis.max_16d16 - axis.default_16d16;
    int64_t scaled = delta * 16384;
    return (int16_t)((scaled + (scaled < 0 ? -range / 2 : range / 2)) / range);
}

static nt_status resolve_coords(nt_font_instance *inst, NtFvar fvar,
                                const nt_font_instance_desc *desc, int32_t size_points)
{
    const uint8_t *named = NULL;
    if (desc->named_instance_index != NT_NAMED_INSTANCE_NONE) {
        if (desc->named_instance_index >= fvar.instance_count) {
            return NT_ERR_NOT_FOUND;
        }
        named = fvar.instances + desc->named_instance_index * fvar.instance_size + 4;
    }
    for (size_t j = 0; j < desc->coord_count; ++j) {
        size_t i = 0;
        while (i < fvar.axis_count &&
               nt_be32(fvar.axes + i * fvar.axis_size) != desc->coords[j].tag) {
            ++i;
        }
        if (i == fvar.axis_count) {
            return NT_ERR_NOT_FOUND;
        }
    }
    for (size_t i = 0; i < fvar.axis_count; ++i) {
        nt_font_axis axis;
        nt_status status = read_axis(fvar, i, &axis);
        if (status != NT_OK) {
            return status;
        }
        int32_t value = named ? nt_signed32(nt_be32(named + 4 * i)) : axis.default_16d16;
        if (axis.tag == OPSZ && !named && desc->optical_sizing == NT_OPTICAL_SIZING_AUTO) {
            value = size_points;
        }
        for (size_t j = 0; j < desc->coord_count; ++j) {
            if (desc->coords[j].tag == axis.tag) {
                value = desc->coords[j].value_16d16;
            }
        }
        if (axis.tag == OPSZ && desc->optical_sizing == NT_OPTICAL_SIZING_MANUAL) {
            value = desc->optical_size_pt_16d16;
        }
        value = value < axis.min_16d16 ? axis.min_16d16 : value;
        value = value > axis.max_16d16 ? axis.max_16d16 : value;
        if (axis.tag == OPSZ) {
            inst->opsz = value;
            inst->has_opsz = true;
        }
        inst->coords[i] = normalize_axis(axis, value);
    }
    return NT_OK;
}

nt_status nt_font_instance_create(nt_font_face *face, const nt_font_instance_desc *desc,
                                  nt_font_instance **out_inst, nt_error *out_err)
{
    if (out_inst) {
        *out_inst = NULL;
    }
    if (!face || !out_inst || !desc || desc->struct_size < sizeof(*desc) || desc->size_16d16 <= 0 ||
        (desc->coord_count && !desc->coords) ||
        (desc->size_unit != NT_SIZE_UNIT_PX && desc->size_unit != NT_SIZE_UNIT_PT) ||
        (desc->optical_sizing != NT_OPTICAL_SIZING_AUTO &&
         desc->optical_sizing != NT_OPTICAL_SIZING_NONE &&
         desc->optical_sizing != NT_OPTICAL_SIZING_MANUAL)) {
        return nt_font_error(NT_ERR_INVALID_ARGUMENT, FVAR, 0, "font instance description",
                             out_err);
    }
    int64_t dpi = desc->dpi ? desc->dpi : 96;
    int64_t size_px = desc->size_16d16;
    int64_t size_points = desc->size_16d16;
    if (desc->size_unit == NT_SIZE_UNIT_PT) {
        size_px = (size_px * dpi + 36) / 72;
    } else {
        size_points = (size_points * 72 + dpi / 2) / dpi;
    }
    if (size_px <= 0 || size_px > INT32_MAX) {
        return nt_font_error(NT_ERR_OVERFLOW, FVAR, 0, "font pixel size", out_err);
    }
    NtFvar fvar;
    nt_status status = read_fvar(face, &fvar);
    if (status != NT_OK) {
        return nt_font_error(status, FVAR, 0, "variation axes", out_err);
    }
    size_t bytes = sizeof(nt_font_instance) + fvar.axis_count * sizeof(int16_t);
    nt_font_instance *inst =
        nt_calloc(&face->font->allocator, 1, bytes, _Alignof(nt_font_instance));
    if (!inst) {
        return nt_font_error(NT_ERR_OUT_OF_MEMORY, FVAR, 0, "font instance", out_err);
    }
    nt_ref_init(&inst->refs);
    inst->face = nt_font_face_retain(face);
    inst->axis_count = fvar.axis_count;
    inst->size_px_16d16 = (int32_t)size_px;
    status = resolve_coords(inst, fvar, desc, nt_clamp_i64_to_i32(size_points));
    uint32_t table = FVAR;
    if (status == NT_OK) {
        table = AVAR;
        status = apply_avar(inst);
    }
    if (status != NT_OK) {
        nt_font_instance_release(inst);
        return nt_font_error(status, table, 0, "variation coordinates", out_err);
    }
    *out_inst = inst;
    if (out_err) {
        *out_err = (nt_error){0};
    }
    return NT_OK;
}

nt_font_instance *nt_font_instance_retain(nt_font_instance *inst)
{
    if (inst) {
        nt_ref_retain(&inst->refs);
    }
    return inst;
}

void nt_font_instance_release(nt_font_instance *inst)
{
    if (inst && nt_ref_release(&inst->refs)) {
        nt_font_face *face = inst->face;
        size_t size = sizeof(*inst) + inst->axis_count * sizeof(int16_t);
        nt_free(&face->font->allocator, inst, size);
        nt_font_face_release(face);
    }
}

nt_font_face *nt_font_instance_face(const nt_font_instance *inst)
{
    return inst ? inst->face : NULL;
}

nt_status nt_font_instance_normalized_coords(const nt_font_instance *inst, int16_t *out, size_t cap,
                                             size_t *out_count)
{
    if (!inst || !out_count) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    *out_count = inst->axis_count;
    if (out) {
        if (cap < inst->axis_count) {
            return NT_ERR_BUFFER_TOO_SMALL;
        }
        memcpy(out, inst->coords, inst->axis_count * sizeof(*out));
    }
    return NT_OK;
}

nt_status nt_font_instance_resolved_opsz(const nt_font_instance *inst, int32_t *out_opsz)
{
    if (!inst || !out_opsz) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    if (!inst->has_opsz) {
        return NT_ERR_NOT_FOUND;
    }
    *out_opsz = inst->opsz;
    return NT_OK;
}

nt_status nt_font_glyf(const nt_font_face *face, uint32_t glyph, nt_font_table_view *out)
{
    if (glyph >= face->metrics.glyph_count) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    nt_font_table_view glyf = nt_font_table(face, NT_TAG('g', 'l', 'y', 'f'));
    nt_font_table_view loca = nt_font_table(face, NT_TAG('l', 'o', 'c', 'a'));
    if (!glyf.data || !loca.data) {
        return NT_ERR_NOT_FOUND;
    }
    uint32_t start;
    uint32_t end;
    if (face->loca_format) {
        start = nt_be32(loca.data + (size_t)glyph * 4);
        end = nt_be32(loca.data + (size_t)glyph * 4 + 4);
    } else {
        start = nt_be16(loca.data + (size_t)glyph * 2) * 2u;
        end = nt_be16(loca.data + (size_t)glyph * 2 + 2) * 2u;
    }
    if (end < start || !nt_span_fits(glyf, start, end - start) ||
        (end != start && end - start < 10u)) {
        return NT_ERR_INVALID_FONT;
    }
    *out = nt_span_slice(glyf, start, end - start);
    return NT_OK;
}

static void metric_pair(nt_font_table_view table, uint32_t glyph, uint32_t count, int32_t *advance,
                        int32_t *bearing)
{
    uint32_t last = glyph < count ? glyph : count - 1;
    *advance = (int32_t)nt_be16(table.data + (size_t)last * 4);
    uint32_t offset = glyph < count ? glyph * 4 + 2 : count * 4 + (glyph - count) * 2;
    *bearing = nt_signed16(nt_be16(table.data + offset));
}

static nt_status vary_metric(const nt_font_instance *inst, nt_font_table_view table, size_t field,
                             uint32_t glyph, int32_t *value)
{
    if (!table.data) {
        return NT_OK;
    }
    if (table.size < field + 4 || nt_be32(table.data) != 0x10000u) {
        return NT_ERR_INVALID_FONT;
    }
    uint32_t map = nt_be32(table.data + field);
    if (!map && field != 8) {
        return NT_OK;
    }
    int32_t delta;
    nt_status status = mapped_delta(inst, table, nt_be32(table.data + 4), map, glyph, &delta);
    int64_t result = (int64_t)*value + (status == NT_OK ? delta : 0);
    if (status == NT_OK && (result > INT32_MAX || result < INT32_MIN)) {
        return NT_ERR_OVERFLOW;
    }
    *value = (int32_t)result;
    return status;
}

static nt_status read_vorg(const nt_font_face *face, uint32_t glyph, int32_t *origin)
{
    nt_font_table_view table = nt_font_table(face, NT_TAG('V', 'O', 'R', 'G'));
    if (!table.data) {
        return NT_OK;
    }
    if (table.size < 8 || nt_be32(table.data) != 0x10000u ||
        nt_be16(table.data + 6) > (table.size - 8) / 4) {
        return NT_ERR_INVALID_FONT;
    }
    *origin = nt_signed16(nt_be16(table.data + 4));
    size_t first = 0;
    size_t end = nt_be16(table.data + 6);
    while (first < end) {
        size_t mid = first + (end - first) / 2;
        const uint8_t *record = table.data + 8 + mid * 4;
        uint32_t gid = nt_be16(record);
        if (gid == glyph) {
            *origin = nt_signed16(nt_be16(record + 2));
            break;
        }
        if (gid < glyph) {
            first = mid + 1;
        } else {
            end = mid;
        }
    }
    return NT_OK;
}

nt_status nt_font_base_glyph_metrics(const nt_font_instance *inst, uint32_t glyph,
                                     NtFontGlyphMetrics *out)
{
    const nt_font_face *face = inst->face;
    if (glyph >= face->metrics.glyph_count) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    NtFontGlyphMetrics values = {0};
    nt_font_table_view hmtx = nt_font_table(face, NT_TAG('h', 'm', 't', 'x'));
    metric_pair(hmtx, glyph, face->hmetric_count, &values.horizontal_advance, &values.left_bearing);
    int32_t y_max = 0;
    if (face->metrics.outline_kind == NT_OUTLINE_TRUETYPE) {
        nt_font_table_view glyf;
        nt_status status = nt_font_glyf(face, glyph, &glyf);
        if (status != NT_OK) {
            return status;
        }
        if (glyf.size) {
            y_max = nt_signed16(nt_be16(glyf.data + 8));
        }
    }
    if (face->vmetric_count) {
        nt_font_table_view vmtx = nt_font_table(face, NT_TAG('v', 'm', 't', 'x'));
        metric_pair(vmtx, glyph, face->vmetric_count, &values.vertical_advance,
                    &values.top_bearing);
        values.vertical_origin = values.top_bearing + y_max;
    } else {
        values.vertical_origin = face->metrics.ascent;
        values.vertical_advance = (int32_t)face->metrics.ascent - face->metrics.descent;
        values.top_bearing = values.vertical_origin - y_max;
    }
    nt_status status = read_vorg(face, glyph, &values.vertical_origin);
    if (status == NT_OK)
        *out = values;
    return status;
}

static nt_status glyph_metrics_fixed(const nt_font_instance *inst, uint32_t glyph,
                                     const NtGlyfOutline *outline, NtFontGlyphMetrics *out)
{
    NtFontGlyphMetrics values;
    uint32_t base = outline ? outline->metric_glyph : glyph;
    nt_status status = nt_font_base_glyph_metrics(inst, base, &values);
    if (status != NT_OK)
        return status;
    nt_font_table_view hvar = nt_font_table(inst->face, HVAR);
    nt_font_table_view vvar = nt_font_table(inst->face, VVAR);
    struct {
        nt_font_table_view table;
        size_t offset;
        int32_t *value;
    } changes[] = {
        {hvar, 8, &values.horizontal_advance}, {hvar, 12, &values.left_bearing},
        {vvar, 8, &values.vertical_advance},   {vvar, 12, &values.top_bearing},
        {vvar, 20, &values.vertical_origin},
    };
    for (size_t i = 0; status == NT_OK && i < sizeof(changes) / sizeof(changes[0]); ++i) {
        status = vary_metric(inst, changes[i].table, changes[i].offset, glyph, changes[i].value);
        if (status == NT_OK) {
            int32_t value = *changes[i].value;
            if (value < INT32_MIN / 64 || value > INT32_MAX / 64)
                status = NT_ERR_OVERFLOW;
            else
                *changes[i].value = value * 64;
        }
    }
    if (status != NT_OK)
        return status;
    if (outline && outline->varied) {
        int32_t x_min = 0;
        int32_t y_max = 0;
        if (outline->point_count) {
            x_min = outline->points[0].point.x;
            y_max = outline->points[0].point.y;
            for (size_t i = 1; i < outline->point_count; ++i) {
                nt_point_26d6 p = outline->points[i].point;
                if (p.x < x_min)
                    x_min = p.x;
                if (p.y > y_max)
                    y_max = p.y;
            }
        }
        const nt_point_26d6 *p = outline->phantom;
        int64_t advance = (int64_t)p[1].x - p[0].x;
        int64_t lsb = (int64_t)x_min - p[0].x;
        int64_t vertical = (int64_t)p[2].y - p[3].y;
        int64_t tsb = (int64_t)p[2].y - y_max;
        bool derive_lsb = !hvar.data || !nt_be32(hvar.data + 12);
        bool derive_tsb = !vvar.data || !nt_be32(vvar.data + 12);
        if ((!hvar.data && (advance < INT32_MIN || advance > INT32_MAX)) ||
            (derive_lsb && (lsb < INT32_MIN || lsb > INT32_MAX)) ||
            (!vvar.data && (vertical < INT32_MIN || vertical > INT32_MAX)) ||
            (derive_tsb && (tsb < INT32_MIN || tsb > INT32_MAX))) {
            return NT_ERR_OVERFLOW;
        }
        if (!hvar.data)
            values.horizontal_advance = (int32_t)advance;
        if (derive_lsb)
            values.left_bearing = (int32_t)lsb;
        if (!vvar.data)
            values.vertical_advance = (int32_t)vertical;
        if (derive_tsb)
            values.top_bearing = (int32_t)tsb;
        if (!vvar.data || !nt_be32(vvar.data + 20))
            values.vertical_origin = p[2].y;
    }
    *out = values;
    return NT_OK;
}

nt_status nt_font_fixed_glyph_metrics(const nt_font_instance *inst, uint32_t glyph,
                                      const NtGlyfOutline *outline, NtFontGlyphMetrics *out)
{
    if (outline || inst->face->metrics.outline_kind != NT_OUTLINE_TRUETYPE) {
        return glyph_metrics_fixed(inst, glyph, outline, out);
    }
    nt_font_table_view glyph_data;
    nt_status status = nt_font_glyf(inst->face, glyph, &glyph_data);
    if (status != NT_OK)
        return status;
    bool composite = glyph_data.size && nt_signed16(nt_be16(glyph_data.data)) < 0;
    bool variable = nt_font_table(inst->face, NT_TAG('g', 'v', 'a', 'r')).data != NULL;
    if (!composite && !variable)
        return glyph_metrics_fixed(inst, glyph, NULL, out);
    NtArena arena = nt_arena_create(&inst->face->font->allocator, 0, true);
    NtGlyfOutline loaded;
    status = nt_glyf_load(inst, glyph, NT_OUTLINE_FLAG_UNSCALED, &arena, &loaded);
    if (status == NT_OK)
        status = glyph_metrics_fixed(inst, glyph, &loaded, out);
    nt_arena_destroy(&arena);
    return status;
}

nt_status nt_font_scale(const nt_font_instance *inst, int32_t units, int32_t *out)
{
    return nt_mul_div_i32(units, inst->size_px_16d16,
                          (int32_t)inst->face->metrics.units_per_em * 1024, out)
               ? NT_OK
               : NT_ERR_OVERFLOW;
}

nt_status nt_font_scale_fixed(const nt_font_instance *inst, int32_t units, int32_t *out)
{
    return nt_mul_div_i32(units, inst->size_px_16d16,
                          (int32_t)inst->face->metrics.units_per_em * 65536, out)
               ? NT_OK
               : NT_ERR_OVERFLOW;
}

nt_status nt_font_instance_glyph_hmetrics(const nt_font_instance *inst, uint32_t glyph,
                                          int32_t *advance, int32_t *lsb)
{
    if (!inst || (!advance && !lsb)) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    NtFontGlyphMetrics metrics;
    nt_status status = nt_font_fixed_glyph_metrics(inst, glyph, NULL, &metrics);
    if (status == NT_OK) {
        status = nt_font_scale_fixed(inst, metrics.horizontal_advance, advance);
        if (status == NT_OK) {
            status = nt_font_scale_fixed(inst, metrics.left_bearing, lsb);
        }
    }
    return status;
}

nt_status nt_font_instance_glyph_vmetrics(const nt_font_instance *inst, uint32_t glyph,
                                          int32_t *advance, int32_t *tsb, int32_t *origin)
{
    if (!inst || (!advance && !tsb && !origin)) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    NtFontGlyphMetrics metrics;
    nt_status status = nt_font_fixed_glyph_metrics(inst, glyph, NULL, &metrics);
    if (status == NT_OK) {
        status = nt_font_scale_fixed(inst, metrics.vertical_advance, advance);
        if (status == NT_OK) {
            status = nt_font_scale_fixed(inst, metrics.top_bearing, tsb);
        }
        if (status == NT_OK) {
            status = nt_font_scale_fixed(inst, metrics.vertical_origin, origin);
        }
    }
    return status;
}

nt_status nt_font_instance_metrics(const nt_font_instance *inst, nt_font_scaled_metrics *out)
{
    if (!inst || !out) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    const nt_font_face_metrics *base = &inst->face->metrics;
    nt_font_scaled_metrics scaled;
    struct {
        uint32_t tag;
        int32_t units;
        int32_t *dest;
    } metrics[] = {
        {NT_TAG('h', 'a', 's', 'c'), base->ascent, &scaled.ascent},
        {NT_TAG('h', 'd', 's', 'c'), base->descent, &scaled.descent},
        {NT_TAG('h', 'l', 'g', 'p'), base->line_gap, &scaled.line_gap},
        {NT_TAG('c', 'p', 'h', 't'), base->cap_height, &scaled.cap_height},
        {NT_TAG('x', 'h', 'g', 't'), base->x_height, &scaled.x_height},
        {NT_TAG('u', 'n', 'd', 'o'), base->underline_position, &scaled.underline_position},
        {NT_TAG('u', 'n', 'd', 's'), base->underline_thickness, &scaled.underline_thickness},
        {NT_TAG('s', 't', 'r', 'o'), base->strikeout_position, &scaled.strikeout_position},
        {NT_TAG('s', 't', 'r', 's'), base->strikeout_thickness, &scaled.strikeout_thickness},
    };
    nt_font_table_view mvar = nt_font_table(inst->face, MVAR);
    size_t width = 0;
    size_t count = 0;
    if (mvar.data) {
        if (mvar.size < 12 || nt_be32(mvar.data) != 0x10000u) {
            return NT_ERR_INVALID_FONT;
        }
        width = nt_be16(mvar.data + 6);
        count = nt_be16(mvar.data + 8);
        if (width < 8 || count > (mvar.size - 12) / width) {
            return NT_ERR_INVALID_FONT;
        }
    }
    for (size_t i = 0; i < sizeof(metrics) / sizeof(metrics[0]); ++i) {
        int32_t delta = 0;
        for (size_t j = 0; j < count; ++j) {
            const uint8_t *record = mvar.data + 12 + j * width;
            if (nt_be32(record) == metrics[i].tag) {
                nt_status status =
                    nt_variation_delta(inst, nt_span_tail(mvar, nt_be16(mvar.data + 10)),
                                       nt_be16(record + 4), nt_be16(record + 6), &delta);
                if (status != NT_OK) {
                    return status;
                }
                break;
            }
        }
        int64_t units = (int64_t)metrics[i].units + delta;
        if (units < INT32_MIN || units > INT32_MAX ||
            nt_font_scale(inst, (int32_t)units, metrics[i].dest) != NT_OK) {
            return NT_ERR_OVERFLOW;
        }
    }
    *out = scaled;
    return NT_OK;
}
