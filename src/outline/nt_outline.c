#include "base/nt_context_internal.h"
#include "base/nt_fixed.h"
#include "outline/nt_outline_internal.h"

static size_t verb_points(nt_path_verb verb)
{
    const uint8_t counts[] = {1, 1, 2, 3, 0};
    return counts[verb];
}

static void extend_bounds(NtOutlineEmitter *emitter, nt_point_26d6 p)
{
    nt_rect_26d6 *box = &emitter->bounds;
    if (!emitter->has_bounds) {
        *box = (nt_rect_26d6){p.x, p.y, p.x, p.y};
        emitter->has_bounds = true;
    } else {
        box->min_x = p.x < box->min_x ? p.x : box->min_x;
        box->min_y = p.y < box->min_y ? p.y : box->min_y;
        box->max_x = p.x > box->max_x ? p.x : box->max_x;
        box->max_y = p.y > box->max_y ? p.y : box->max_y;
    }
}

nt_status nt_outline_emit(NtOutlineEmitter *emitter, nt_path_verb verb, const nt_point_26d6 *points)
{
    nt_point_26d6 p[3] = {0};
    for (size_t i = 0; i < verb_points(verb); ++i) {
        p[i] = points[i];
        if (!(emitter->flags & NT_OUTLINE_FLAG_UNSCALED)) {
            const nt_font_instance *inst = emitter->instance;
            int32_t denominator = (int32_t)inst->face->metrics.units_per_em * 65536;
            if (!nt_mul_div_i32(p[i].x, inst->size_px_16d16, denominator, &p[i].x) ||
                !nt_mul_div_i32(p[i].y, inst->size_px_16d16, denominator, &p[i].y)) {
                return NT_ERR_OVERFLOW;
            }
        }
        if (emitter->flags & NT_OUTLINE_FLAG_Y_DOWN) {
            if (p[i].y == INT32_MIN) {
                return NT_ERR_OVERFLOW;
            }
            p[i].y = -p[i].y;
        }
        extend_bounds(emitter, p[i]);
    }
    const nt_outline_sink *sink = emitter->sink;
    if (!sink) {
        return NT_OK;
    }
    switch (verb) {
    case NT_PATH_MOVE:
        return sink->move_to(sink->user, p[0]);
    case NT_PATH_LINE:
        return sink->line_to(sink->user, p[0]);
    case NT_PATH_QUAD:
        return sink->quad_to(sink->user, p[0], p[1]);
    case NT_PATH_CUBIC:
        return sink->cubic_to(sink->user, p[0], p[1], p[2]);
    case NT_PATH_CLOSE:
        return sink->close_path(sink->user);
    }
    return NT_ERR_INTERNAL;
}

static nt_status outline_error(nt_status status, uint32_t table, uint32_t glyph, nt_error *out)
{
    if (out) {
        if (status == NT_OK) {
            *out = (nt_error){0};
        } else {
            NtErrorTrace error = NT_ERR_CREATE_FONT(status, NT_SUBSYSTEM_OUTLINE, table, 0,
                                                    "extracting glyph outline");
            (void)glyph;
            nt_err_to_public(&error, out);
        }
    }
    return status;
}

static nt_status write_metrics(const NtOutlineEmitter *emitter, uint32_t glyph,
                               const NtGlyfOutline *outline, nt_glyph_outline_metrics *out)
{
    NtFontGlyphMetrics raw;
    nt_status status = nt_font_fixed_glyph_metrics(emitter->instance, glyph, outline, &raw);
    if (status != NT_OK) {
        return status;
    }
    nt_glyph_outline_metrics metrics = {.bounds = emitter->bounds,
                                        .is_empty = !emitter->has_bounds,
                                        .has_overlap = outline && outline->overlap};
    const int32_t from[] = {raw.horizontal_advance, raw.left_bearing, raw.vertical_advance,
                            raw.top_bearing};
    int32_t *dest[] = {&metrics.h_advance, &metrics.lsb, &metrics.v_advance, &metrics.tsb};
    for (size_t i = 0; i < sizeof(from) / sizeof(from[0]); ++i) {
        if (emitter->flags & NT_OUTLINE_FLAG_UNSCALED) {
            *dest[i] = from[i];
        } else {
            status = nt_font_scale_fixed(emitter->instance, from[i], dest[i]);
            if (status != NT_OK) {
                return status;
            }
        }
    }
    *out = metrics;
    return NT_OK;
}

