#include "font/nt_woff2.h"

#include <string.h>

#define MAX_GLYPH_POINTS 65536u

typedef struct NtW2GlyfStreams {
    NtReader contours;
    NtReader points;
    NtReader flags;
    NtReader triplets;
    NtReader composites;
    NtReader bounds;
    NtReader instructions;
    const uint8_t *bbox_map;
    const uint8_t *overlap_map;
    uint32_t count;
    uint16_t format;
} NtW2GlyfStreams;

typedef struct NtW2Point {
    int32_t dx;
    int32_t dy;
    uint8_t flags;
} NtW2Point;

typedef struct NtW2Box {
    int32_t xmin;
    int32_t ymin;
    int32_t xmax;
    int32_t ymax;
} NtW2Box;

static bool glyph_streams(nt_font_table_view transformed, NtW2GlyfStreams *out)
{
    if (transformed.size < 36 || nt_be16(transformed.data) != 0 ||
        nt_be16(transformed.data + 2) > 1 || nt_be16(transformed.data + 6) > 1)
        return false;
    *out = (NtW2GlyfStreams){.count = nt_be16(transformed.data + 4),
                             .format = (uint16_t)nt_be16(transformed.data + 6)};
    NtReader reader = {transformed, 36};
    NtReader *streams[] = {&out->contours,   &out->points, &out->flags,       &out->triplets,
                           &out->composites, &out->bounds, &out->instructions};
    for (size_t i = 0; i < 7; ++i) {
        size_t length = nt_be32(transformed.data + 8 + i * 4);
        const uint8_t *bytes = nt_read_bytes(&reader, length);
        if (!bytes)
            return false;
        streams[i]->span = (nt_font_table_view){bytes, length};
    }
    out->bbox_map = nt_read_bytes(&out->bounds, (((size_t)out->count + 31u) / 32u) * 4u);
    if (nt_be16(transformed.data + 2)) {
        out->overlap_map = nt_read_bytes(&reader, (out->count + 7u) / 8u);
        if (!out->overlap_map)
            return false;
    }
    return out->bbox_map && reader.cursor == reader.span.size && out->count &&
           out->contours.span.size == 2u * (size_t)out->count;
}

static bool bitmap_bit(const uint8_t *bitmap, uint32_t index)
{
    return bitmap && (((uint32_t)bitmap[index / 8u] << (index % 8u)) & 128u) != 0;
}

static bool decode_triplet(NtReader *reader, uint32_t index, int32_t *dx, int32_t *dy)
{
    size_t width = index < 84 ? 1 : (index < 120 ? 2 : (index < 124 ? 3 : 4));
    const uint8_t *p = nt_read_bytes(reader, width);
    if (!p)
        return false;
    uint32_t x = 0;
    uint32_t y = 0;
    uint32_t sign = index;
    if (index < 10) {
        y = ((index & 14u) << 7u) | p[0];
        sign = index << 1u;
    } else if (index < 20) {
        x = (((index - 10u) & 14u) << 7u) | p[0];
    } else if (index < 84) {
        uint32_t group = index - 20u;
        x = 1u + (group & 48u) + ((uint32_t)p[0] >> 4u);
        y = 1u + ((group & 12u) << 2u) + ((uint32_t)p[0] & 15u);
    } else if (index < 120) {
        uint32_t group = index - 84u;
        x = 1u + (group / 12u) * 256u + p[0];
        y = 1u + ((group % 12u) >> 2u) * 256u + p[1];
    } else if (index < 124) {
        x = ((uint32_t)p[0] << 4u) | ((uint32_t)p[1] >> 4u);
        y = (((uint32_t)p[1] & 15u) << 8u) | p[2];
    } else {
        x = nt_be16(p);
        y = nt_be16(p + 2);
    }
    *dx = sign & 1u ? (int32_t)x : -(int32_t)x;
    *dy = sign & 2u ? (int32_t)y : -(int32_t)y;
    return *dx >= INT16_MIN && *dx <= INT16_MAX && *dy >= INT16_MIN && *dy <= INT16_MAX;
}

