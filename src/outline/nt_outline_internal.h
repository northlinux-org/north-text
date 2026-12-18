#ifndef NT_OUTLINE_INTERNAL_H
#define NT_OUTLINE_INTERNAL_H

#include "base/nt_arena.h"
#include "font/nt_font_internal.h"
#include "font/nt_gvar.h"
#include "nt_outline.h"

typedef struct NtOutlineEmitter {
    const nt_font_instance *instance;
    const nt_outline_sink *sink;
    uint32_t flags;
    nt_rect_26d6 bounds;
    bool has_bounds;
} NtOutlineEmitter;

nt_status nt_outline_emit(NtOutlineEmitter *emitter, nt_path_verb verb,
                          const nt_point_26d6 *points);
nt_status nt_glyf_outline(NtOutlineEmitter *emitter, uint32_t glyph, NtArena *arena,
                          NtGlyfOutline *outline);
nt_status nt_cff_outline(NtOutlineEmitter *emitter, uint32_t glyph, bool cff2);

#endif
