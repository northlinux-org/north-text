#include "font/nt_woff2.h"

#include "font/nt_brotli.h"
#include "font/nt_font_internal.h"

#include <stdlib.h>
#include <string.h>

#define GLYF NT_TAG('g', 'l', 'y', 'f')
#define LOCA NT_TAG('l', 'o', 'c', 'a')
#define HEAD NT_TAG('h', 'e', 'a', 'd')
#define HMTX NT_TAG('h', 'm', 't', 'x')
#define TTCF NT_TAG('t', 't', 'c', 'f')

typedef struct NtW2Table {
    nt_font_table_view view;
    size_t input_length;
    size_t orig_length;
    size_t output_offset;
    uint32_t tag;
    uint16_t loca_format;
    bool transformed;
    bool restored;
    struct NtW2Table *partner;
} NtW2Table;

typedef struct NtW2Face {
    NtW2Table **tables;
    uint32_t count;
    uint32_t flavor;
} NtW2Face;

typedef struct NtW2Directory {
    NtW2Table *tables;
    NtW2Face *faces;
    uint32_t table_count;
    uint32_t face_count;
    uint32_t collection_version;
    size_t expanded;
} NtW2Directory;

static int compare_tags(const void *a, const void *b)
{
    const NtW2Table *first = *(NtW2Table *const *)a;
    const NtW2Table *second = *(NtW2Table *const *)b;
    return first->tag == second->tag ? 0 : (first->tag < second->tag ? -1 : 1);
}

static bool valid_flavor(uint32_t flavor)
{
    return flavor == 0x10000u || flavor == NT_TAG('O', 'T', 'T', 'O') ||
           flavor == NT_TAG('t', 'r', 'u', 'e');
}

static nt_status read_tables(NtReader *reader, NtW2Directory *dir)
{
    static const char tags[63][5] = {
        "cmap", "head", "hhea", "hmtx", "maxp", "name", "OS/2", "post", "cvt ", "fpgm", "glyf",
        "loca", "prep", "CFF ", "VORG", "EBDT", "EBLC", "gasp", "hdmx", "kern", "LTSH", "PCLT",
        "VDMX", "vhea", "vmtx", "BASE", "GDEF", "GPOS", "GSUB", "EBSC", "JSTF", "MATH", "CBDT",
        "CBLC", "COLR", "CPAL", "SVG ", "sbix", "acnt", "avar", "bdat", "bloc", "bsln", "cvar",
        "fdsc", "feat", "fmtx", "fvar", "gvar", "hsty", "just", "lcar", "mort", "morx", "opbd",
        "prop", "trak", "Zapf", "Silf", "Glat", "Gloc", "Feat", "Sill",
    };
    for (uint32_t i = 0; i < dir->table_count; ++i) {
        const uint8_t *head = nt_read_bytes(reader, 1);
        if (!head)
            return NT_ERR_INVALID_FONT;
        uint32_t flags = *head;
        uint32_t index = flags & 63u;
        uint32_t mode = flags >> 6u;
        const uint8_t *tag_bytes =
            index == 63 ? nt_read_bytes(reader, 4) : (const uint8_t *)tags[index];
        uint32_t length;
        if (!tag_bytes || !nt_read_base128(reader, &length))
            return NT_ERR_INVALID_FONT;
        uint32_t tag = nt_be32(tag_bytes);
        bool glyph_table = tag == GLYF || tag == LOCA;
        bool transformed = glyph_table ? mode != 3 : mode != 0;
        uint32_t expanded = length;
        if (transformed) {
            if (!(glyph_table ? mode == 0 : tag == HMTX && mode == 1))
                return NT_ERR_UNSUPPORTED;
            if (!nt_read_base128(reader, &expanded) || (tag == LOCA && expanded))
                return NT_ERR_INVALID_FONT;
        }
        if (expanded > SIZE_MAX - dir->expanded)
            return NT_ERR_OVERFLOW;
        dir->tables[i] = (NtW2Table){.input_length = expanded,
                                     .orig_length = length,
                                     .tag = tag,
                                     .transformed = transformed,
                                     .restored = !transformed};
        dir->expanded += expanded;
    }
    return NT_OK;
}

