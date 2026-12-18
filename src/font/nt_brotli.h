#ifndef NT_FONT_NT_BROTLI_H
#define NT_FONT_NT_BROTLI_H

#include "base/nt_alloc.h"
#include "nt_font.h"

nt_status nt_brotli(const nt_allocator *alloc, nt_font_table_view source, uint8_t *out, size_t cap,
                    size_t *written);

#endif
