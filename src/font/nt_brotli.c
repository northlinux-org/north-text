#include "font/nt_brotli.h"

#include "base/nt_arena.h"
#include "font/nt_reader.h"
#include "gen/nt_brotli_dict.inc"

#include <string.h>

#define MAX_ALPHABET 704u
#define MAX_BITS 15u

typedef struct NtBrotliReader {
    NtReader stream;
    uint32_t pending;
    unsigned available;
    bool invalid;
} NtBrotliReader;

typedef struct NtBrotliCode {
    uint16_t count[MAX_BITS + 1u];
    uint16_t symbols[MAX_ALPHABET];
    bool singleton;
} NtBrotliCode;

typedef struct NtBrotliBlock {
    NtBrotliCode types;
    NtBrotliCode sizes;
    uint32_t remaining;
    uint32_t count;
    uint32_t current;
    uint32_t previous;
} NtBrotliBlock;

typedef struct NtBrotliMeta {
    NtBrotliBlock literal;
    NtBrotliBlock command;
    NtBrotliBlock distance;
    NtBrotliCode *literal_codes;
    NtBrotliCode *command_codes;
    NtBrotliCode *distance_codes;
    uint8_t modes[256];
    uint8_t literal_map[256 * 64];
    uint8_t distance_map[256 * 4];
    uint32_t postfix;
    uint32_t direct;
} NtBrotliMeta;

typedef struct NtBrotliOutput {
    uint8_t *bytes;
    size_t cursor;
    size_t end;
    size_t window;
    uint32_t previous[4];
} NtBrotliOutput;

static uint32_t bits(NtBrotliReader *reader, unsigned count)
{
    while (reader->available < count) {
        const uint8_t *next = nt_read_bytes(&reader->stream, 1);
        if (!next) {
            reader->invalid = true;
            return 0;
        }
        reader->pending |= (uint32_t)*next << reader->available;
        reader->available += 8;
    }
    uint32_t value = reader->pending & ((1u << count) - 1u);
    reader->available -= count;
    reader->pending >>= count;
    return value;
}

static bool make_code(NtBrotliCode *code, const uint8_t *lengths, size_t alphabet,
                      bool allow_single)
{
    memset(code->count, 0, sizeof(code->count));
    code->singleton = false;
    size_t nonzero = 0;
    uint32_t space = 0;
    for (size_t i = 0; i < alphabet; ++i) {
        uint32_t n = lengths[i];
        if (n) {
            space += 32768u >> n;
            ++code->count[n];
            ++nonzero;
            if (nonzero == 1)
                code->symbols[0] = (uint16_t)i;
        }
    }
    if (allow_single && nonzero == 1) {
        code->singleton = true;
        return true;
    }
    if (space != 32768u)
        return false;
    uint16_t pos[MAX_BITS + 1u] = {0};
    for (size_t i = 2; i <= MAX_BITS; ++i) {
        pos[i] = (uint16_t)(pos[i - 1] + code->count[i - 1]);
    }
    for (size_t i = 0; i < alphabet; ++i) {
        if (lengths[i])
            code->symbols[pos[lengths[i]]++] = (uint16_t)i;
    }
    return true;
}

static uint32_t symbol(NtBrotliReader *reader, const NtBrotliCode *code)
{
    if (code->singleton)
        return code->symbols[0];
    uint32_t first = 0;
    uint32_t index = 0;
    uint32_t value = 0;
    for (unsigned width = 1; width <= MAX_BITS; ++width) {
        value = (value << 1u) | bits(reader, 1);
        if (reader->invalid)
            break;
        uint32_t count = code->count[width];
        if (value >= first && value - first < count) {
            return code->symbols[index + value - first];
        }
        index += count;
        first = (first + count) << 1u;
    }
    reader->invalid = true;
    return 0;
}