static unsigned axis_flag(int32_t delta, unsigned short_flag, unsigned same_flag)
{
    if (!delta)
        return same_flag;
    if (delta >= -255 && delta <= 255)
        return short_flag | (delta > 0 ? same_flag : 0u);
    return 0;
}

static bool decode_points(NtW2GlyfStreams *streams, size_t count, bool overlap, NtW2Point *points,
                          NtW2Box *box)
{
    const uint8_t *flags = nt_read_bytes(&streams->flags, count);
    if (!flags)
        return false;
    int32_t x = 0;
    int32_t y = 0;
    for (size_t i = 0; i < count; ++i) {
        uint32_t flag = flags[i];
        int32_t dx;
        int32_t dy;
        if (!decode_triplet(&streams->triplets, flag & 127u, &dx, &dy))
            return false;
        x += dx;
        y += dy;
        if (x < INT16_MIN || x > INT16_MAX || y < INT16_MIN || y > INT16_MAX)
            return false;
        if (!i)
            *box = (NtW2Box){x, y, x, y};
        if (x < box->xmin)
            box->xmin = x;
        if (x > box->xmax)
            box->xmax = x;
        if (y < box->ymin)
            box->ymin = y;
        if (y > box->ymax)
            box->ymax = y;
        unsigned tt = (flag & 128u) ? 0 : 1;
        tt |= axis_flag(dx, 2, 16) | axis_flag(dy, 4, 32);
        if (!i && overlap)
            tt |= 64u;
        points[i] = (NtW2Point){dx, dy, (uint8_t)tt};
    }
    return true;
}

static size_t emit_flags(uint8_t *out, const NtW2Point *points, size_t count)
{
    size_t cursor = 0;
    for (size_t i = 0; i < count;) {
        uint8_t flag = points[i].flags;
        size_t repeat = 1;
        while (repeat < 256 && i + repeat < count && points[i + repeat].flags == flag)
            ++repeat;
        if (out) {
            out[cursor] = repeat > 1 ? (uint8_t)((uint32_t)flag | 8u) : flag;
            if (repeat > 1)
                out[cursor + 1] = (uint8_t)(repeat - 1);
        }
        cursor += repeat > 1 ? 2 : 1;
        i += repeat;
    }
    return cursor;
}

static size_t emit_axis(uint8_t *out, const NtW2Point *points, size_t count, bool y)
{
    size_t cursor = 0;
    unsigned short_mask = y ? 4 : 2;
    for (size_t i = 0; i < count; ++i) {
        int32_t value = y ? points[i].dy : points[i].dx;
        if (!value)
            continue;
        if ((uint32_t)points[i].flags & short_mask) {
            if (out)
                out[cursor] = (uint8_t)(value < 0 ? -value : value);
            ++cursor;
        } else {
            if (out)
                nt_put_be16(out + cursor, (uint32_t)value);
            cursor += 2;
        }
    }
    return cursor;
}

static void write_box(uint8_t *out, uint32_t contours, NtW2Box box, const uint8_t *explicit_box)
{
    nt_put_be16(out, contours);
    if (explicit_box) {
        memcpy(out + 2, explicit_box, 8);
    } else {
        nt_put_be16(out + 2, (uint32_t)box.xmin);
        nt_put_be16(out + 4, (uint32_t)box.ymin);
        nt_put_be16(out + 6, (uint32_t)box.xmax);
        nt_put_be16(out + 8, (uint32_t)box.ymax);
    }
}

