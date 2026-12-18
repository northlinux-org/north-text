#include "base/nt_fixed.h"
#include "font/nt_gvar.h"

#include <string.h>

#define MAX_POINTS 65536u
#define MAX_DEPTH 64u
#define X_SHORT 2u
#define Y_SHORT 4u
#define REPEAT 8u
#define X_SAME 16u
#define Y_SAME 32u
#define OVERLAP_SIMPLE 64u
#define ARG_WORDS 1u
#define ARG_XY 2u
#define ROUND_XY 4u
#define SCALE 8u
#define MORE_COMPONENTS 32u
#define XY_SCALE 64u
#define MATRIX 128u
#define INSTRUCTIONS 256u
#define MY_METRICS 512u
#define OVERLAP_COMPOUND 1024u
#define SCALED_OFFSET 2048u
#define UNSCALED_OFFSET 4096u

typedef struct NtGlyfLoad {
    NtArena *arena;
    const nt_font_instance *inst;
    uint32_t flags;
    uint32_t path[MAX_DEPTH];
    uint32_t remaining;
} NtGlyfLoad;

typedef struct NtComponent {
    uint32_t flags;
    uint32_t glyph;
    uint32_t arg1;
    uint32_t arg2;
    int32_t matrix[4];
} NtComponent;

static bool read_u16(NtReader *reader, uint32_t *out)
{
    const uint8_t *bytes = nt_read_bytes(reader, 2);
    if (bytes) {
        *out = nt_be16(bytes);
    }
    return bytes != NULL;
}

static bool skip_instructions(NtReader *reader)
{
    uint32_t length;
    return read_u16(reader, &length) && nt_read_bytes(reader, length);
}

static bool read_point_flags(NtReader *reader, NtGlyphPoint *points, size_t count)
{
    size_t i = 0;
    while (i < count) {
        const uint8_t *byte = nt_read_bytes(reader, 1);
        if (!byte) {
            return false;
        }
        uint8_t flag = *byte;
        size_t repeat = 1;
        if ((uint32_t)flag & REPEAT) {
            byte = nt_read_bytes(reader, 1);
            if (!byte) {
                return false;
            }
            repeat += *byte;
        }
        if (repeat > count - i) {
            return false;
        }
        while (repeat--) {
            points[i++].flags = flag;
        }
    }
    return true;
}

static bool read_coordinates(NtReader *reader, NtGlyphPoint *points, size_t count, bool y)
{
    int32_t coordinate = 0;
    uint32_t short_flag = y ? Y_SHORT : X_SHORT;
    uint32_t same_flag = y ? Y_SAME : X_SAME;
    for (size_t i = 0; i < count; ++i) {
        uint32_t flags = points[i].flags;
        int32_t delta = 0;
        if (flags & short_flag) {
            const uint8_t *byte = nt_read_bytes(reader, 1);
            if (!byte) {
                return false;
            }
            delta = (flags & same_flag) ? (int32_t)*byte : -(int32_t)*byte;
        } else if (!(flags & same_flag)) {
            uint32_t word;
            if (!read_u16(reader, &word)) {
                return false;
            }
            delta = nt_signed16(word);
        }
        coordinate += delta;
        if (coordinate < INT16_MIN || coordinate > INT16_MAX) {
            return false;
        }
        if (y) {
            points[i].point.y = coordinate * 64;
        } else {
            points[i].point.x = coordinate * 64;
        }
    }
    return true;
}

static nt_status load_simple(NtReader *reader, size_t contours, NtArena *arena, NtGlyfOutline *out)
{
    const uint8_t *ends = nt_read_bytes(reader, contours * 2);
    if (!ends || !skip_instructions(reader)) {
        return NT_ERR_INVALID_FONT;
    }
    if (!contours) {
        return NT_OK;
    }
    size_t points = (size_t)nt_be16(ends + (contours - 1) * 2) + 1;
    if (points > (reader->span.size - reader->cursor) * UINT64_C(256)) {
        return NT_ERR_INVALID_FONT;
    }
    out->ends = nt_arena_push_array(arena, uint32_t, contours);
    out->points = nt_arena_push_array(arena, NtGlyphPoint, points);
    if (!out->points || !out->ends) {
        return nt_arena_last_failure_status(arena);
    }
    out->contour_count = contours;
    out->contour_capacity = contours;
    out->point_count = points;
    out->point_capacity = points;
    for (size_t i = 0; i < contours; ++i) {
        out->ends[i] = nt_be16(ends + i * 2);
        if (i && out->ends[i - 1] >= out->ends[i]) {
            return NT_ERR_INVALID_FONT;
        }
    }
    if (!read_point_flags(reader, out->points, points) ||
        !read_coordinates(reader, out->points, points, false) ||
        !read_coordinates(reader, out->points, points, true)) {
        return NT_ERR_INVALID_FONT;
    }
    out->overlap = ((uint32_t)out->points[0].flags & OVERLAP_SIMPLE) != 0;
    return NT_OK;
}

