#ifndef NT_FONT_NT_FONT_INTERNAL_H
#define NT_FONT_NT_FONT_INTERNAL_H

#include "base/nt_alloc.h"
#include "base/nt_refcount.h"
#include "base/nt_status_internal.h"
#include "font/nt_reader.h"

struct nt_font {
    NtRefCount refs;
    nt_allocator allocator;
    nt_context *ctx;
    nt_font_table_view blob;
    nt_memory_release_fn release;
    void *release_user;
    nt_font_format format;
    uint32_t face_count;
};

struct nt_font_face {
    NtRefCount refs;
    nt_font *font;
    nt_font_table_view directory;
    nt_font_table_view cmap;
    nt_font_table_view uvs;
    nt_font_face_metrics metrics;
    uint16_t hmetric_count;
    uint16_t vmetric_count;
    uint16_t loca_format;
    bool mac_roman_cmap;
};

struct nt_font_instance {
    NtRefCount refs;
    nt_font_face *face;
    size_t axis_count;
    int32_t size_px_16d16;
    int32_t opsz;
    bool has_opsz;
    int16_t coords[];
};

typedef struct NtFontGlyphMetrics {
    int32_t horizontal_advance;
    int32_t left_bearing;
    int32_t vertical_advance;
    int32_t top_bearing;
    int32_t vertical_origin;
} NtFontGlyphMetrics;

static inline nt_status nt_font_error(nt_status status, uint32_t table, size_t offset,
                                      const char *message, nt_error *out)
{
    if (out) {
        NtErrorTrace trace = NT_ERR_CREATE_FONT(status, NT_SUBSYSTEM_FONT, table, offset, message);
        nt_err_to_public(&trace, out);
    }
    return status;
}

nt_font_table_view nt_font_table(const nt_font_face *face, uint32_t tag);
nt_status nt_font_read_metrics(nt_font_face *face, nt_error *error);
nt_status nt_cmap_select(nt_font_face *face, nt_error *error);
uint32_t nt_mac_roman_byte(uint32_t cp);
nt_status nt_woff_decode(const nt_allocator *alloc, nt_font_table_view source,
                         nt_font_table_view *out, nt_error *error);

nt_status nt_font_base_glyph_metrics(const nt_font_instance *inst, uint32_t glyph,
                                     NtFontGlyphMetrics *out);
nt_status nt_font_scale(const nt_font_instance *inst, int32_t units, int32_t *out);
nt_status nt_font_scale_fixed(const nt_font_instance *inst, int32_t units, int32_t *out);
nt_status nt_font_glyf(const nt_font_face *face, uint32_t glyph, nt_font_table_view *out);
nt_status nt_variation_delta(const nt_font_instance *inst, nt_font_table_view store, uint32_t outer,
                             uint32_t inner, int32_t *out);
nt_status nt_variation_scalars(const nt_font_instance *inst, nt_font_table_view store,
                               uint32_t index, int32_t *scalars, size_t cap, size_t *out_count);

#endif
