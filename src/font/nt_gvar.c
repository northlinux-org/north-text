#include "font/nt_gvar.h"

#include "base/nt_fixed.h"

#include <string.h>

typedef struct NtDeltaPoint {
    int64_t x;
    int64_t y;
} NtDeltaPoint;

nt_status nt_gvar_data(const nt_font_instance *inst, uint32_t glyph, nt_font_table_view *data,
                       nt_font_table_view *shared)
{
    *data = (nt_font_table_view){0};
    *shared = (nt_font_table_view){0};
    nt_font_table_view table = nt_font_table(inst->face, NT_TAG('g', 'v', 'a', 'r'));
    if (!table.data)
        return NT_OK;
    if (table.size < 20 || nt_be32(table.data) != 0x10000u ||
        nt_be16(table.data + 4) != inst->axis_count)
        return NT_ERR_INVALID_FONT;
    uint32_t glyphs = nt_be16(table.data + 12);
    bool wide = (nt_be16(table.data + 14) & 1u) != 0;
    size_t width = wide ? 4 : 2;
    if (glyph >= glyphs || (size_t)glyphs + 1 > (table.size - 20) / width) {
        return NT_ERR_INVALID_FONT;
    }
    size_t tuple_size = inst->axis_count * 2u;
    size_t tuple_count = nt_be16(table.data + 6);
    if (tuple_size && tuple_count > SIZE_MAX / tuple_size)
        return NT_ERR_OVERFLOW;
    *shared = nt_span_slice(table, nt_be32(table.data + 8), tuple_count * tuple_size);
    if (tuple_count && !shared->data)
        return NT_ERR_INVALID_FONT;
    const uint8_t *offsets = table.data + 20 + (size_t)glyph * width;
    size_t start = wide ? nt_be32(offsets) : nt_be16(offsets) * 2u;
    size_t end = wide ? nt_be32(offsets + width) : nt_be16(offsets + width) * 2u;
    nt_font_table_view all = nt_span_tail(table, nt_be32(table.data + 16));
    if (end < start || !all.data || !nt_span_fits(all, start, end - start)) {
        return NT_ERR_INVALID_FONT;
    }
    *data = nt_span_slice(all, start, end - start);
    return NT_OK;
}

static bool packed_points(NtReader *reader, uint32_t *indices, size_t limit, size_t *count,
                          bool *all)
{
    const uint8_t *first = nt_read_bytes(reader, 1);
    if (!first)
        return false;
    uint32_t length = *first;
    if (!length) {
        *all = true;
        *count = limit;
        return true;
    }
    if (length & 128u) {
        const uint8_t *low = nt_read_bytes(reader, 1);
        if (!low)
            return false;
        length = ((length & 127u) << 8u) | *low;
    }
    if (!length || length > limit)
        return false;
    *all = false;
    *count = length;
    uint32_t point = 0;
    size_t written = 0;
    while (written < length) {
        const uint8_t *control = nt_read_bytes(reader, 1);
        if (!control)
            return false;
        uint32_t command = *control;
        size_t repeat = (command & 127u) + 1u;
        size_t width = command & 128u ? 2 : 1;
        const uint8_t *steps = nt_read_bytes(reader, repeat * width);
        if (!steps || repeat > length - written)
            return false;
        for (size_t i = 0; i < repeat; ++i) {
            uint32_t step = width == 2 ? nt_be16(steps + i * width) : steps[i];
            if ((!step && written) || step >= limit - point)
                return false;
            point += step;
            indices[written++] = point;
        }
    }
    return true;
}

