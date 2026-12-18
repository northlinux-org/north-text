#ifndef NORTH_TEXT_NT_FONT_H
#define NORTH_TEXT_NT_FONT_H

#include "nt_base.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NT_TAG(a, b, c, d)                                                                         \
    (((uint32_t)(uint8_t)(a) << 24u) | ((uint32_t)(uint8_t)(b) << 16u) |                           \
     ((uint32_t)(uint8_t)(c) << 8u) | (uint32_t)(uint8_t)(d))

typedef struct nt_font nt_font;
typedef struct nt_font_face nt_font_face;
typedef struct nt_font_instance nt_font_instance;

typedef enum nt_font_format {
    NT_FONT_FORMAT_UNKNOWN = 0,
    NT_FONT_FORMAT_TTF,
    NT_FONT_FORMAT_OTF,
    NT_FONT_FORMAT_TTC,
    NT_FONT_FORMAT_OTC,
    NT_FONT_FORMAT_WOFF1,
    NT_FONT_FORMAT_WOFF2
} nt_font_format;

typedef enum nt_outline_kind {
    NT_OUTLINE_NONE = 0,
    NT_OUTLINE_TRUETYPE,
    NT_OUTLINE_CFF,
    NT_OUTLINE_CFF2
} nt_outline_kind;

typedef void (*nt_memory_release_fn)(void *user, const void *data, size_t size);

typedef struct nt_font_table_view {
    const uint8_t *data;
    size_t size;
} nt_font_table_view;

typedef struct nt_font_table_info {
    uint32_t tag;
    uint32_t checksum;
    size_t offset;
    size_t size;
} nt_font_table_info;

#define NT_FONT_COLOR_COLR (1u << 0u)
#define NT_FONT_COLOR_CBDT (1u << 1u)
#define NT_FONT_COLOR_SBIX (1u << 2u)
#define NT_FONT_COLOR_SVG (1u << 3u)

typedef struct nt_font_face_metrics {
    uint32_t glyph_count;
    uint32_t color_flags;
    uint16_t units_per_em;
    uint16_t weight_class;
    uint16_t width_class;
    int16_t ascent;
    int16_t descent;
    int16_t line_gap;
    int16_t cap_height;
    int16_t x_height;
    int16_t underline_position;
    int16_t underline_thickness;
    int16_t strikeout_position;
    int16_t strikeout_thickness;
    int16_t x_min;
    int16_t y_min;
    int16_t x_max;
    int16_t y_max;
    bool italic;
    bool variable;
    nt_outline_kind outline_kind;
} nt_font_face_metrics;

/* Handles are immutable and may be shared across threads. Custom allocators used by shared
 * handles must be thread-safe. A NULL context uses the default allocator. Table views are valid
 * while the face or its container is retained. */
NT_API nt_status nt_font_from_memory(nt_context *ctx, const void *data, size_t size,
                                     nt_font **out_font, nt_error *out_err);
/* The data must stay immutable. After accepting valid arguments, the loader calls release_cb
 * exactly once, on failure or when it no longer needs the original bytes. */
NT_API nt_status nt_font_from_memory_external(nt_context *ctx, const void *data, size_t size,
                                              nt_memory_release_fn release_cb, void *release_user,
                                              nt_font **out_font, nt_error *out_err);
NT_API nt_status nt_font_from_file(nt_context *ctx, const char *utf8_path, nt_font **out_font,
                                   nt_error *out_err);
NT_API nt_font *nt_font_retain(nt_font *font);
NT_API void nt_font_release(nt_font *font);
NT_API nt_font_format nt_font_format_get(const nt_font *font);
NT_API uint32_t nt_font_face_count(const nt_font *font);
NT_API nt_status nt_font_face_create(nt_font *font, uint32_t face_index, nt_font_face **out_face,
                                     nt_error *out_err);
NT_API nt_font_face *nt_font_face_retain(nt_font_face *face);
NT_API void nt_font_face_release(nt_font_face *face);
NT_API nt_status nt_font_face_info(const nt_font_face *face, nt_font_face_metrics *out_metrics);
NT_API size_t nt_font_face_table_count(const nt_font_face *face);
NT_API nt_status nt_font_face_table_at(const nt_font_face *face, size_t index,
                                       nt_font_table_info *out_table);
