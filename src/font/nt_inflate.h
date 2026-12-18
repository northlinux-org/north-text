#ifndef NT_FONT_NT_INFLATE_H
#define NT_FONT_NT_INFLATE_H

#include "nt_font.h"

typedef enum NtDeflateFormat { NT_DEFLATE_RAW, NT_DEFLATE_ZLIB, NT_DEFLATE_GZIP } NtDeflateFormat;

nt_status nt_inflate(nt_font_table_view source, NtDeflateFormat format, uint8_t *out, size_t cap,
                     size_t *written);

#endif
