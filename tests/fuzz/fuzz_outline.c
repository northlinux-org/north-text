#include "font_fuzz_allocator.h"
#include "nt_outline.h"

#include <stdlib.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (!size || size > 65536)
        return 0;
    nt_allocator base;
    nt_context_desc desc = nt_context_desc_default();
    desc.allocator = fuzz_allocator(&base);
    nt_context *ctx;
    if (nt_context_create(&desc, &ctx, NULL) != NT_OK)
        abort();
    nt_font *font;
    if (nt_font_from_memory(ctx, data, size, &font, NULL) == NT_OK) {
        nt_font_face *face;
        if (nt_font_face_create(font, 0, &face, NULL) == NT_OK) {
            nt_font_instance_desc instance_desc = nt_font_instance_desc_default();
            instance_desc.size_16d16 += (int32_t)data[size - 1] * 65536;
            nt_font_axis axis;
            nt_variation_coord coordinate;
            if (nt_font_face_axis_at(face, 0, &axis) == NT_OK) {
                coordinate.tag = axis.tag;
                coordinate.value_16d16 = data[size - 1] & 1u ? axis.max_16d16 : axis.min_16d16;
                instance_desc.coords = &coordinate;
                instance_desc.coord_count = 1;
            }
            nt_font_instance *instance;
            if (nt_font_instance_create(face, &instance_desc, &instance, NULL) == NT_OK) {
                nt_font_face_metrics info;
                if (nt_font_face_info(face, &info) != NT_OK)
                    abort();
                uint32_t glyphs[] = {0, nt_font_face_map_codepoint(face, 'A'),
                                     data[size - 1] % info.glyph_count};
                uint64_t scratch[8192];
                for (size_t i = 0; i < sizeof(glyphs) / sizeof(glyphs[0]); ++i) {
                    nt_path path = {0};
                    nt_glyph_outline_metrics metrics;
                    if (nt_outline_extract_path(instance, glyphs[i], data[size - 1] & 7u,
                                                (nt_scratch){scratch, sizeof(scratch)}, &path,
                                                &metrics, NULL) == NT_OK) {
                        if (path.point_count > path.point_capacity ||
                            path.verb_count > path.verb_capacity)
                            abort();
                    }
                    nt_path_destroy(&path);
                }
                nt_font_instance_release(instance);
            }
            nt_font_face_release(face);
        }
        nt_font_release(font);
    }
    nt_context_release(ctx);
    return 0;
}
