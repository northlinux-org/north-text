#include "font/nt_inflate.h"

#include "font/nt_reader.h"

#include <string.h>

#define MAX_CODE_BITS 15u

typedef struct NtBitReader {
    NtReader stream;
    uint32_t pending;
    unsigned bits;
    bool truncated;
} NtBitReader;

typedef struct NtHuffman {
    uint16_t count[MAX_CODE_BITS + 1u];
    uint16_t symbols[288];
} NtHuffman;

static uint32_t read_bits(NtBitReader *bits, unsigned count)
{
    while (bits->bits < count) {
        const uint8_t *next = nt_read_bytes(&bits->stream, 1);
        if (!next) {
            bits->truncated = true;
            return 0;
        }
        bits->pending |= (uint32_t)*next << bits->bits;
        bits->bits += 8;
    }
    uint32_t value = bits->pending & ((1u << count) - 1u);
    bits->pending >>= count;
    bits->bits -= count;
    return value;
}

static bool build_codes(NtHuffman *table, const uint8_t *lengths, size_t count, bool full_tree)
{
    *table = (NtHuffman){0};
    for (size_t i = 0; i < count; ++i) {
        if (lengths[i] > MAX_CODE_BITS) {
            return false;
        }
        ++table->count[lengths[i]];
    }
    uint16_t next[MAX_CODE_BITS + 1u] = {0};
    int32_t available = 1;
    for (unsigned i = 1; i <= MAX_CODE_BITS; ++i) {
        available = available * 2 - table->count[i];
        if (available < 0) {
            return false;
        }
        if (i < MAX_CODE_BITS) {
            next[i + 1] = (uint16_t)(next[i] + table->count[i]);
        }
    }
    if (available && (full_tree || (table->count[0] != count &&
                                    (size_t)table->count[0] + table->count[1] != count))) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        unsigned length = lengths[i];
        if (length) {
            table->symbols[next[length]++] = (uint16_t)i;
        }
    }
    return true;
}

static int read_code(NtBitReader *bits, const NtHuffman *table)
{
    uint32_t code = 0;
    uint32_t first = 0;
    size_t index = 0;
    for (unsigned len = 1; len <= MAX_CODE_BITS; ++len) {
        code = (code << 1u) | read_bits(bits, 1);
        if (bits->truncated) {
            return -1;
        }
        uint32_t count = table->count[len];
        if (code >= first && code - first < count) {
            return table->symbols[index + code - first];
        }
        index += count;
        first = (first + count) << 1u;
    }
    return -1;
}

static bool fixed_codes(NtHuffman *literals, NtHuffman *distances)
{
    uint8_t lengths[288];
    for (size_t i = 0; i < sizeof(lengths); ++i) {
        lengths[i] = i < 144 ? 8 : (i < 256 ? 9 : (i < 280 ? 7 : 8));
    }
    bool valid = build_codes(literals, lengths, sizeof(lengths), true);
    memset(lengths, 5, 32);
    return build_codes(distances, lengths, 32, true) && valid;
}

static bool dynamic_codes(NtBitReader *bits, NtHuffman *literals, NtHuffman *distances)
{
    static const unsigned order[] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                     11, 4,  12, 3, 13, 2, 14, 1, 15};
    size_t nl = 257u + read_bits(bits, 5);
    size_t nd = 1u + read_bits(bits, 5);
    size_t nc = 4u + read_bits(bits, 4);
    uint8_t code_lengths[19] = {0};
    for (size_t i = 0; i < nc; ++i) {
        code_lengths[order[i]] = (uint8_t)read_bits(bits, 3);
    }
    NtHuffman codes;
    if (bits->truncated || nl > 286 || !build_codes(&codes, code_lengths, 19, true)) {
        return false;
    }
    uint8_t lengths[318];
    size_t i = 0;
    while (i < nl + nd) {
        int code = read_code(bits, &codes);
        if (code < 0) {
            return false;
        }
        if (code <= 15) {
            lengths[i++] = (uint8_t)code;
            continue;
        }
        if (code == 16 && !i) {
            return false;
        }
        unsigned extra = code == 16 ? 2u : (code == 17 ? 3u : 7u);
        size_t repeats = (code == 18 ? 11u : 3u) + read_bits(bits, extra);
        if (bits->truncated || repeats > nl + nd - i) {
            return false;
        }
        uint8_t value = code == 16 ? lengths[i - 1] : 0;
        memset(lengths + i, value, repeats);
        i += repeats;
    }
    return lengths[256] && build_codes(literals, lengths, nl, false) &&
           build_codes(distances, lengths + nl, nd, false);
}