static nt_status read_faces(NtReader *reader, NtArena *arena, uint32_t flavor, NtW2Directory *dir)
{
    bool collection = flavor == TTCF;
    dir->face_count = 1;
    if (collection) {
        const uint8_t *version = nt_read_bytes(reader, 4);
        if (!version || !nt_read_255u16(reader, &dir->face_count) || !dir->face_count) {
            return NT_ERR_INVALID_FONT;
        }
        dir->collection_version = nt_be32(version);
        if ((dir->collection_version != 0x10000u && dir->collection_version != 0x20000u) ||
            dir->face_count > (reader->span.size - reader->cursor) / 6)
            return NT_ERR_INVALID_FONT;
    }
    dir->faces = nt_arena_alloc(arena, dir->face_count * sizeof(*dir->faces), _Alignof(NtW2Face));
    if (!dir->faces)
        return nt_arena_last_failure_status(arena);
    for (uint32_t i = 0; i < dir->face_count; ++i) {
        uint32_t count = dir->table_count;
        uint32_t format = flavor;
        if (collection) {
            if (!nt_read_255u16(reader, &count))
                return NT_ERR_INVALID_FONT;
            const uint8_t *format_bytes = nt_read_bytes(reader, 4);
            if (!format_bytes || count > reader->span.size - reader->cursor)
                return NT_ERR_INVALID_FONT;
            format = nt_be32(format_bytes);
        }
        if (!valid_flavor(format) || !count || count > 4095 || count > dir->table_count)
            return NT_ERR_INVALID_FONT;
        NtW2Table **list =
            (NtW2Table **)nt_arena_alloc(arena, count * sizeof(*list), _Alignof(NtW2Table *));
        if (!list)
            return nt_arena_last_failure_status(arena);
        for (uint32_t j = 0; j < count; ++j) {
            uint32_t index = j;
            if (collection && (!nt_read_255u16(reader, &index) || index >= dir->table_count))
                return NT_ERR_INVALID_FONT;
            list[j] = &dir->tables[index];
        }
        qsort((void *)list, count, sizeof(*list), compare_tags);
        for (uint32_t j = 1; j < count; ++j) {
            if (list[j - 1]->tag == list[j]->tag)
                return NT_ERR_INVALID_FONT;
        }
        dir->faces[i] = (NtW2Face){list, count, format};
    }
    return NT_OK;
}

static NtW2Table *find_table(const NtW2Face *face, uint32_t tag)
{
    size_t first = 0;
    size_t end = face->count;
    while (first < end) {
        size_t mid = first + (end - first) / 2;
        NtW2Table *table = face->tables[mid];
        if (table->tag == tag)
            return table;
        if (table->tag < tag)
            first = mid + 1;
        else
            end = mid;
    }
    return NULL;
}

static nt_font_table_view table_view(const NtW2Face *face, uint32_t tag)
{
    const NtW2Table *table = find_table(face, tag);
    return table ? table->view : (nt_font_table_view){0};
}

static bool glyph_xmin(nt_font_table_view glyf, nt_font_table_view loca, size_t glyph,
                       unsigned format, uint32_t *out)
{
    if (!loca.data)
        return false;
    size_t start;
    size_t end;
    if (format) {
        start = nt_be32(loca.data + glyph * 4u);
        end = nt_be32(loca.data + glyph * 4u + 4u);
    } else {
        start = (size_t)nt_be16(loca.data + glyph * 2u) * 2u;
        end = (size_t)nt_be16(loca.data + glyph * 2u + 2u) * 2u;
    }
    if (end < start || end > glyf.size || (end != start && end - start < 10))
        return false;
    *out = end == start ? 0 : nt_be16(glyf.data + start + 2);
    return true;
}

