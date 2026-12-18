#ifndef NT_FONT_NT_WOFF2_H
#define NT_FONT_NT_WOFF2_H

#include "base/nt_arena.h"
#include "font/nt_reader.h"

nt_status nt_woff2_decode(const nt_allocator *alloc, nt_font_table_view source,
                          nt_font_table_view *out, nt_error *error);
nt_status nt_woff2_glyf(NtArena *arena, nt_font_table_view transformed, size_t loca_length,
                        nt_font_table_view *glyf, nt_font_table_view *loca, uint16_t *format);

#endif