static bool read_component(NtReader *reader, NtComponent *c)
{
    *c = (NtComponent){.matrix = {16384, 0, 0, 16384}};
    if (!read_u16(reader, &c->flags) || !read_u16(reader, &c->glyph)) {
        return false;
    }
    if (c->flags & ARG_WORDS) {
        if (!read_u16(reader, &c->arg1) || !read_u16(reader, &c->arg2)) {
            return false;
        }
    } else {
        const uint8_t *bytes = nt_read_bytes(reader, 2);
        if (!bytes) {
            return false;
        }
        c->arg1 = bytes[0];
        c->arg2 = bytes[1];
    }
    if ((c->flags & SCALED_OFFSET) && (c->flags & UNSCALED_OFFSET)) {
        return false;
    }
    uint32_t transform = c->flags & (SCALE | XY_SCALE | MATRIX);
    if (transform == SCALE || transform == XY_SCALE) {
        uint32_t word;
        if (!read_u16(reader, &word)) {
            return false;
        }
        c->matrix[0] = nt_signed16(word);
        if (transform == XY_SCALE && !read_u16(reader, &word)) {
            return false;
        }
        c->matrix[3] = nt_signed16(word);
    } else if (transform == MATRIX) {
        for (size_t i = 0; i < 4; ++i) {
            uint32_t word;
            if (!read_u16(reader, &word)) {
                return false;
            }
            c->matrix[i] = nt_signed16(word);
        }
    } else if (transform) {
        return false;
    }
    return true;
}

static bool fit_point(int64_t x, int64_t y, nt_point_26d6 *out)
{
    if (x < INT32_MIN || x > INT32_MAX || y < INT32_MIN || y > INT32_MAX) {
        return false;
    }
    *out = (nt_point_26d6){(int32_t)x, (int32_t)y};
    return true;
}

static int64_t fixed_2d14_round(int64_t value)
{
    return (value + (value < 0 ? -8192 : 8192)) / 16384;
}

static bool transform_point(nt_point_26d6 in, const int32_t *matrix, nt_point_26d6 *out)
{
    int64_t x = (int64_t)in.x * matrix[0] + (int64_t)in.y * matrix[2];
    int64_t y = (int64_t)in.x * matrix[1] + (int64_t)in.y * matrix[3];
    return fit_point(fixed_2d14_round(x), fixed_2d14_round(y), out);
}

static size_t grown_capacity(size_t capacity, size_t needed)
{
    size_t grown = capacity ? capacity * 2 : 8;
    if (grown > MAX_POINTS) {
        grown = MAX_POINTS;
    }
    return grown < needed ? needed : grown;
}

static nt_status reserve_component(NtArena *arena, NtGlyfOutline *parent,
                                   const NtGlyfOutline *child)
{
    if (child->point_count > MAX_POINTS - parent->point_count ||
        child->contour_count > MAX_POINTS - parent->contour_count) {
        return NT_ERR_INVALID_FONT;
    }
    size_t points = parent->point_count + child->point_count;
    size_t contours = parent->contour_count + child->contour_count;
    if (points > parent->point_capacity) {
        size_t capacity = grown_capacity(parent->point_capacity, points);
        NtGlyphPoint *storage = nt_arena_push_array(arena, NtGlyphPoint, capacity);
        if (!storage) {
            return nt_arena_last_failure_status(arena);
        }
        if (parent->point_count) {
            memcpy(storage, parent->points, parent->point_count * sizeof(*storage));
        }
        parent->points = storage;
        parent->point_capacity = capacity;
    }
    if (contours > parent->contour_capacity) {
        size_t capacity = grown_capacity(parent->contour_capacity, contours);
        uint32_t *storage = nt_arena_push_array(arena, uint32_t, capacity);
        if (!storage) {
            return nt_arena_last_failure_status(arena);
        }
        if (parent->contour_count) {
            memcpy(storage, parent->ends, parent->contour_count * sizeof(*storage));
        }
        parent->ends = storage;
        parent->contour_capacity = capacity;
    }
    return NT_OK;
}