static bool simple_code(NtBrotliReader *reader, NtBrotliCode *code, uint32_t alphabet,
                        uint8_t *lengths)
{
    uint32_t count = 1 + bits(reader, 2);
    unsigned width = 0;
    for (uint32_t n = alphabet - 1; n; n >>= 1u)
        ++width;
    uint32_t entries[4];
    for (uint32_t i = 0; i < count; ++i) {
        entries[i] = bits(reader, width);
        if (reader->invalid || entries[i] >= alphabet || lengths[entries[i]])
            return false;
        lengths[entries[i]] = 2;
    }
    if (count == 1) {
        code->singleton = true;
        code->symbols[0] = (uint16_t)entries[0];
        return true;
    }
    if (count <= 3) {
        lengths[entries[0]] = 1;
        if (count == 2)
            lengths[entries[1]] = 1;
    } else if (bits(reader, 1)) {
        lengths[entries[0]] = 1;
        lengths[entries[2]] = 3;
        lengths[entries[3]] = 3;
    }
    return !reader->invalid && make_code(code, lengths, alphabet, false);
}

static uint32_t length_symbol(NtBrotliReader *reader)
{
    uint32_t n = bits(reader, 2);
    if (n != 3) {
        static const uint8_t values[] = {0, 4, 3};
        return values[n];
    }
    if (!bits(reader, 1))
        return 2;
    return bits(reader, 1) ? 5 : 1;
}

