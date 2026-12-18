#include "outline/nt_outline_internal.h"

#define ON_CURVE 1u

static bool on_curve(NtGlyphPoint point) { return ((uint32_t)point.flags & ON_CURVE) != 0; }

static nt_point_26d6 midpoint(nt_point_26d6 a, nt_point_26d6 b)
{
    return (nt_point_26d6){(int32_t)(((int64_t)a.x + b.x) / 2),
                           (int32_t)(((int64_t)a.y + b.y) / 2)};
}

static nt_status emit_contour(NtOutlineEmitter *emitter, const NtGlyphPoint *pts, size_t count)
{
    nt_point_26d6 start;
    size_t i = 0;
    size_t limit = count;
    if (on_curve(pts[0])) {
        start = pts[i++].point;
    } else if (on_curve(pts[count - 1])) {
        start = pts[--limit].point;
    } else {
        start = midpoint(pts[0].point, pts[count - 1].point);
    }
    nt_status status = nt_outline_emit(emitter, NT_PATH_MOVE, &start);
    while (status == NT_OK && i < limit) {
        NtGlyphPoint current = pts[i++];
        if (on_curve(current)) {
            status = nt_outline_emit(emitter, NT_PATH_LINE, &current.point);
        } else {
            nt_point_26d6 end = start;
            if (i < limit) {
                end = on_curve(pts[i]) ? pts[i++].point : midpoint(current.point, pts[i].point);
            }
            nt_point_26d6 pair[] = {current.point, end};
            status = nt_outline_emit(emitter, NT_PATH_QUAD, pair);
        }
    }
    return status == NT_OK ? nt_outline_emit(emitter, NT_PATH_CLOSE, NULL) : status;
}

nt_status nt_glyf_outline(NtOutlineEmitter *emitter, uint32_t glyph, NtArena *arena,
                          NtGlyfOutline *outline)
{
    nt_status status = nt_glyf_load(emitter->instance, glyph, emitter->flags, arena, outline);
    if (status != NT_OK) {
        return status;
    }
    size_t first = 0;
    for (size_t i = 0; i < outline->contour_count; ++i) {
        size_t end = outline->ends[i];
        status = emit_contour(emitter, outline->points + first, end - first + 1);
        if (status != NT_OK) {
            return status;
        }
        first = end + 1;
    }
    return NT_OK;
}