static int32_t component_arg(uint32_t value, uint32_t flags)
{
    return flags & ARG_WORDS ? nt_signed16(value)
                             : (value < 128u ? (int32_t)value : (int32_t)value - 256);
}

static bool round_offset(const NtGlyfLoad *load, int32_t value, int32_t *out)
{
    int64_t pixels;
    int64_t denominator = (int64_t)load->inst->face->metrics.units_per_em * 4194304;
    int32_t size = load->inst->size_px_16d16;
    int64_t rounded;
    if (!nt_mul_div_i64(value, size, denominator, &pixels) ||
        !nt_mul_div_i64(pixels, denominator, size, &rounded) || rounded < INT32_MIN ||
        rounded > INT32_MAX) {
        return false;
    }
    *out = (int32_t)rounded;
    return true;
}

static nt_status append_component(const NtGlyfLoad *load, NtGlyfOutline *parent,
                                  const NtGlyfOutline *child, const NtComponent *component,
                                  nt_point_26d6 variation)
{
    nt_point_26d6 translation;
    if (component->flags & ARG_XY) {
        translation.x = component_arg(component->arg1, component->flags) * 64;
        translation.y = component_arg(component->arg2, component->flags) * 64;
        if ((component->flags & SCALED_OFFSET) &&
            !transform_point(translation, component->matrix, &translation)) {
            return NT_ERR_OVERFLOW;
        }
        if (!fit_point((int64_t)translation.x + variation.x, (int64_t)translation.y + variation.y,
                       &translation)) {
            return NT_ERR_OVERFLOW;
        }
        bool grid_fit = (load->flags & NT_OUTLINE_FLAG_GRID_FIT_COMPOSITES) != 0 &&
                        (load->flags & NT_OUTLINE_FLAG_UNSCALED) == 0;
        if (grid_fit && (component->flags & ROUND_XY) &&
            (!round_offset(load, translation.x, &translation.x) ||
             !round_offset(load, translation.y, &translation.y))) {
            return NT_ERR_OVERFLOW;
        }
    } else {
        if (component->arg1 >= parent->point_count || component->arg2 >= child->point_count) {
            return NT_ERR_INVALID_FONT;
        }
        nt_point_26d6 anchor = parent->points[component->arg1].point;
        nt_point_26d6 mapped;
        if (!transform_point(child->points[component->arg2].point, component->matrix, &mapped) ||
            !fit_point((int64_t)anchor.x - mapped.x, (int64_t)anchor.y - mapped.y, &translation)) {
            return NT_ERR_OVERFLOW;
        }
    }
    nt_status status = reserve_component(load->arena, parent, child);
    if (status != NT_OK) {
        return status;
    }
    if ((child->point_count && !parent->points) || (child->contour_count && !parent->ends)) {
        return NT_ERR_INVALID_FONT;
    }
    for (size_t i = 0; i < child->point_count; ++i) {
        NtGlyphPoint point = child->points[i];
        if (!transform_point(point.point, component->matrix, &point.point) ||
            !fit_point((int64_t)point.point.x + translation.x,
                       (int64_t)point.point.y + translation.y, &point.point)) {
            return NT_ERR_OVERFLOW;
        }
        parent->points[parent->point_count + i] = point;
    }
    for (size_t i = 0; i < child->contour_count; ++i) {
        parent->ends[parent->contour_count + i] = (uint32_t)parent->point_count + child->ends[i];
    }
    parent->point_count += child->point_count;
    parent->contour_count += child->contour_count;
    parent->overlap =
        parent->overlap || child->overlap || (component->flags & OVERLAP_COMPOUND) != 0;
    if (component->flags & MY_METRICS) {
        parent->metric_glyph = child->metric_glyph;
        if (!parent->varied && child->varied) {
            for (size_t i = 0; i < 4; ++i) {
                parent->phantom[i] = child->phantom[i];
            }
            parent->varied = true;
        }
    }
    return NT_OK;
}