static nt_status simple_glyph(NtW2GlyfStreams *streams, NtArena *arena, uint32_t glyph,
                              uint32_t contours, const uint8_t *bbox, uint8_t *out, size_t capacity,
                              size_t *written)
{
    size_t count = 0;
    for (size_t i = 0; i < contours; ++i) {
        uint32_t next;
        if (!nt_read_255u16(&streams->points, &next) || !next || next > MAX_GLYPH_POINTS - count)
            return NT_ERR_INVALID_FONT;
        count += next;
        if (out) {
            if (capacity < 12u + 2u * i)
                return NT_ERR_INVALID_FONT;
            nt_put_be16(out + 10 + 2u * i, (uint32_t)(count - 1));
        }
    }
    if (!nt_span_fits(streams->flags.span, streams->flags.cursor, count))
        return NT_ERR_INVALID_FONT;
    NtArenaTemp temp = nt_arena_temp_begin(arena);
    NtW2Point *points = nt_arena_push_array(arena, NtW2Point, count);
    if (!points)
        return nt_arena_last_failure_status(arena);
    NtW2Box box;
    uint32_t instructions;
    const uint8_t *bytes = NULL;
    nt_status status = NT_OK;
    if (!decode_points(streams, count, bitmap_bit(streams->overlap_map, glyph), points, &box) ||
        !nt_read_255u16(&streams->triplets, &instructions)) {
        status = NT_ERR_INVALID_FONT;
    } else {
        bytes = nt_read_bytes(&streams->instructions, instructions);
    }
    if (!bytes) {
        status = NT_ERR_INVALID_FONT;
    } else {
        size_t contour_bytes = 2u * (size_t)contours;
        size_t fixed = 12u + contour_bytes + instructions;
        size_t flag_size = emit_flags(NULL, points, count);
        size_t x_size = emit_axis(NULL, points, count, false);
        size_t y_size = emit_axis(NULL, points, count, true);
        *written = fixed + flag_size + x_size + y_size;
        if (out) {
            if (*written > capacity) {
                status = NT_ERR_INVALID_FONT;
            } else {
                write_box(out, contours, box, bbox);
                nt_put_be16(out + 10 + contour_bytes, instructions);
                memcpy(out + 12 + contour_bytes, bytes, instructions);
                (void)emit_flags(out + fixed, points, count);
                (void)emit_axis(out + fixed + flag_size, points, count, false);
                (void)emit_axis(out + fixed + flag_size + x_size, points, count, true);
            }
        }
    }
    nt_arena_temp_end(temp);
    return status;
}

static nt_status composite_glyph(NtW2GlyfStreams *streams, const uint8_t *bbox, uint8_t *out,
                                 size_t capacity, size_t *written)
{
    if (!bbox)
        return NT_ERR_INVALID_FONT;
    size_t begin = streams->composites.cursor;
    bool has_instructions = false;
    uint32_t flags;
    do {
        const uint8_t *head = nt_read_bytes(&streams->composites, 4);
        if (!head || nt_be16(head + 2) >= streams->count)
            return NT_ERR_INVALID_FONT;
        flags = nt_be16(head);
        uint32_t matrix = flags & (8u | 64u | 128u);
        size_t size = flags & 1u ? 4 : 2;
        if (matrix == 8)
            size += 2;
        else if (matrix == 64)
            size += 4;
        else if (matrix == 128)
            size += 8;
        else if (matrix)
            return NT_ERR_INVALID_FONT;
        if (!nt_read_bytes(&streams->composites, size))
            return NT_ERR_INVALID_FONT;
        has_instructions = has_instructions || (flags & 256u) != 0;
    } while (flags & 32u);
    uint32_t instruction_count = 0;
    const uint8_t *instructions = NULL;
    if (has_instructions) {
        if (!nt_read_255u16(&streams->triplets, &instruction_count))
            return NT_ERR_INVALID_FONT;
        instructions = nt_read_bytes(&streams->instructions, instruction_count);
        if (!instructions)
            return NT_ERR_INVALID_FONT;
    }
    size_t components = streams->composites.cursor - begin;
    if (components > SIZE_MAX - 12u - instruction_count)
        return NT_ERR_OVERFLOW;
    *written = 10 + components + (has_instructions ? 2u + instruction_count : 0u);
    if (out) {
        if (*written > capacity)
            return NT_ERR_INVALID_FONT;
        write_box(out, 0xFFFFu, (NtW2Box){0}, bbox);
        memcpy(out + 10, streams->composites.span.data + begin, components);
        if (has_instructions) {
            nt_put_be16(out + 10 + components, instruction_count);
            memcpy(out + 12 + components, instructions, instruction_count);
        }
    }
    return NT_OK;
}