static nt_status restore_hmtx(NtArena *arena, const NtW2Face *face, NtW2Table *metric)
{
    nt_font_table_view head = table_view(face, HEAD);
    nt_font_table_view hhea = table_view(face, NT_TAG('h', 'h', 'e', 'a'));
    nt_font_table_view maxp = table_view(face, NT_TAG('m', 'a', 'x', 'p'));
    nt_font_table_view loca = table_view(face, LOCA);
    nt_font_table_view glyf = table_view(face, GLYF);
    if (head.size < 54 || hhea.size < 36 || maxp.size < 6 || !glyf.data || !metric->view.size ||
        !metric->view.data)
        return NT_ERR_INVALID_FONT;
    uint32_t format = nt_be16(head.data + 50);
    uint32_t count = nt_be16(hhea.data + 34);
    uint32_t glyphs = nt_be16(maxp.data + 4);
    uint32_t flags = metric->view.data[0];
    if (format > 1 || !count || count > glyphs || !flags || flags > 3 ||
        (size_t)(glyphs + 1u) * (format ? 4u : 2u) > loca.size ||
        metric->orig_length != ((size_t)glyphs + count) * 2u)
        return NT_ERR_INVALID_FONT;
    NtReader source = {metric->view, 1};
    const uint8_t *widths = nt_read_bytes(&source, (size_t)count * 2u);
    if (!widths)
        return NT_ERR_INVALID_FONT;
    uint8_t *output = nt_arena_alloc(arena, metric->orig_length, _Alignof(uint16_t));
    if (!output)
        return nt_arena_last_failure_status(arena);
    size_t cursor = 0;
    for (size_t glyph = 0; glyph < glyphs; ++glyph) {
        bool proportional = glyph < count;
        if (proportional) {
            nt_put_be16(output + cursor, nt_be16(widths + 2u * glyph));
            cursor += 2;
        }
        uint32_t lsb;
        if (flags & (proportional ? 1u : 2u)) {
            if (!glyph_xmin(glyf, loca, glyph, format, &lsb))
                return NT_ERR_INVALID_FONT;
        } else {
            const uint8_t *p = nt_read_bytes(&source, 2);
            if (!p)
                return NT_ERR_INVALID_FONT;
            lsb = nt_be16(p);
        }
        nt_put_be16(output + cursor, lsb);
        cursor += 2;
    }
    if (source.cursor != source.span.size)
        return NT_ERR_INVALID_FONT;
    metric->view = (nt_font_table_view){output, cursor};
    metric->restored = true;
    return NT_OK;
}

static nt_status restore_tables(NtArena *arena, NtW2Directory *dir)
{
    for (uint32_t i = 0; i < dir->face_count; ++i) {
        NtW2Face *face = &dir->faces[i];
        NtW2Table *glyf = find_table(face, GLYF);
        NtW2Table *loca = find_table(face, LOCA);
        if ((glyf == NULL) != (loca == NULL))
            return NT_ERR_INVALID_FONT;
        if (glyf) {
            if (glyf->transformed != loca->transformed ||
                (glyf->partner && glyf->partner != loca) ||
                (loca->partner && loca->partner != glyf))
                return NT_ERR_INVALID_FONT;
            glyf->partner = loca;
            loca->partner = glyf;
            if (glyf->transformed) {
                nt_font_table_view head = table_view(face, HEAD);
                nt_font_table_view maxp = table_view(face, NT_TAG('m', 'a', 'x', 'p'));
                if (head.size < 54 || maxp.size < 6)
                    return NT_ERR_INVALID_FONT;
                if (!glyf->restored) {
                    if (glyf->view.size < 8 ||
                        nt_be16(glyf->view.data + 4) != nt_be16(maxp.data + 4))
                        return NT_ERR_INVALID_FONT;
                    nt_status status = nt_woff2_glyf(arena, glyf->view, loca->orig_length,
                                                     &glyf->view, &loca->view, &glyf->loca_format);
                    if (status != NT_OK)
                        return status;
                    glyf->restored = true;
                    loca->restored = true;
                }
                if (nt_be16(head.data + 50) != glyf->loca_format ||
                    loca->view.size !=
                        ((size_t)nt_be16(maxp.data + 4) + 1u) * (glyf->loca_format ? 4u : 2u))
                    return NT_ERR_INVALID_FONT;
            }
        }
        NtW2Table *hmtx = find_table(face, HMTX);
        if (hmtx && !hmtx->restored) {
            nt_status status = restore_hmtx(arena, face, hmtx);
            if (status != NT_OK)
                return status;
        }
    }
    for (uint32_t i = 0; i < dir->table_count; ++i) {
        if (!dir->tables[i].restored)
            return NT_ERR_INVALID_FONT;
    }
    return NT_OK;
}