static nt_status coded_block(NtBitReader *bits, bool dynamic, uint8_t *out, size_t cap,
                             size_t window, size_t *cursor)
{
    static const uint16_t length_base[] = {3,  4,  5,  6,   7,   8,   9,   10,  11, 13,
                                           15, 17, 19, 23,  27,  31,  35,  43,  51, 59,
                                           67, 83, 99, 115, 131, 163, 195, 227, 258};
    NtHuffman literals;
    NtHuffman distances;
    if (!(dynamic ? dynamic_codes(bits, &literals, &distances)
                  : fixed_codes(&literals, &distances))) {
        return NT_ERR_INVALID_FONT;
    }
    for (;;) {
        int code = read_code(bits, &literals);
        if (code < 0 || code > 285) {
            return NT_ERR_INVALID_FONT;
        }
        if (code == 256) {
            return NT_OK;
        }
        if (code < 256) {
            if (*cursor == cap) {
                return NT_ERR_BUFFER_TOO_SMALL;
            }
            out[(*cursor)++] = (uint8_t)code;
            continue;
        }
        unsigned lc = (unsigned)code - 257u;
        unsigned extra = lc < 8 || lc == 28 ? 0 : (lc - 4u) / 4u;
        size_t length = length_base[lc] + read_bits(bits, extra);
        int dc = read_code(bits, &distances);
        if (dc < 0 || dc >= 30) {
            return NT_ERR_INVALID_FONT;
        }
        unsigned d = (unsigned)dc;
        extra = d < 4 ? 0 : d / 2u - 1u;
        size_t distance = (d < 4 ? d : ((2u | (d & 1u)) << extra)) + 1u + read_bits(bits, extra);
        if (bits->truncated || distance > *cursor || distance > window) {
            return NT_ERR_INVALID_FONT;
        }
        if (length > cap - *cursor) {
            return NT_ERR_BUFFER_TOO_SMALL;
        }
        for (size_t i = 0; i < length; ++i) {
            size_t position = *cursor;
            out[position] = out[position - distance];
            *cursor = position + 1;
        }
    }
}

static nt_status deflate(nt_font_table_view source, uint8_t *out, size_t cap, size_t window,
                         size_t *consumed, size_t *written)
{
    NtBitReader bits = {.stream = {source, 0}};
    size_t cursor = 0;
    uint32_t final;
    do {
        final = read_bits(&bits, 1);
        uint32_t type = read_bits(&bits, 2);
        if (bits.truncated || type == 3) {
            return NT_ERR_INVALID_FONT;
        }
        if (type != 0) {
            nt_status status = coded_block(&bits, type == 2, out, cap, window, &cursor);
            if (status != NT_OK) {
                return status;
            }
            continue;
        }
        bits.bits = 0;
        bits.pending = 0;
        const uint8_t *lengths = nt_read_bytes(&bits.stream, 4);
        if (!lengths) {
            return NT_ERR_INVALID_FONT;
        }
        uint32_t len = (uint32_t)lengths[0] | ((uint32_t)lengths[1] << 8u);
        uint32_t complement = (uint32_t)lengths[2] | ((uint32_t)lengths[3] << 8u);
        const uint8_t *bytes = nt_read_bytes(&bits.stream, len);
        if ((len ^ complement) != 0xFFFFu || !bytes) {
            return NT_ERR_INVALID_FONT;
        }
        if (len > cap - cursor) {
            return NT_ERR_BUFFER_TOO_SMALL;
        }
        if (len) {
            memcpy(out + cursor, bytes, len);
        }
        cursor += len;
    } while (!final);
    *consumed = bits.stream.cursor;
    *written = cursor;
    return NT_OK;
}