static nt_status glyph_pass(NtArena *arena, NtW2GlyfStreams streams, uint8_t *glyf, size_t cap,
                            uint8_t *loca, size_t *size_out)
{
    size_t offset = 0;
    for (uint32_t i = 0; i < streams.count; ++i) {
        uint32_t contours = nt_be16(streams.contours.span.data + 2u * (size_t)i);
        bool has_box = bitmap_bit(streams.bbox_map, i);
        const uint8_t *bbox = has_box ? nt_read_bytes(&streams.bounds, 8) : NULL;
        if ((has_box && !bbox) || (!contours && has_box))
            return NT_ERR_INVALID_FONT;
        if (loca) {
            if (streams.format)
                nt_put_be32(loca + 4u * (size_t)i, (uint32_t)offset);
            else
                nt_put_be16(loca + 2u * (size_t)i, (uint32_t)(offset / 2));
        }
        if (!contours)
            continue;
        uint8_t *out = glyf ? glyf + offset : NULL;
        size_t size = 0;
        nt_status status;
        if (contours < 0x8000u) {
            status = simple_glyph(&streams, arena, i, contours, bbox, out, glyf ? cap - offset : 0,
                                  &size);
        } else if (contours == 0xFFFFu) {
            status = composite_glyph(&streams, bbox, out, glyf ? cap - offset : 0, &size);
        } else {
            return NT_ERR_INVALID_FONT;
        }
        if (status != NT_OK)
            return status;
        if (size > UINT32_MAX - 1u - offset)
            return NT_ERR_OVERFLOW;
        if (!streams.format && size % 2) {
            if (out && size >= cap - offset)
                return NT_ERR_INVALID_FONT;
            if (out)
                out[size] = 0;
            ++size;
        }
        offset += size;
        if (!streams.format && offset / 2 > UINT16_MAX)
            return NT_ERR_INVALID_FONT;
    }
    if (streams.points.cursor != streams.points.span.size ||
        streams.flags.cursor != streams.flags.span.size ||
        streams.triplets.cursor != streams.triplets.span.size ||
        streams.composites.cursor != streams.composites.span.size ||
        streams.instructions.cursor != streams.instructions.span.size ||
        streams.bounds.cursor != streams.bounds.span.size)
        return NT_ERR_INVALID_FONT;
    if (loca) {
        if (streams.format)
            nt_put_be32(loca + 4u * (size_t)streams.count, (uint32_t)offset);
        else
            nt_put_be16(loca + 2u * (size_t)streams.count, (uint32_t)(offset / 2));
    }
    *size_out = offset;
    return NT_OK;
}

nt_status nt_woff2_glyf(NtArena *arena, nt_font_table_view transformed, size_t loca_length,
                        nt_font_table_view *glyf, nt_font_table_view *loca, uint16_t *format)
{
    NtW2GlyfStreams streams;
    if (!glyph_streams(transformed, &streams) ||
        ((size_t)streams.count + 1) * (streams.format ? 4u : 2u) != loca_length) {
        return NT_ERR_INVALID_FONT;
    }
    size_t size;
    nt_status status = glyph_pass(arena, streams, NULL, 0, NULL, &size);
    if (status != NT_OK)
        return status;
    uint8_t *glyphs = nt_arena_alloc(arena, size ? size : 1, _Alignof(uint32_t));
    uint8_t *locations = nt_arena_alloc(arena, loca_length, _Alignof(uint32_t));
    if (!glyphs || !locations)
        return nt_arena_last_failure_status(arena);
    status = glyph_pass(arena, streams, glyphs, size, locations, &size);
    if (status == NT_OK) {
        *glyf = (nt_font_table_view){glyphs, size};
        *loca = (nt_font_table_view){locations, loca_length};
        *format = streams.format;
    }
    return status;
}