static nt_status apply_glyph_variation(const NtGlyfLoad *load, uint32_t glyph,
                                       nt_font_table_view glyf, const NtReader *composite,
                                       NtGlyfOutline *outline, NtGlyphPoint **component_deltas)
{
    nt_font_table_view data;
    nt_font_table_view shared;
    nt_status status = nt_gvar_data(load->inst, glyph, &data, &shared);
    if (status != NT_OK || !data.size)
        return status;
    NtFontGlyphMetrics metrics;
    status = nt_font_base_glyph_metrics(load->inst, glyph, &metrics);
    if (status != NT_OK)
        return status;
    int32_t x = glyf.size ? nt_signed16(nt_be16(glyf.data + 2)) : 0;
    x -= metrics.left_bearing;
    outline->phantom[0].x = x * 64;
    outline->phantom[1].x = (x + metrics.horizontal_advance) * 64;
    outline->phantom[2].y = metrics.vertical_origin * 64;
    outline->phantom[3].y = (metrics.vertical_origin - metrics.vertical_advance) * 64;
    outline->varied = true;
    if (!composite) {
        return nt_gvar_apply(load->inst, load->arena, data, shared, outline->points,
                             outline->point_count, outline->ends, outline->contour_count,
                             outline->phantom);
    }
    NtReader scan = *composite;
    size_t count = 0;
    NtComponent component;
    do {
        if (count >= MAX_POINTS || !read_component(&scan, &component))
            return NT_ERR_INVALID_FONT;
        ++count;
    } while (component.flags & MORE_COMPONENTS);
    *component_deltas = nt_arena_push_array_zero(load->arena, NtGlyphPoint, count);
    if (!*component_deltas)
        return nt_arena_last_failure_status(load->arena);
    return nt_gvar_apply(load->inst, load->arena, data, shared, *component_deltas, count, NULL, 0,
                         outline->phantom);
}

static nt_status load_outline(NtGlyfLoad *load, uint32_t glyph, size_t depth, NtGlyfOutline *out)
{
    if (depth >= MAX_DEPTH || !load->remaining) {
        return NT_ERR_INVALID_FONT;
    }
    --load->remaining;
    for (size_t i = 0; i < depth; ++i) {
        if (load->path[i] == glyph) {
            return NT_ERR_INVALID_FONT;
        }
    }
    load->path[depth] = glyph;
    *out = (NtGlyfOutline){.metric_glyph = glyph};
    nt_font_table_view table;
    nt_status status = nt_font_glyf(load->inst->face, glyph, &table);
    if (status != NT_OK) {
        return status;
    }
    if (!table.size) {
        return apply_glyph_variation(load, glyph, table, NULL, out, NULL);
    }
    NtReader reader = {table, 10};
    int32_t contours = nt_signed16(nt_be16(table.data));
    if (contours >= 0) {
        status = load_simple(&reader, (size_t)contours, load->arena, out);
        return status == NT_OK ? apply_glyph_variation(load, glyph, table, NULL, out, NULL)
                               : status;
    }
    if (contours != -1) {
        return NT_ERR_INVALID_FONT;
    }
    NtComponent component;
    bool instructions = false;
    NtGlyphPoint *deltas = NULL;
    status = apply_glyph_variation(load, glyph, table, &reader, out, &deltas);
    if (status != NT_OK)
        return status;
    size_t component_index = 0;
    do {
        if (!read_component(&reader, &component) ||
            component.glyph >= load->inst->face->metrics.glyph_count) {
            return NT_ERR_INVALID_FONT;
        }
        NtGlyfOutline child;
        status = load_outline(load, component.glyph, depth + 1, &child);
        if (status == NT_OK) {
            nt_point_26d6 delta = deltas ? deltas[component_index].point : (nt_point_26d6){0};
            status = append_component(load, out, &child, &component, delta);
        }
        ++component_index;
        if (status != NT_OK) {
            return status;
        }
        instructions = instructions || (component.flags & INSTRUCTIONS) != 0;
    } while (component.flags & MORE_COMPONENTS);
    return instructions && !skip_instructions(&reader) ? NT_ERR_INVALID_FONT : NT_OK;
}

nt_status nt_glyf_load(const nt_font_instance *inst, uint32_t glyph, uint32_t flags, NtArena *arena,
                       NtGlyfOutline *out)
{
    NtGlyfLoad load = {.arena = arena, .inst = inst, .flags = flags, .remaining = MAX_POINTS};
    return load_outline(&load, glyph, 0, out);
}