static bool packed_deltas(NtReader *reader, const uint32_t *indices, size_t count,
                          nt_point_26d6 *deltas, bool y)
{
    size_t written = 0;
    while (written < count) {
        const uint8_t *control = nt_read_bytes(reader, 1);
        if (!control)
            return false;
        uint32_t flags = *control;
        size_t repeat = (flags & 63u) + 1u;
        size_t width = flags & 128u ? 0 : (flags & 64u ? 2 : 1);
        const uint8_t *values = nt_read_bytes(reader, width * repeat);
        if (!values || repeat > count - written)
            return false;
        for (size_t i = 0; i < repeat; ++i) {
            size_t position = indices ? indices[written] : written;
            int32_t value = 0;
            if (width == 2) {
                value = nt_signed16(nt_be16(values + 2 * i));
            } else if (width == 1) {
                value = values[i] < 128u ? values[i] : (int32_t)values[i] - 256;
            }
            if (y) {
                deltas[position].y = value * 64;
            } else {
                deltas[position].x = value * 64;
            }
            ++written;
        }
    }
    return true;
}

static int32_t tuple_scalar(const nt_font_instance *inst, const uint8_t *peak, const uint8_t *start,
                            const uint8_t *end)
{
    int64_t scalar = 65536;
    for (size_t i = 0; i < inst->axis_count; ++i) {
        int32_t p = nt_signed16(nt_be16(peak + i * 2));
        int32_t value = inst->coords[i];
        if (!p || p == value)
            continue;
        int32_t a = start ? nt_signed16(nt_be16(start + i * 2)) : (p < 0 ? p : 0);
        int32_t b = end ? nt_signed16(nt_be16(end + i * 2)) : (p > 0 ? p : 0);
        if (a > p || p > b || (a < 0 && b > 0))
            continue;
        if (value <= a || value >= b)
            return 0;
        int32_t numerator = value < p ? value - a : b - value;
        int32_t denominator = value < p ? p - a : b - p;
        scalar = (scalar * numerator + denominator / 2) / denominator;
    }
    return (int32_t)scalar;
}

static int32_t interpolate(int32_t coord, int32_t a, int32_t b, int32_t da, int32_t db)
{
    if (a == b)
        return da == db ? da : 0;
    if (a > b)
        return interpolate(coord, b, a, db, da);
    if (coord <= a)
        return da;
    if (coord >= b)
        return db;
    int64_t delta = 0;
    bool ok = nt_mul_div_i64((int64_t)coord - a, (int64_t)db - da, (int64_t)b - a, &delta);
    return ok ? (int32_t)((int64_t)da + delta) : da;
}

static void interpolate_contour(const NtGlyphPoint *points, nt_point_26d6 *deltas,
                                const bool *touched, size_t first, size_t end)
{
    size_t anchor = first;
    while (anchor < end && !touched[anchor])
        ++anchor;
    if (anchor == end)
        return;
    size_t prev = anchor;
    size_t next = anchor;
    do {
        do {
            next = next + 1 < end ? next + 1 : first;
        } while (!touched[next]);
        size_t i = prev;
        for (;;) {
            i = i + 1 < end ? i + 1 : first;
            if (i == next)
                break;
            if (prev == next) {
                deltas[i] = deltas[prev];
            } else {
                deltas[i].x = interpolate(points[i].point.x, points[prev].point.x,
                                          points[next].point.x, deltas[prev].x, deltas[next].x);
                deltas[i].y = interpolate(points[i].point.y, points[prev].point.y,
                                          points[next].point.y, deltas[prev].y, deltas[next].y);
            }
        }
        prev = next;
    } while (next != anchor);
}

typedef struct NtTupleState {
    NtReader headers;
    NtReader payload;
    uint32_t *shared_indices;
    uint32_t *indices;
    nt_point_26d6 *deltas;
    NtDeltaPoint *sum;
    bool *touched;
    size_t point_count;
    size_t shared_count;
    bool shared_all;
} NtTupleState;

