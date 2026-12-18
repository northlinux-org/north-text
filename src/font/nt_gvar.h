#ifndef NT_FONT_NT_GVAR_H
#define NT_FONT_NT_GVAR_H

#include "base/nt_arena.h"
#include "font/nt_font_internal.h"
#include "nt_outline.h"

typedef struct NtGlyphPoint {
    nt_point_26d6 point;
    uint8_t flags;
} NtGlyphPoint;

typedef struct NtGlyfOutline {
    NtGlyphPoint *points;
    uint32_t *ends;
    size_t point_count;
    size_t contour_count;
    size_t point_capacity;
    size_t contour_capacity;
    uint32_t metric_glyph;
    nt_point_26d6 phantom[4];
    bool overlap;
    bool varied;
} NtGlyfOutline;

nt_status nt_glyf_load(const nt_font_instance *inst, uint32_t glyph, uint32_t flags, NtArena *arena,
                       NtGlyfOutline *out);
nt_status nt_font_fixed_glyph_metrics(const nt_font_instance *inst, uint32_t glyph,
                                      const NtGlyfOutline *outline, NtFontGlyphMetrics *out);
nt_status nt_gvar_data(const nt_font_instance *inst, uint32_t glyph, nt_font_table_view *data,
                       nt_font_table_view *shared);
nt_status nt_gvar_apply(const nt_font_instance *inst, NtArena *arena, nt_font_table_view data,
                        nt_font_table_view shared, NtGlyphPoint *points, size_t count,
                        const uint32_t *ends, size_t contours, nt_point_26d6 phantom[4]);
nt_status nt_font_control_values(const nt_font_instance *inst, NtArena *arena, int32_t *out,
                                 size_t cap, size_t *out_count);

#endif
