#ifndef NORTH_TEXT_NT_OUTLINE_H
#define NORTH_TEXT_NT_OUTLINE_H

#include "nt_font.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum nt_path_verb {
    NT_PATH_MOVE = 0,
    NT_PATH_LINE,
    NT_PATH_QUAD,
    NT_PATH_CUBIC,
    NT_PATH_CLOSE
} nt_path_verb;

#define NT_OUTLINE_FLAG_NONE 0u
#define NT_OUTLINE_FLAG_UNSCALED (1u << 0u)
#define NT_OUTLINE_FLAG_Y_DOWN (1u << 1u)
#define NT_OUTLINE_FLAG_GRID_FIT_COMPOSITES (1u << 2u)

typedef struct nt_point_26d6 {
    int32_t x;
    int32_t y;
} nt_point_26d6;

typedef struct nt_rect_26d6 {
    int32_t min_x;
    int32_t min_y;
    int32_t max_x;
    int32_t max_y;
} nt_rect_26d6;

typedef struct nt_outline_sink {
    void *user;
    nt_status (*move_to)(void *user, nt_point_26d6 p);
    nt_status (*line_to)(void *user, nt_point_26d6 p);
    nt_status (*quad_to)(void *user, nt_point_26d6 c, nt_point_26d6 p);
    nt_status (*cubic_to)(void *user, nt_point_26d6 c1, nt_point_26d6 c2, nt_point_26d6 p);
    nt_status (*close_path)(void *user);
} nt_outline_sink;

typedef struct nt_glyph_outline_metrics {
    nt_rect_26d6 bounds;
    int32_t h_advance;
    int32_t lsb;
    int32_t v_advance;
    int32_t tsb;
    bool is_empty;
    bool has_overlap;
} nt_glyph_outline_metrics;

typedef struct nt_path {
    uint8_t *verbs;
    size_t verb_count;
    size_t verb_capacity;
    nt_point_26d6 *points;
    size_t point_count;
    size_t point_capacity;
    nt_rect_26d6 bounds;
    nt_context *owner_ctx;
} nt_path;

/* The sink receives 26.6 pixel coordinates, Y up by default. UNSCALED uses 26.6 font units.
 * GRID_FIT_COMPOSITES applies TrueType component offset rounding to scaled outlines.
 * Bounds enclose the emitted control points. Scratch is private to one call and TrueType
 * can require it. Sink failures stop the stream and are returned to the caller. */
NT_API nt_status nt_outline_extract(const nt_font_instance *inst, uint32_t glyph_id, uint32_t flags,
                                    nt_scratch scratch, const nt_outline_sink *sink,
                                    nt_glyph_outline_metrics *out_metrics, nt_error *out_err);
/* Pass an empty path and destroy it after use. A failed extraction leaves the path empty. */
NT_API nt_status nt_outline_extract_path(const nt_font_instance *inst, uint32_t glyph_id,
                                         uint32_t flags, nt_scratch scratch, nt_path *out_path,
                                         nt_glyph_outline_metrics *out_metrics, nt_error *out_err);
NT_API void nt_path_destroy(nt_path *path);

#ifdef __cplusplus
}
#endif
#endif