nt_status nt_outline_extract(const nt_font_instance *inst, uint32_t glyph_id, uint32_t flags,
                             nt_scratch scratch, const nt_outline_sink *sink,
                             nt_glyph_outline_metrics *out_metrics, nt_error *out_err)
{
    if (!inst || glyph_id >= inst->face->metrics.glyph_count || (scratch.size && !scratch.data) ||
        (flags & ~(NT_OUTLINE_FLAG_UNSCALED | NT_OUTLINE_FLAG_Y_DOWN |
                   NT_OUTLINE_FLAG_GRID_FIT_COMPOSITES)) ||
        (sink && (!sink->move_to || !sink->line_to || !sink->quad_to || !sink->cubic_to ||
                  !sink->close_path))) {
        return outline_error(NT_ERR_INVALID_ARGUMENT, 0, glyph_id, out_err);
    }
    const nt_context *ctx = inst->face->font->ctx;
    const nt_allocator *alloc =
        ctx && (ctx->flags & NT_CONTEXT_FLAG_SCRATCH_FALLBACK) ? &ctx->allocator : NULL;
    NtArena arena = nt_arena_from_scratch(scratch, alloc);
    NtOutlineEmitter emitter = {.instance = inst, .sink = sink, .flags = flags};
    NtGlyfOutline outline;
    const NtGlyfOutline *metrics_outline = NULL;
    uint32_t table = 0;
    nt_status status = NT_ERR_UNSUPPORTED;
    if (inst->face->metrics.outline_kind == NT_OUTLINE_TRUETYPE) {
        table = NT_TAG('g', 'l', 'y', 'f');
        status = nt_glyf_outline(&emitter, glyph_id, &arena, &outline);
        metrics_outline = &outline;
    } else if (inst->face->metrics.outline_kind == NT_OUTLINE_CFF ||
               inst->face->metrics.outline_kind == NT_OUTLINE_CFF2) {
        bool cff2 = inst->face->metrics.outline_kind == NT_OUTLINE_CFF2;
        table = cff2 ? NT_TAG('C', 'F', 'F', '2') : NT_TAG('C', 'F', 'F', ' ');
        status = nt_cff_outline(&emitter, glyph_id, cff2);
    }
    if (status == NT_OK && out_metrics) {
        status = write_metrics(&emitter, glyph_id, metrics_outline, out_metrics);
    }
    nt_arena_destroy(&arena);
    return outline_error(status, table, glyph_id, out_err);
}

static size_t path_capacity(size_t old, size_t need, size_t item_size)
{
    size_t limit = SIZE_MAX / item_size;
    size_t next = old ? (old <= limit / 2 ? old * 2 : limit) : 16;
    return next < need ? need : next;
}

static nt_status path_append(nt_path *path, nt_path_verb verb, const nt_point_26d6 *p)
{
    size_t points = verb_points(verb);
    if (path->verb_count == SIZE_MAX ||
        path->point_count > SIZE_MAX / sizeof(*path->points) - points) {
        return NT_ERR_OVERFLOW;
    }
    const nt_allocator *alloc = path->owner_ctx ? &path->owner_ctx->allocator : NULL;
    if (path->verb_count == path->verb_capacity) {
        size_t capacity = path_capacity(path->verb_capacity, path->verb_count + 1, 1);
        uint8_t *verbs =
            nt_realloc(alloc, path->verbs, path->verb_capacity, capacity, _Alignof(uint8_t));
        if (!verbs) {
            return NT_ERR_OUT_OF_MEMORY;
        }
        path->verbs = verbs;
        path->verb_capacity = capacity;
    }
    size_t needed = path->point_count + points;
    if (needed > path->point_capacity) {
        size_t capacity = path_capacity(path->point_capacity, needed, sizeof(*path->points));
        nt_point_26d6 *new_points =
            nt_realloc(alloc, path->points, path->point_capacity * sizeof(*path->points),
                       capacity * sizeof(*path->points), _Alignof(nt_point_26d6));
        if (!new_points) {
            return NT_ERR_OUT_OF_MEMORY;
        }
        path->points = new_points;
        path->point_capacity = capacity;
    }
    path->verbs[path->verb_count++] = (uint8_t)verb;
    for (size_t i = 0; i < points; ++i) {
        path->points[path->point_count++] = p[i];
    }
    return NT_OK;
}

static nt_status path_move(void *user, nt_point_26d6 p)
{
    return path_append(user, NT_PATH_MOVE, &p);
}
static nt_status path_line(void *user, nt_point_26d6 p)
{
    return path_append(user, NT_PATH_LINE, &p);
}
static nt_status path_quad(void *user, nt_point_26d6 c, nt_point_26d6 p)
{
    nt_point_26d6 points[] = {c, p};
    return path_append(user, NT_PATH_QUAD, points);
}

static nt_status path_cubic(void *user, nt_point_26d6 c1, nt_point_26d6 c2, nt_point_26d6 p)
{
    nt_point_26d6 points[] = {c1, c2, p};
    return path_append(user, NT_PATH_CUBIC, points);
}

static nt_status path_close(void *user) { return path_append(user, NT_PATH_CLOSE, NULL); }

nt_status nt_outline_extract_path(const nt_font_instance *inst, uint32_t glyph_id, uint32_t flags,
                                  nt_scratch scratch, nt_path *out_path,
                                  nt_glyph_outline_metrics *out_metrics, nt_error *out_err)
{
    if (!inst || !out_path || out_path->verbs || out_path->points || out_path->owner_ctx) {
        return outline_error(NT_ERR_INVALID_ARGUMENT, 0, glyph_id, out_err);
    }
    nt_path path = {.owner_ctx = nt_context_retain(inst->face->font->ctx)};
    nt_outline_sink sink = {&path, path_move, path_line, path_quad, path_cubic, path_close};
    nt_glyph_outline_metrics metrics;
    nt_status status = nt_outline_extract(inst, glyph_id, flags, scratch, &sink, &metrics, out_err);
    if (status == NT_OK) {
        path.bounds = metrics.bounds;
        *out_path = path;
        if (out_metrics) {
            *out_metrics = metrics;
        }
    } else {
        nt_path_destroy(&path);
    }
    return status;
}

void nt_path_destroy(nt_path *path)
{
    if (path) {
        nt_context *ctx = path->owner_ctx;
        const nt_allocator *alloc = ctx ? &ctx->allocator : NULL;
        nt_free(alloc, path->verbs, path->verb_capacity);
        nt_free(alloc, path->points, path->point_capacity * sizeof(*path->points));
        *path = (nt_path){0};
        nt_context_release(ctx);
    }
}