static uint32_t checksum(nt_font_table_view span)
{
    uint32_t sum = 0;
    for (size_t i = 0; i < span.size; ++i) {
        sum += (uint32_t)span.data[i] << ((3u - (unsigned)(i % 4)) * 8u);
    }
    return sum;
}

static void write_directory(uint8_t *out, const NtW2Face *face, const uint8_t *font)
{
    uint32_t power = 1;
    uint32_t bits = 0;
    while (power * 2u <= face->count) {
        power *= 2u;
        ++bits;
    }
    nt_put_be32(out, face->flavor);
    nt_put_be16(out + 4, face->count);
    nt_put_be16(out + 6, power * 16u);
    nt_put_be16(out + 8, bits);
    nt_put_be16(out + 10, (face->count - power) * 16u);
    for (size_t i = 0; i < face->count; ++i) {
        const NtW2Table *table = face->tables[i];
        uint8_t *entry = out + 12 + 16u * i;
        nt_put_be32(entry, table->tag);
        nt_put_be32(entry + 4,
                    checksum((nt_font_table_view){font + table->output_offset, table->view.size}));
        nt_put_be32(entry + 8, (uint32_t)table->output_offset);
        nt_put_be32(entry + 12, (uint32_t)table->view.size);
    }
}

static nt_status write_sfnt(const nt_allocator *alloc, NtW2Directory *dir, nt_font_table_view *out)
{
    size_t head = dir->collection_version ? 12u + (size_t)dir->face_count * 4u : 0;
    if (dir->collection_version == 0x20000u)
        head += 12;
    size_t size = head;
    for (uint32_t i = 0; i < dir->face_count; ++i) {
        size_t width = 12u + 16u * (size_t)dir->faces[i].count;
        if (width > UINT32_MAX - size)
            return NT_ERR_OVERFLOW;
        size += width;
    }
    for (uint32_t i = 0; i < dir->table_count; ++i) {
        NtW2Table *table = &dir->tables[i];
        if (table->view.size > UINT32_MAX - 3u)
            return NT_ERR_OVERFLOW;
        size_t padded = (table->view.size + 3u) & ~(size_t)3u;
        if (padded > UINT32_MAX - size)
            return NT_ERR_OVERFLOW;
        table->output_offset = size;
        size += padded;
        if (table->tag == HEAD && table->view.size < 12)
            return NT_ERR_INVALID_FONT;
    }
    uint8_t *buffer = nt_calloc(alloc, size, 1, _Alignof(uint32_t));
    if (!buffer)
        return NT_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < dir->table_count; ++i) {
        const NtW2Table *table = &dir->tables[i];
        uint8_t *dest = buffer + table->output_offset;
        memcpy(dest, table->view.data, table->view.size);
        if (table->tag == HEAD)
            nt_put_be32(dest + 8, 0);
    }
    if (dir->collection_version) {
        nt_put_be32(buffer, TTCF);
        nt_put_be32(buffer + 4, dir->collection_version);
        nt_put_be32(buffer + 8, dir->face_count);
    }
    size_t cursor = head;
    for (uint32_t i = 0; i < dir->face_count; ++i) {
        if (dir->collection_version)
            nt_put_be32(buffer + 12 + 4u * (size_t)i, (uint32_t)cursor);
        write_directory(buffer + cursor, &dir->faces[i], buffer);
        cursor += 12 + 16u * (size_t)dir->faces[i].count;
    }
    if (!dir->collection_version) {
        NtW2Table *table = find_table(&dir->faces[0], HEAD);
        if (table)
            nt_put_be32(buffer + table->output_offset + 8,
                        0xB1B0AFBAu - checksum((nt_font_table_view){buffer, size}));
    }
    *out = (nt_font_table_view){buffer, size};
    return NT_OK;
}