static nt_status add_tuple(const nt_font_instance *inst, NtTupleState *state,
                           nt_font_table_view shared, const NtGlyphPoint *points,
                           const uint32_t *ends, size_t contours, bool horizontal_only)
{
    const uint8_t *record = nt_read_bytes(&state->headers, 4);
    if (!record)
        return NT_ERR_INVALID_FONT;
    size_t size = nt_be16(record);
    uint32_t flags = nt_be16(record + 2);
    size_t axes_bytes = inst->axis_count * 2;
    const uint8_t *peak;
    if (flags & 0x8000u) {
        peak = nt_read_bytes(&state->headers, axes_bytes);
    } else {
        size_t index = flags & 0x0FFFu;
        peak = nt_span_slice(shared, index * axes_bytes, axes_bytes).data;
    }
    const uint8_t *start = NULL;
    const uint8_t *end = NULL;
    if (flags & 0x4000u) {
        start = nt_read_bytes(&state->headers, axes_bytes);
        end = nt_read_bytes(&state->headers, axes_bytes);
        if (!start || !end)
            return NT_ERR_INVALID_FONT;
    }
    const uint8_t *bytes = nt_read_bytes(&state->payload, size);
    if (!peak || !bytes)
        return NT_ERR_INVALID_FONT;
    int32_t scalar = tuple_scalar(inst, peak, start, end);
    if (!scalar)
        return NT_OK;
    NtReader data = {{bytes, size}, 0};
    bool all = state->shared_all;
    size_t count = state->shared_count;
    const uint32_t *indices = state->shared_indices;
    if (flags & 0x2000u) {
        if (!packed_points(&data, state->indices, state->point_count, &count, &all)) {
            return NT_ERR_INVALID_FONT;
        }
        indices = state->indices;
    }
    if (all)
        indices = NULL;
    memset(state->deltas, 0, state->point_count * sizeof(*state->deltas));
    if (!packed_deltas(&data, indices, count, state->deltas, false) ||
        (!horizontal_only && !packed_deltas(&data, indices, count, state->deltas, true)) ||
        data.cursor != data.span.size) {
        return NT_ERR_INVALID_FONT;
    }
    if (!all && contours) {
        memset(state->touched, 0, state->point_count * sizeof(*state->touched));
        for (size_t i = 0; i < count; ++i)
            state->touched[indices[i]] = true;
        size_t first = 0;
        for (size_t i = 0; i < contours; ++i) {
            size_t limit = (size_t)ends[i] + 1;
            interpolate_contour(points, state->deltas, state->touched, first, limit);
            first = limit;
        }
    }
    for (size_t i = 0; i < state->point_count; ++i) {
        state->sum[i].x += (int64_t)state->deltas[i].x * scalar;
        state->sum[i].y += (int64_t)state->deltas[i].y * scalar;
    }
    return NT_OK;
}

static nt_status init_tuple_state(NtArena *arena, nt_font_table_view data, size_t header,
                                  size_t total, bool interpolate_points, NtTupleState *state,
                                  uint32_t *flags)
{
    if (!nt_span_fits(data, header, 4))
        return NT_ERR_INVALID_FONT;
    *flags = nt_be16(data.data + header);
    size_t payload = nt_be16(data.data + header + 2);
    if (payload < header + 4 || payload > data.size)
        return NT_ERR_INVALID_FONT;
    if (total > SIZE_MAX / sizeof(NtDeltaPoint) || total > UINT32_MAX)
        return NT_ERR_OVERFLOW;
    *state = (NtTupleState){
        .headers = {nt_span_slice(data, 0, payload), header + 4},
        .payload = {nt_span_tail(data, payload), 0},
        .shared_indices = nt_arena_push_array(arena, uint32_t, total),
        .indices = nt_arena_push_array(arena, uint32_t, total),
        .deltas = nt_arena_push_array(arena, nt_point_26d6, total),
        .sum = nt_arena_push_array_zero(arena, NtDeltaPoint, total),
        .touched = interpolate_points ? nt_arena_push_array(arena, bool, total) : NULL,
        .point_count = total,
        .shared_count = total,
        .shared_all = true,
    };
    if (!state->shared_indices || !state->indices || !state->deltas || !state->sum ||
        (interpolate_points && !state->touched))
        return nt_arena_last_failure_status(arena);
    return (*flags & 0x8000u) && !packed_points(&state->payload, state->shared_indices, total,
                                                &state->shared_count, &state->shared_all)
               ? NT_ERR_INVALID_FONT
               : NT_OK;
}