static uint32_t adler32(const uint8_t *data, size_t size)
{
    uint32_t a = 1;
    uint32_t b = 0;
    for (size_t i = 0; i < size; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16u) | a;
}

static uint32_t crc32(const uint8_t *data, size_t size)
{
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1u) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
        }
    }
    return ~crc;
}

static uint32_t le32(const uint8_t *p)
{
    return ((uint32_t)p[3] << 24u) | ((uint32_t)p[2] << 16u) | ((uint32_t)p[1] << 8u) | p[0];
}

static bool skip_gzip_header(NtReader *reader)
{
    const uint8_t *header = nt_read_bytes(reader, 10);
    if (!header || header[0] != 0x1Fu || header[1] != 0x8Bu || header[2] != 8u ||
        ((uint32_t)header[3] & 0xE0u)) {
        return false;
    }
    uint32_t flags = header[3];
    if (flags & 4u) {
        const uint8_t *len = nt_read_bytes(reader, 2);
        if (!len || !nt_read_bytes(reader, (uint32_t)len[0] | ((uint32_t)len[1] << 8u))) {
            return false;
        }
    }
    for (uint32_t flag = 8; flag <= 16; flag *= 2) {
        if (flags & flag) {
            const uint8_t *byte;
            do {
                byte = nt_read_bytes(reader, 1);
                if (!byte) {
                    return false;
                }
            } while (*byte);
        }
    }
    if (flags & 2u) {
        uint32_t want = crc32(reader->span.data, reader->cursor) & 0xFFFFu;
        const uint8_t *check = nt_read_bytes(reader, 2);
        if (!check || want != ((uint32_t)check[0] | ((uint32_t)check[1] << 8u))) {
            return false;
        }
    }
    return true;
}

static nt_status gzip_members(nt_font_table_view source, uint8_t *out, size_t cap, size_t *written)
{
    size_t total = 0;
    do {
        NtReader header = {source, 0};
        if (!skip_gzip_header(&header)) {
            return NT_ERR_INVALID_FONT;
        }
        size_t consumed;
        size_t member_size;
        uint8_t *dest = out ? out + total : NULL;
        nt_status status = deflate(nt_span_tail(source, header.cursor), dest, cap - total, 32768,
                                   &consumed, &member_size);
        if (status != NT_OK) {
            return status;
        }
        size_t end = header.cursor + consumed;
        if (!nt_span_fits(source, end, 8) || crc32(dest, member_size) != le32(source.data + end) ||
            (uint32_t)member_size != le32(source.data + end + 4)) {
            return NT_ERR_INVALID_FONT;
        }
        source = nt_span_tail(source, end + 8);
        total += member_size;
    } while (source.size);
    *written = total;
    return NT_OK;
}

nt_status nt_inflate(nt_font_table_view source, NtDeflateFormat format, uint8_t *out, size_t cap,
                     size_t *written)
{
    if (!written || !source.data || (!out && cap)) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    uint8_t empty;
    if (!out) {
        out = &empty;
    }
    *written = 0;
    if (format == NT_DEFLATE_GZIP) {
        return gzip_members(source, out, cap, written);
    }
    size_t window = 32768;
    uint32_t checksum = 0;
    if (format == NT_DEFLATE_ZLIB) {
        if (source.size < 6 || ((uint32_t)source.data[0] & 15u) != 8u || source.data[0] > 0x78u ||
            nt_be16(source.data) % 31u != 0 || ((uint32_t)source.data[1] & 32u)) {
            return NT_ERR_INVALID_FONT;
        }
        window = (size_t)1u << (((uint32_t)source.data[0] >> 4u) + 8u);
        checksum = nt_be32(source.data + source.size - 4);
        source = nt_span_slice(source, 2, source.size - 6);
    } else if (format != NT_DEFLATE_RAW) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    size_t consumed;
    size_t output_size;
    nt_status status = deflate(source, out, cap, window, &consumed, &output_size);
    if (status == NT_OK) {
        if (consumed != source.size ||
            (format == NT_DEFLATE_ZLIB && checksum != adler32(out, output_size))) {
            return NT_ERR_INVALID_FONT;
        }
        *written = output_size;
    }
    return status;
}
