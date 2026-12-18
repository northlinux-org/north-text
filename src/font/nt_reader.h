#ifndef NT_FONT_NT_READER_H
#define NT_FONT_NT_READER_H

#include "nt_font.h"

static inline bool nt_span_fits(nt_font_table_view span, size_t offset, size_t size)
{
    return offset <= span.size && size <= span.size - offset;
}

static inline nt_font_table_view nt_span_slice(nt_font_table_view span, size_t offset, size_t size)
{
    if (!span.data || !nt_span_fits(span, offset, size)) {
        return (nt_font_table_view){0};
    }
    return (nt_font_table_view){span.data + offset, size};
}

static inline nt_font_table_view nt_span_tail(nt_font_table_view span, size_t offset)
{
    return offset <= span.size ? nt_span_slice(span, offset, span.size - offset)
                               : (nt_font_table_view){0};
}

static inline uint32_t nt_be16(const uint8_t *p) { return ((uint32_t)p[0] << 8u) | p[1]; }

static inline uint32_t nt_be24(const uint8_t *p) { return (nt_be16(p) << 8u) | p[2]; }

static inline uint32_t nt_be32(const uint8_t *p) { return (nt_be16(p) << 16u) | nt_be16(p + 2); }

static inline int32_t nt_signed16(uint32_t value)
{
    return value < 0x8000u ? (int32_t)value : (int32_t)value - 65536;
}

static inline int32_t nt_signed32(uint32_t value)
{
    return value <= INT32_MAX ? (int32_t)value : -1 - (int32_t)(UINT32_MAX - value);
}

static inline void nt_put_be16(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)(value >> 8u);
    p[1] = (uint8_t)value;
}

static inline void nt_put_be32(uint8_t *p, uint32_t value)
{
    nt_put_be16(p, value >> 16u);
    nt_put_be16(p + 2, value);
}

typedef struct NtReader {
    nt_font_table_view span;
    size_t cursor;
} NtReader;

static inline const uint8_t *nt_read_bytes(NtReader *reader, size_t size)
{
    nt_font_table_view bytes = nt_span_slice(reader->span, reader->cursor, size);
    if (bytes.data) {
        reader->cursor += size;
    }
    return bytes.data;
}

static inline bool nt_read_255u16(NtReader *reader, uint32_t *out)
{
    const uint8_t *first = nt_read_bytes(reader, 1);
    if (!first)
        return false;
    uint32_t code = *first;
    uint32_t value = code;
    if (code >= 253) {
        const uint8_t *following = nt_read_bytes(reader, code == 253 ? 2 : 1);
        if (!following)
            return false;
        value = code == 253 ? nt_be16(following) : *following + (code == 254 ? 506u : 253u);
    }
    *out = value;
    return true;
}

static inline bool nt_read_base128(NtReader *reader, uint32_t *out)
{
    uint32_t value = 0;
    for (size_t i = 0; i < 5; ++i) {
        const uint8_t *byte = nt_read_bytes(reader, 1);
        if (!byte || (!i && *byte == 0x80u) || value > (UINT32_MAX >> 7u))
            return false;
        uint32_t digit = *byte;
        value = (value << 7u) | (digit & 127u);
        if (!(digit & 128u)) {
            *out = value;
            return true;
        }
    }
    return false;
}

#endif
