#include "font/nt_brotli.h"
#include "font/nt_inflate.h"
#include "font_fuzz_allocator.h"

#include <stdlib.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (!size || size > 65536)
        return 0;
    nt_allocator base;
    nt_context_desc desc = nt_context_desc_default();
    desc.allocator = fuzz_allocator(&base);
    uint8_t output[8192];
    size_t length;
    nt_font_table_view input = {data, size};
    (void)nt_brotli(&desc.allocator, input, output, sizeof(output), &length);
    (void)nt_inflate(input, NT_DEFLATE_RAW, output, sizeof(output), &length);
    (void)nt_inflate(input, NT_DEFLATE_ZLIB, output, sizeof(output), &length);
    (void)nt_inflate(input, NT_DEFLATE_GZIP, output, sizeof(output), &length);
    nt_context *ctx;
    if (nt_context_create(&desc, &ctx, NULL) != NT_OK)
        abort();
    nt_font *font;
    if (nt_font_from_memory(ctx, data, size, &font, NULL) == NT_OK) {
        uint32_t count = nt_font_face_count(font);
        for (uint32_t i = 0; i < count && i < 8; ++i) {
            nt_font_face *face;
            if (nt_font_face_create(font, i, &face, NULL) == NT_OK) {
                nt_font_validation_report report;
                (void)nt_font_face_validate(face, &report);
                uint32_t glyph = nt_font_face_map_codepoint(face, 'A');
                (void)nt_font_face_map_variation(face, 'A', 0xFE0Fu);
                (void)nt_font_face_name_utf8(face, 1, "en-US", (char *)output, sizeof(output),
                                             &length);
                (void)nt_font_face_glyph_name(face, glyph, (char *)output, sizeof(output), &length);
                nt_font_face_release(face);
            }
        }
        nt_font_release(font);
    }
    nt_context_release(ctx);
    return 0;
}