static int64_t round_delta(int64_t value) { return (value + (value < 0 ? -32768 : 32768)) / 65536; }

nt_status nt_gvar_apply(const nt_font_instance *inst, NtArena *arena, nt_font_table_view data,
                        nt_font_table_view shared, NtGlyphPoint *points, size_t count,
                        const uint32_t *ends, size_t contours, nt_point_26d6 phantom[4])
{
    size_t total = count + 4;
    NtArenaTemp temp = nt_arena_temp_begin(arena);
    NtTupleState state;
    uint32_t flags = 0;
    nt_status status = init_tuple_state(arena, data, 0, total, contours != 0, &state, &flags);
    for (uint32_t i = 0; status == NT_OK && i < (flags & 0x0FFFu); ++i) {
        status = add_tuple(inst, &state, shared, points, ends, contours, false);
    }
    for (size_t i = 0; status == NT_OK && i < total; ++i) {
        nt_point_26d6 *point = i < count ? &points[i].point : &phantom[i - count];
        int64_t x = point->x + round_delta(state.sum[i].x);
        int64_t y = point->y + round_delta(state.sum[i].y);
        if (x < INT32_MIN || x > INT32_MAX || y < INT32_MIN || y > INT32_MAX) {
            status = NT_ERR_OVERFLOW;
        } else {
            *point = (nt_point_26d6){(int32_t)x, (int32_t)y};
        }
    }
    nt_arena_temp_end(temp);
    return status;
}

nt_status nt_font_control_values(const nt_font_instance *inst, NtArena *arena, int32_t *out,
                                 size_t cap, size_t *out_count)
{
    if (!inst || !out_count || (out && !arena))
        return NT_ERR_INVALID_ARGUMENT;
    nt_font_table_view cvt = nt_font_table(inst->face, NT_TAG('c', 'v', 't', ' '));
    *out_count = cvt.size / 2;
    if (cvt.size % 2)
        return NT_ERR_INVALID_FONT;
    if (!out || !*out_count)
        return NT_OK;
    if (*out_count > cap)
        return NT_ERR_BUFFER_TOO_SMALL;
    nt_font_table_view cvar = nt_font_table(inst->face, NT_TAG('c', 'v', 'a', 'r'));
    if (!cvar.data) {
        for (size_t i = 0; i < *out_count; ++i)
            out[i] = nt_signed16(nt_be16(cvt.data + i * 2)) * 64;
        return NT_OK;
    }
    if (cvar.size < 8 || nt_be32(cvar.data) != 0x10000u)
        return NT_ERR_INVALID_FONT;
    NtArenaTemp temp = nt_arena_temp_begin(arena);
    NtTupleState state;
    uint32_t flags = 0;
    nt_status status = init_tuple_state(arena, cvar, 4, *out_count, false, &state, &flags);
    for (uint32_t i = 0; status == NT_OK && i < (flags & 0x0FFFu); ++i) {
        status = add_tuple(inst, &state, (nt_font_table_view){0}, NULL, NULL, 0, true);
    }
    for (size_t i = 0; status == NT_OK && i < *out_count; ++i) {
        int64_t value =
            (int64_t)nt_signed16(nt_be16(cvt.data + i * 2)) * 64 + round_delta(state.sum[i].x);
        if (value < INT32_MIN || value > INT32_MAX)
            status = NT_ERR_OVERFLOW;
        else
            out[i] = (int32_t)value;
    }
    nt_arena_temp_end(temp);
    return status;
}