static bool read_code(NtBrotliReader *reader, NtBrotliCode *code, uint32_t alphabet)
{
    uint8_t lengths[MAX_ALPHABET] = {0};
    uint32_t skip = bits(reader, 2);
    if (skip == 1)
        return simple_code(reader, code, alphabet, lengths);
    static const uint8_t order[] = {1, 2, 3, 4, 0, 5, 17, 6, 16, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    uint8_t control[18] = {0};
    uint32_t space = 32;
    for (size_t i = skip; i < sizeof(order) && space && !reader->invalid; ++i) {
        uint32_t length = length_symbol(reader);
        if (length) {
            uint32_t use = 32u >> length;
            if (use > space)
                return false;
            control[order[i]] = (uint8_t)length;
            space -= use;
        }
    }
    NtBrotliCode tree;
    if (reader->invalid || !make_code(&tree, control, sizeof(control), true))
        return false;
    space = 32768;
    uint32_t position = 0;
    uint32_t previous = 8;
    uint32_t last = 0;
    uint32_t repeated = 0;
    while (position < alphabet && space) {
        uint32_t value = symbol(reader, &tree);
        if (reader->invalid)
            return false;
        uint32_t count = 1;
        uint32_t length = value;
        if (value < 16) {
            if (value)
                previous = value;
        } else {
            unsigned extra = value == 16 ? 2 : 3;
            uint32_t old = last == value ? repeated : 0;
            repeated = bits(reader, extra) + 3;
            if (old)
                repeated += (old - 2u) << extra;
            count = repeated - old;
            length = value == 16 ? previous : 0;
        }
        uint32_t use = length ? (32768u >> length) * count : 0;
        if (reader->invalid || count > alphabet - position || use > space)
            return false;
        memset(lengths + position, (int)length, count);
        position += count;
        space -= use;
        last = value;
    }
    return !space && make_code(code, lengths, alphabet, false);
}

static uint32_t variable_count(NtBrotliReader *reader)
{
    if (!bits(reader, 1))
        return 1;
    unsigned extra = bits(reader, 3);
    return 1u + (1u << extra) + bits(reader, extra);
}

static uint32_t block_size(NtBrotliReader *reader, const NtBrotliCode *tree)
{
    static const uint16_t base[] = {1,   5,   9,   13,   17,   25,   33,   41,   49,
                                    65,  81,  97,  113,  145,  177,  209,  241,  305,
                                    369, 497, 753, 1265, 2289, 4337, 8433, 16625};
    static const uint8_t extra[] = {2, 2, 2, 2, 3, 3, 3, 3, 4,  4,  4,  4,  5,
                                    5, 5, 5, 6, 6, 7, 8, 9, 10, 11, 12, 13, 24};
    uint32_t n = symbol(reader, tree);
    return base[n] + bits(reader, extra[n]);
}

static bool block_header(NtBrotliReader *reader, NtBrotliBlock *block)
{
    block->count = variable_count(reader);
    block->current = 0;
    block->previous = 1;
    block->remaining = 0;
    if (block->count > 1) {
        if (!read_code(reader, &block->types, block->count + 2) ||
            !read_code(reader, &block->sizes, 26))
            return false;
        block->remaining = block_size(reader, &block->sizes);
    }
    return !reader->invalid;
}

static uint32_t block_type(NtBrotliReader *reader, NtBrotliBlock *block)
{
    if (block->count <= 1)
        return 0;
    if (!block->remaining) {
        uint32_t code = symbol(reader, &block->types);
        uint32_t next = code == 0 ? block->previous : (code == 1 ? block->current + 1 : code - 2);
        block->previous = block->current;
        block->current = next % block->count;
        block->remaining = block_size(reader, &block->sizes);
    }
    --block->remaining;
    return block->current;
}

static bool context_map(NtBrotliReader *reader, uint8_t *map, size_t size, uint32_t trees)
{
    if (!trees || trees > 256)
        return false;
    if (trees == 1) {
        memset(map, 0, size);
        return !reader->invalid;
    }
    uint32_t rle = bits(reader, 1) ? 1u + bits(reader, 4) : 0;
    NtBrotliCode code;
    if (!read_code(reader, &code, trees + rle))
        return false;
    size_t i = 0;
    while (i < size) {
        uint32_t value = symbol(reader, &code);
        if (reader->invalid)
            return false;
        if (!value || value > rle) {
            map[i++] = value ? (uint8_t)(value - rle) : 0;
        } else {
            size_t repeat = (1u << value) + bits(reader, value);
            if (reader->invalid || repeat > size - i)
                return false;
            memset(map + i, 0, repeat);
            i += repeat;
        }
    }
    if (bits(reader, 1)) {
        uint8_t mtf[256] = {0};
        for (uint32_t j = 0; j < trees; ++j)
            mtf[j] = (uint8_t)j;
        for (size_t j = 0; j < size; ++j) {
            uint8_t index = map[j];
            uint8_t value = mtf[index];
            map[j] = value;
            memmove(mtf + 1, mtf, index);
            mtf[0] = value;
        }
    }
    return !reader->invalid;
}

static nt_status meta_codes(NtBrotliReader *reader, NtBrotliMeta *meta, NtArena *arena)
{
    if (!block_header(reader, &meta->literal) || !block_header(reader, &meta->command) ||
        !block_header(reader, &meta->distance))
        return NT_ERR_INVALID_FONT;
    meta->postfix = bits(reader, 2);
    meta->direct = bits(reader, 4) << meta->postfix;
    for (uint32_t i = 0; i < meta->literal.count; ++i) {
        meta->modes[i] = (uint8_t)bits(reader, 2);
    }
    uint32_t literals = variable_count(reader);
    if (!context_map(reader, meta->literal_map, (size_t)meta->literal.count * 64u, literals))
        return NT_ERR_INVALID_FONT;
    uint32_t distances = variable_count(reader);
    if (!context_map(reader, meta->distance_map, (size_t)meta->distance.count * 4u, distances))
        return NT_ERR_INVALID_FONT;
    meta->literal_codes =
        nt_arena_alloc(arena, literals * sizeof(NtBrotliCode), _Alignof(NtBrotliCode));
    meta->command_codes =
        nt_arena_alloc(arena, meta->command.count * sizeof(NtBrotliCode), _Alignof(NtBrotliCode));
    meta->distance_codes =
        nt_arena_alloc(arena, distances * sizeof(NtBrotliCode), _Alignof(NtBrotliCode));
    if (!meta->literal_codes || !meta->command_codes || !meta->distance_codes)
        return nt_arena_last_failure_status(arena);
    struct {
        NtBrotliCode *codes;
        uint32_t count;
        uint32_t alphabet;
    } groups[] = {
        {meta->literal_codes, literals, 256},
        {meta->command_codes, meta->command.count, 704},
        {meta->distance_codes, distances, 16u + meta->direct + (48u << meta->postfix)},
    };
    for (size_t g = 0; g < sizeof(groups) / sizeof(groups[0]); ++g) {
        for (uint32_t i = 0; i < groups[g].count; ++i) {
            if (!read_code(reader, &groups[g].codes[i], groups[g].alphabet))
                return NT_ERR_INVALID_FONT;
        }
    }
    return NT_OK;
}

static uint32_t literal_context(const NtBrotliOutput *out, uint8_t mode)
{
    uint32_t p1 = out->cursor ? out->bytes[out->cursor - 1] : 0;
    uint32_t p2 = out->cursor > 1 ? out->bytes[out->cursor - 2] : 0;
    if (mode == 0)
        return p1 & 63u;
    if (mode == 1)
        return p1 >> 2u;
    if (mode == 2)
        return (uint32_t)brotli_context_0[p1] | brotli_context_1[p2];
    return ((uint32_t)brotli_context_2[p1] << 3u) | brotli_context_2[p2];
}

static void command_lengths(NtBrotliReader *reader, uint32_t code, size_t *insert, size_t *copy)
{
    static const uint8_t iblock[] = {0, 0, 0, 0, 8, 8, 0, 16, 8, 16, 16};
    static const uint8_t cblock[] = {0, 8, 0, 8, 0, 8, 16, 0, 16, 8, 16};
    static const uint8_t iextra[] = {0, 0, 0, 0, 0, 0, 1, 1, 2,  2,  3,  3,
                                     4, 4, 5, 5, 6, 7, 8, 9, 10, 12, 14, 24};
    static const uint8_t cextra[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2,  2,
                                     3, 3, 4, 4, 5, 5, 6, 7, 8, 9, 10, 24};
    static const uint16_t ibase[] = {0,  1,  2,  3,  4,   5,   6,   8,   10,   14,   18,   26,
                                     34, 50, 66, 98, 130, 194, 322, 578, 1090, 2114, 6210, 22594};
    static const uint16_t cbase[] = {2,  3,  4,  5,  6,  7,   8,   9,   10,  12,  14,   18,
                                     22, 30, 38, 54, 70, 102, 134, 198, 326, 582, 1094, 2118};
    uint32_t i = iblock[code >> 6u] + ((code >> 3u) & 7u);
    uint32_t c = cblock[code >> 6u] + (code & 7u);
    *insert = ibase[i] + bits(reader, iextra[i]);
    *copy = cbase[c] + bits(reader, cextra[c]);
}

static uint32_t backward_distance(NtBrotliReader *reader, const NtBrotliMeta *meta,
                                  const NtBrotliOutput *out, uint32_t code)
{
    if (code < 4)
        return out->previous[code];
    if (code < 16) {
        uint32_t base = out->previous[code >= 10 ? 1 : 0];
        uint32_t step = (code >= 10 ? code - 10u : code - 4u) / 2u + 1u;
        if (code & 1u)
            return base + step;
        return base > step ? base - step : 0;
    }
    code -= 16;
    if (code < meta->direct)
        return code + 1;
    code -= meta->direct;
    uint32_t low = code & ((1u << meta->postfix) - 1u);
    uint32_t high = code >> meta->postfix;
    uint32_t extra = 1u + (high >> 1u);
    uint32_t offset = ((2u + (high & 1u)) << extra) - 4u;
    return ((offset + bits(reader, extra)) << meta->postfix) + low + meta->direct + 1u;
}

static size_t uppercase(uint8_t *word, size_t length)
{
    if (word[0] < 192) {
        if (word[0] >= 'a' && word[0] <= 'z')
            word[0] ^= 32u;
        return 1;
    }
    if (word[0] < 224) {
        if (length > 1)
            word[1] ^= 32u;
        return 2;
    }
    if (length > 2)
        word[2] ^= 5u;
    return 3;
}

static bool dictionary_copy(NtBrotliOutput *out, uint32_t id, size_t length)
{
    static const uint8_t word_bits[] = {0, 0, 0, 0, 10, 10, 11, 11, 10, 10, 10, 10, 10,
                                        9, 9, 8, 7, 7,  8,  7,  7,  6,  6,  5,  5};
    static const uint32_t offsets[] = {0,      0,      0,      0,      0,      4096,   9216,
                                       21504,  35840,  44032,  53248,  63488,  74752,  87040,
                                       93696,  100864, 104704, 106752, 108928, 113536, 115968,
                                       118528, 119872, 121280, 122016};
    if (length < 4 || length > 24)
        return false;
    uint32_t shift = word_bits[length];
    uint32_t transform = id >> shift;
    if (transform >= sizeof(brotli_transform_offsets) / sizeof(brotli_transform_offsets[0]))
        return false;
    const uint8_t *word =
        brotli_dictionary + offsets[length] + length * (id & ((1u << shift) - 1u));
    const uint8_t *prefix = brotli_transforms + brotli_transform_offsets[transform];
    size_t before = strlen((const char *)prefix);
    uint32_t op = prefix[before + 1];
    const uint8_t *suffix = prefix + before + 2;
    size_t after = strlen((const char *)suffix);
    if (op >= 3 && op <= 11) {
        size_t omit = op - 2u;
        omit = omit < length ? omit : length;
        word += omit;
        length -= omit;
    } else if (op >= 12) {
        size_t omit = op - 11u;
        length -= omit < length ? omit : length;
    }
    size_t size = before + length + after;
    if (size > out->end - out->cursor)
        return false;
    uint8_t *dest = out->bytes + out->cursor;
    memcpy(dest, prefix, before);
    memcpy(dest + before, word, length);
    memcpy(dest + before + length, suffix, after);
    if (op == 1 && length) {
        (void)uppercase(dest + before, length);
    } else if (op == 2) {
        for (size_t i = 0; i < length;)
            i += uppercase(dest + before + i, length - i);
    }
    out->cursor += size;
    return true;
}

static nt_status decode_meta(NtBrotliReader *reader, NtBrotliMeta *meta, NtBrotliOutput *out)
{
    while (out->cursor < out->end) {
        size_t old_cursor = reader->stream.cursor;
        unsigned old_bits = reader->available;
        size_t old_output = out->cursor;
        uint32_t type = block_type(reader, &meta->command);
        uint32_t code = symbol(reader, &meta->command_codes[type]);
        size_t insert;
        size_t copy;
        command_lengths(reader, code, &insert, &copy);
        if (reader->invalid || insert > out->end - out->cursor)
            return NT_ERR_INVALID_FONT;
        for (size_t i = 0; i < insert; ++i) {
            type = block_type(reader, &meta->literal);
            uint32_t context = literal_context(out, meta->modes[type]);
            uint8_t tree = meta->literal_map[type * 64u + context];
            uint32_t byte = symbol(reader, &meta->literal_codes[tree]);
            if (reader->invalid)
                return NT_ERR_INVALID_FONT;
            out->bytes[out->cursor++] = (uint8_t)byte;
        }
        if (out->cursor == out->end)
            break;
        uint32_t distance_code = 0;
        if (code >= 128) {
            type = block_type(reader, &meta->distance);
            size_t context = copy < 5 ? copy - 2 : 3;
            uint8_t tree = meta->distance_map[(size_t)type * 4u + context];
            distance_code = symbol(reader, &meta->distance_codes[tree]);
        }
        uint32_t distance = backward_distance(reader, meta, out, distance_code);
        if (!distance || reader->invalid)
            return NT_ERR_INVALID_FONT;
        size_t maximum = out->cursor < out->window ? out->cursor : out->window;
        if (distance > maximum) {
            if (!dictionary_copy(out, (uint32_t)(distance - maximum - 1), copy))
                return NT_ERR_INVALID_FONT;
        } else {
            if (copy > out->end - out->cursor)
                return NT_ERR_INVALID_FONT;
            if (distance_code) {
                out->previous[3] = out->previous[2];
                out->previous[2] = out->previous[1];
                out->previous[1] = out->previous[0];
                out->previous[0] = distance;
            }
            for (size_t i = 0; i < copy; ++i) {
                size_t position = out->cursor;
                out->bytes[position] = out->bytes[position - distance];
                ++out->cursor;
            }
        }
        if (old_output == out->cursor && old_cursor == reader->stream.cursor &&
            old_bits == reader->available) {
            return NT_ERR_INVALID_FONT;
        }
    }
    return NT_OK;
}

static unsigned window_bits(NtBrotliReader *reader)
{
    if (!bits(reader, 1))
        return 16;
    uint32_t n = bits(reader, 3);
    if (n)
        return 17u + n;
    n = bits(reader, 3);
    if (n == 1)
        reader->invalid = true;
    return n ? 8u + n : 17u;
}

static bool byte_align(NtBrotliReader *reader)
{
    return bits(reader, reader->available % 8u) == 0 && !reader->invalid;
}

static nt_status brotli_stream(NtBrotliReader *reader, NtArena *arena, uint8_t *out, size_t cap,
                               size_t *written)
{
    unsigned window = window_bits(reader);
    if (reader->invalid)
        return NT_ERR_INVALID_FONT;
    NtBrotliOutput output = {
        .bytes = out, .window = ((size_t)1u << window) - 16u, .previous = {4, 11, 15, 16}};
    bool last;
    do {
        last = bits(reader, 1) != 0;
        if (last && bits(reader, 1))
            break;
        unsigned nibbles = 4u + bits(reader, 2);
        if (nibbles == 7) {
            if (bits(reader, 1))
                return NT_ERR_INVALID_FONT;
            unsigned width = bits(reader, 2);
            uint32_t length = bits(reader, width * 8u);
            if ((width > 1 && length < (1u << ((width - 1u) * 8u))) || !byte_align(reader) ||
                !nt_read_bytes(&reader->stream, width ? (size_t)length + 1 : 0))
                return NT_ERR_INVALID_FONT;
            continue;
        }
        uint32_t length = bits(reader, nibbles * 4u);
        bool stored = !last && bits(reader, 1);
        if (reader->invalid || (nibbles > 4 && length < (1u << ((nibbles - 1u) * 4u))))
            return NT_ERR_INVALID_FONT;
        size_t size = (size_t)length + 1;
        if (size > cap - output.cursor)
            return NT_ERR_BUFFER_TOO_SMALL;
        output.end = output.cursor + size;
        if (stored) {
            if (!byte_align(reader))
                return NT_ERR_INVALID_FONT;
            const uint8_t *bytes = nt_read_bytes(&reader->stream, size);
            if (!bytes)
                return NT_ERR_INVALID_FONT;
            memcpy(out + output.cursor, bytes, size);
            output.cursor = output.end;
        } else {
            NtArenaTemp checkpoint = nt_arena_temp_begin(arena);
            NtBrotliMeta *meta = nt_arena_push_type(arena, NtBrotliMeta);
            if (!meta)
                return nt_arena_last_failure_status(arena);
            nt_status status = meta_codes(reader, meta, arena);
            if (status == NT_OK)
                status = decode_meta(reader, meta, &output);
            nt_arena_temp_end(checkpoint);
            if (status != NT_OK)
                return status;
        }
    } while (!last);
    if (!byte_align(reader) || reader->stream.cursor != reader->stream.span.size)
        return NT_ERR_INVALID_FONT;
    *written = output.cursor;
    return NT_OK;
}

nt_status nt_brotli(const nt_allocator *alloc, nt_font_table_view source, uint8_t *out, size_t cap,
                    size_t *written)
{
    if (!written || !source.data || (!out && cap))
        return NT_ERR_INVALID_ARGUMENT;
    *written = 0;
    NtBrotliReader reader = {.stream = {source, 0}};
    NtArena arena = nt_arena_create(alloc, 0, true);
    nt_status status = brotli_stream(&reader, &arena, out, cap, written);
    nt_arena_destroy(&arena);
    return status;
}