NT_API nt_status nt_font_face_find_table(const nt_font_face *face, uint32_t tag,
                                         nt_font_table_view *out_view);
NT_API uint32_t nt_font_face_map_codepoint(const nt_font_face *face, uint32_t cp);
NT_API uint32_t nt_font_face_map_variation(const nt_font_face *face, uint32_t cp,
                                           uint32_t selector);

typedef struct nt_codepoint_range {
    uint32_t first;
    uint32_t last;
} nt_codepoint_range;

typedef struct nt_font_name_record {
    uint16_t platform_id;
    uint16_t encoding_id;
    uint16_t language_id;
    uint16_t name_id;
    nt_font_table_view bytes;
} nt_font_name_record;

NT_API nt_status nt_font_face_codepoint_ranges(const nt_font_face *face, nt_codepoint_range *out,
                                               size_t cap, size_t *out_count);
NT_API size_t nt_font_face_name_count(const nt_font_face *face);
NT_API nt_status nt_font_face_name_at(const nt_font_face *face, size_t index,
                                      nt_font_name_record *out);
/* UTF-8 strings are terminated when a destination is supplied. Lengths exclude the terminator.
 * Pass NULL output for sizing and NULL language for the default language preference. Records
 * with unknown encodings can be inspected as raw bytes with nt_font_face_name_at. */
NT_API nt_status nt_font_face_name_utf8(const nt_font_face *face, uint16_t name_id,
                                        const char *language_tag, char *out, size_t cap,
                                        size_t *out_length);
NT_API nt_status nt_font_name_record_utf8(const nt_font_name_record *record, char *out, size_t cap,
                                          size_t *out_length);
NT_API nt_status nt_font_face_glyph_name(const nt_font_face *face, uint32_t glyph, char *out,
                                         size_t cap, size_t *out_length);

typedef struct nt_font_stat_axis {
    uint32_t tag;
    uint16_t name_id;
    uint16_t order;
} nt_font_stat_axis;

typedef struct nt_font_stat_coord {
    uint16_t axis_index;
    int32_t value_16d16;
} nt_font_stat_coord;

typedef struct nt_font_stat_value {
    uint16_t format;
    uint16_t flags;
    uint16_t name_id;
    int32_t min_16d16;
    int32_t max_16d16;
    int32_t linked_16d16;
} nt_font_stat_value;

typedef struct nt_font_validation_report {
    uint32_t malformed_tables;
    uint32_t unsupported_tables;
    uint32_t first_malformed_tag;
    uint32_t first_unsupported_tag;
} nt_font_validation_report;

NT_API size_t nt_font_face_stat_axis_count(const nt_font_face *face);
NT_API size_t nt_font_face_stat_value_count(const nt_font_face *face);
NT_API nt_status nt_font_face_stat_axis_at(const nt_font_face *face, size_t index,
                                           nt_font_stat_axis *out);
NT_API nt_status nt_font_face_stat_value_at(const nt_font_face *face, size_t index,
                                            nt_font_stat_value *out, nt_font_stat_coord *coords,
                                            size_t cap, size_t *out_count);
NT_API nt_status nt_font_face_baseline(const nt_font_face *face, bool vertical, uint32_t script_tag,
                                       uint32_t baseline_tag, int32_t *out_design_units);
/* Layout inspection accepts GSUB and GPOS. A zero language tag selects DefaultLangSys,
 * and a zero script tag in the feature query lists all features in the table. */
NT_API nt_status nt_font_face_ot_scripts(const nt_font_face *face, uint32_t table_tag,
                                         uint32_t *out, size_t cap, size_t *out_count);
NT_API nt_status nt_font_face_ot_languages(const nt_font_face *face, uint32_t table_tag,
                                           uint32_t script_tag, uint32_t *out, size_t cap,
                                           size_t *out_count);
NT_API nt_status nt_font_face_ot_features(const nt_font_face *face, uint32_t table_tag,
                                          uint32_t script_tag, uint32_t language_tag, uint32_t *out,
                                          size_t cap, size_t *out_count);