static bool trailing_blocks(nt_font_table_view source, size_t compressed_end)
{
    uint32_t meta = nt_be32(source.data + 28);
    uint32_t meta_len = nt_be32(source.data + 32);
    uint32_t meta_orig = nt_be32(source.data + 36);
    uint32_t priv = nt_be32(source.data + 40);
    uint32_t priv_len = nt_be32(source.data + 44);
    if (!meta ? (meta_len || meta_orig)
              : (!meta_len || !meta_orig || meta < compressed_end ||
                 !nt_span_fits(source, meta, meta_len)))
        return false;
    size_t end = meta ? (size_t)meta + meta_len : compressed_end;
    return !priv ? !priv_len : priv_len && priv >= end && nt_span_fits(source, priv, priv_len);
}

static nt_status decode_directory(const nt_allocator *alloc, nt_font_table_view source,
                                  nt_font_table_view *out, NtArena *arena, size_t *position)
{
    NtReader reader = {source, 48};
    NtW2Directory dir = {.table_count = nt_be16(source.data + 12)};
    if (!dir.table_count || dir.table_count > (source.size - 48) / 2)
        return NT_ERR_INVALID_FONT;
    dir.tables = nt_arena_alloc(arena, dir.table_count * sizeof(*dir.tables), _Alignof(NtW2Table));
    if (!dir.tables)
        return nt_arena_last_failure_status(arena);
    nt_status status = read_tables(&reader, &dir);
    if (status == NT_OK)
        status = read_faces(&reader, arena, nt_be32(source.data + 4), &dir);
    *position = reader.cursor;
    if (status != NT_OK)
        return status;
    size_t size = nt_be32(source.data + 20);
    const uint8_t *compressed = nt_read_bytes(&reader, size);
    if (!compressed || !size || !dir.expanded || !trailing_blocks(source, reader.cursor))
        return NT_ERR_INVALID_FONT;
    uint8_t *bytes = nt_arena_alloc(arena, dir.expanded, _Alignof(uint32_t));
    if (!bytes)
        return nt_arena_last_failure_status(arena);
    size_t written;
    status =
        nt_brotli(alloc, (nt_font_table_view){compressed, size}, bytes, dir.expanded, &written);
    if (status != NT_OK)
        return status == NT_ERR_BUFFER_TOO_SMALL ? NT_ERR_INVALID_FONT : status;
    if (written != dir.expanded)
        return NT_ERR_INVALID_FONT;
    size_t offset = 0;
    for (uint32_t i = 0; i < dir.table_count; ++i) {
        size_t length = dir.tables[i].input_length;
        dir.tables[i].view = (nt_font_table_view){bytes + offset, length};
        offset += length;
    }
    status = restore_tables(arena, &dir);
    return status == NT_OK ? write_sfnt(alloc, &dir, out) : status;
}

nt_status nt_woff2_decode(const nt_allocator *alloc, nt_font_table_view source,
                          nt_font_table_view *out, nt_error *error)
{
    if (source.size < 48 || nt_be32(source.data + 8) != source.size ||
        nt_be16(source.data + 14) != 0) {
        return nt_font_error(NT_ERR_INVALID_FONT, 0, 0, "invalid WOFF2 header", error);
    }
    NtArena arena = nt_arena_create(alloc, 0, true);
    size_t position = 48;
    nt_status status = decode_directory(alloc, source, out, &arena, &position);
    nt_arena_destroy(&arena);
    return status == NT_OK ? NT_OK : nt_font_error(status, 0, position, "decoding WOFF2", error);
}
