#include "font/nt_font_internal.h"
#include "font/nt_inflate.h"

#include <stdlib.h>
#include <string.h>

typedef struct NtWoffRange {
    uint32_t start;
    uint32_t length;
} NtWoffRange;

static int compare_start(const void *a, const void *b)
{
    uint32_t first = ((const NtWoffRange *)a)->start;
    uint32_t second = ((const NtWoffRange *)b)->start;
    return first == second ? 0 : (first < second ? -1 : 1);
}

static uint32_t sfnt_checksum(const uint8_t *data, size_t size)
{
    uint32_t checksum = 0;
    for (size_t i = 0; i < size; ++i) {
        unsigned shift = (3u - (unsigned)(i % 4u)) * 8u;
        checksum += (uint32_t)data[i] << shift;
    }
    return checksum;
}

static bool payload_range(nt_font_table_view source, size_t header, NtWoffRange range)
{
    return range.start >= header && range.start % 4u == 0 &&
           nt_span_fits(source, range.start, range.length);
}

static bool validate_blocks(nt_font_table_view source, NtWoffRange *ranges, size_t count,
                            size_t total)
{
    size_t header = 44 + count * 20;
    size_t expanded = 12 + count * 16;
    uint32_t previous = 0;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *record = source.data + 44 + i * 20;
        uint32_t tag = nt_be32(record);
        NtWoffRange range = {nt_be32(record + 4), nt_be32(record + 8)};
        uint32_t uncompressed = nt_be32(record + 12);
        if ((i && previous >= tag) || range.length > uncompressed ||
            !payload_range(source, header, range) || uncompressed > UINT32_MAX - 3u ||
            (range.length < uncompressed &&
             (!range.length || uncompressed > (uint64_t)range.length * UINT64_C(1032)))) {
            return false;
        }
        size_t padded = ((size_t)uncompressed + 3u) & ~(size_t)3u;
        if (padded > total - expanded) {
            return false;
        }
        expanded += padded;
        ranges[i] = range;
        previous = tag;
    }
    NtWoffRange meta = {nt_be32(source.data + 24), nt_be32(source.data + 28)};
    uint32_t meta_original = nt_be32(source.data + 32);
    NtWoffRange private = {nt_be32(source.data + 36), nt_be32(source.data + 40)};
    if ((meta.start && (!meta.length || !meta_original || !payload_range(source, header, meta))) ||
        (!meta.start && (meta.length || meta_original)) ||
        (private.start && (!private.length || !payload_range(source, header, private))) ||
        (!private.start && private.length)) {
        return false;
    }
    qsort(ranges, count, sizeof(*ranges), compare_start);
    size_t end = header;
    for (size_t i = 0; i < count; ++i) {
        if (ranges[i].length) {
            if (ranges[i].start < end) {
                return false;
            }
            end = (size_t)ranges[i].start + ranges[i].length;
        }
    }
    if (meta.start) {
        if (meta.start < end) {
            return false;
        }
        end = (size_t)meta.start + meta.length;
    }
    return expanded == total && (!private.start || private.start >= end);
}

static nt_status rebuild_sfnt(nt_font_table_view source, uint8_t *dest, size_t count, size_t total,
                              nt_error *error)
{
    nt_put_be32(dest, nt_be32(source.data + 4));
    nt_put_be16(dest + 4, (uint32_t)count);
    uint32_t power = 1;
    uint32_t log = 0;
    while ((size_t)power * 2 <= count) {
        power *= 2;
        ++log;
    }
    nt_put_be16(dest + 6, power * 16u);
    nt_put_be16(dest + 8, log);
    nt_put_be16(dest + 10, ((uint32_t)count - power) * 16u);

    size_t cursor = 12 + count * 16;
    uint8_t *adjustment = NULL;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *record = source.data + 44 + i * 20;
        uint8_t *entry = dest + 12 + i * 16;
        uint32_t tag = nt_be32(record);
        size_t offset = nt_be32(record + 4);
        size_t encoded = nt_be32(record + 8);
        size_t decoded = nt_be32(record + 12);
        uint32_t checksum = nt_be32(record + 16);
        nt_put_be32(entry, tag);
        nt_put_be32(entry + 4, checksum);
        nt_put_be32(entry + 8, (uint32_t)cursor);
        nt_put_be32(entry + 12, (uint32_t)decoded);
        if (encoded < decoded) {
            size_t written;
            nt_status status = nt_inflate(nt_span_slice(source, offset, encoded), NT_DEFLATE_ZLIB,
                                          dest + cursor, decoded, &written);
            if (status != NT_OK || written != decoded) {
                return nt_font_error(NT_ERR_INVALID_FONT, tag, offset,
                                     "invalid WOFF compressed table", error);
            }
        } else if (decoded) {
            memcpy(dest + cursor, source.data + offset, decoded);
        }
        if (tag == NT_TAG('h', 'e', 'a', 'd')) {
            if (decoded < 12) {
                return nt_font_error(NT_ERR_INVALID_FONT, tag, offset, "truncated WOFF head",
                                     error);
            }
            adjustment = dest + cursor + 8;
            nt_put_be32(adjustment, 0);
        }
        if (sfnt_checksum(dest + cursor, decoded) != checksum) {
            return nt_font_error(NT_ERR_INVALID_FONT, tag, offset, "WOFF table checksum", error);
        }
        cursor += (decoded + 3u) & ~(size_t)3u;
    }
    if (adjustment) {
        nt_put_be32(adjustment, 0xB1B0AFBAu - sfnt_checksum(dest, total));
    }
    return NT_OK;
}

nt_status nt_woff_decode(const nt_allocator *alloc, nt_font_table_view source,
                         nt_font_table_view *out, nt_error *error)
{
    if (source.size < 44 || nt_be32(source.data + 8) != source.size ||
        nt_be16(source.data + 14) != 0) {
        return nt_font_error(NT_ERR_INVALID_FONT, 0, 0, "invalid WOFF header", error);
    }
    size_t count = nt_be16(source.data + 12);
    size_t total = nt_be32(source.data + 16);
    if (!count || count > 4095 || count > (source.size - 44) / 20 || total < 12 + count * 16) {
        return nt_font_error(NT_ERR_INVALID_FONT, 0, 12, "invalid WOFF table count or size", error);
    }
    NtWoffRange *ranges = nt_alloc(alloc, count * sizeof(*ranges), _Alignof(NtWoffRange));
    if (!ranges) {
        return nt_font_error(NT_ERR_OUT_OF_MEMORY, 0, 0, "WOFF directory", error);
    }
    bool valid = validate_blocks(source, ranges, count, total);
    nt_free(alloc, ranges, count * sizeof(*ranges));
    if (!valid) {
        return nt_font_error(NT_ERR_INVALID_FONT, 0, 44, "invalid WOFF table directory", error);
    }
    uint8_t *buffer = nt_calloc(alloc, total, 1, _Alignof(uint32_t));
    if (!buffer) {
        return nt_font_error(NT_ERR_OUT_OF_MEMORY, 0, 0, "WOFF decompressed font", error);
    }
    nt_status status = rebuild_sfnt(source, buffer, count, total, error);
    if (status != NT_OK) {
        nt_free(alloc, buffer, total);
    } else {
        *out = (nt_font_table_view){buffer, total};
    }
    return status;
}