NT_API nt_status nt_font_face_validate(const nt_font_face *face, nt_font_validation_report *out);

#define NT_NAMED_INSTANCE_NONE UINT32_MAX

typedef enum nt_size_unit { NT_SIZE_UNIT_PX = 0, NT_SIZE_UNIT_PT = 1 } nt_size_unit;
typedef enum nt_optical_sizing_mode {
    NT_OPTICAL_SIZING_AUTO = 0,
    NT_OPTICAL_SIZING_NONE,
    NT_OPTICAL_SIZING_MANUAL
} nt_optical_sizing_mode;

typedef struct nt_variation_coord {
    uint32_t tag;
    int32_t value_16d16;
} nt_variation_coord;

typedef struct nt_font_instance_desc {
    size_t struct_size;
    int32_t size_16d16;
    nt_size_unit size_unit;
    uint32_t dpi;
    uint32_t named_instance_index;
    nt_optical_sizing_mode optical_sizing;
    int32_t optical_size_pt_16d16;
    const nt_variation_coord *coords;
    size_t coord_count;
} nt_font_instance_desc;

static inline nt_font_instance_desc nt_font_instance_desc_default(void)
{
    nt_font_instance_desc desc = {0};
    desc.struct_size = sizeof(desc);
    desc.size_16d16 = 16 * 65536;
    desc.named_instance_index = NT_NAMED_INSTANCE_NONE;
    return desc;
}

typedef struct nt_font_axis {
    uint32_t tag;
    int32_t min_16d16;
    int32_t default_16d16;
    int32_t max_16d16;
    uint16_t name_id;
    bool hidden;
} nt_font_axis;

typedef struct nt_font_named_instance {
    uint16_t subfamily_name_id;
    uint16_t postscript_name_id;
} nt_font_named_instance;

typedef struct nt_font_scaled_metrics {
    int32_t ascent;
    int32_t descent;
    int32_t line_gap;
    int32_t cap_height;
    int32_t x_height;
    int32_t underline_position;
    int32_t underline_thickness;
    int32_t strikeout_position;
    int32_t strikeout_thickness;
} nt_font_scaled_metrics;

NT_API size_t nt_font_face_axis_count(const nt_font_face *face);
NT_API nt_status nt_font_face_axis_at(const nt_font_face *face, size_t index, nt_font_axis *out);
NT_API size_t nt_font_face_named_instance_count(const nt_font_face *face);
NT_API nt_status nt_font_face_named_instance_at(const nt_font_face *face, size_t index,
                                                nt_font_named_instance *out,
                                                nt_variation_coord *coords, size_t cap,
                                                size_t *out_count);
/* DPI zero selects 96. Coordinates are in design space and clamped to the axis range.
 * Manual optical size wins over a supplied opsz coordinate and a named instance. */
NT_API nt_status nt_font_instance_create(nt_font_face *face, const nt_font_instance_desc *desc,
                                         nt_font_instance **out_inst, nt_error *out_err);
NT_API nt_font_instance *nt_font_instance_retain(nt_font_instance *inst);
NT_API void nt_font_instance_release(nt_font_instance *inst);
/* Returns a borrowed reference. */
NT_API nt_font_face *nt_font_instance_face(const nt_font_instance *inst);
NT_API nt_status nt_font_instance_normalized_coords(const nt_font_instance *inst, int16_t *out,
                                                    size_t cap, size_t *out_count);
NT_API nt_status nt_font_instance_resolved_opsz(const nt_font_instance *inst, int32_t *out_opsz);
NT_API nt_status nt_font_instance_metrics(const nt_font_instance *inst,
                                          nt_font_scaled_metrics *out);
NT_API nt_status nt_font_instance_glyph_hmetrics(const nt_font_instance *inst, uint32_t glyph_id,
                                                 int32_t *out_adv, int32_t *out_lsb);
NT_API nt_status nt_font_instance_glyph_vmetrics(const nt_font_instance *inst, uint32_t glyph_id,
                                                 int32_t *out_adv, int32_t *out_tsb,
                                                 int32_t *out_vorg);

#ifdef __cplusplus
}
#endif
#endif
