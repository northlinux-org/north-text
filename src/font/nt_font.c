#include "base/nt_context_internal.h"
#include "font/nt_font_internal.h"
#include "font/nt_woff2.h"
#include "nt_unicode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool sfnt_flavor(uint32_t value)
{
    return value == 0x10000u || value == NT_TAG('t', 'r', 'u', 'e') ||
           value == NT_TAG('O', 'T', 'T', 'O');
}

static size_t face_offset(const nt_font *font, uint32_t index)
{
    if (nt_be32(font->blob.data) == NT_TAG('t', 't', 'c', 'f')) {
        return nt_be32(font->blob.data + 12 + (size_t)index * 4);
    }
    return 0;
}

typedef struct NtTableRange {
    size_t start;
    size_t end;
} NtTableRange;

static int compare_ranges(const void *first, const void *second)
{
    const NtTableRange *a = first;
    const NtTableRange *b = second;
    return a->start == b->start ? 0 : (a->start < b->start ? -1 : 1);
}

static nt_font_table_view sfnt_records(nt_font_table_view blob, size_t offset)
{
    nt_font_table_view header = nt_span_slice(blob, offset, 12);
    if (!header.data || !sfnt_flavor(nt_be32(header.data))) {
        return (nt_font_table_view){0};
    }
    return nt_span_slice(blob, offset + 12, (size_t)nt_be16(header.data + 4) * 16);
}

static nt_status validate_directory(const nt_font *font, size_t offset, nt_error *error)
{
    nt_font_table_view records = sfnt_records(font->blob, offset);
    size_t count = records.size / 16;
    if (!count) {
        return nt_font_error(NT_ERR_INVALID_FONT, 0, offset, "invalid sfnt directory", error);
    }
    NtTableRange *ranges =
        nt_alloc(&font->allocator, count * sizeof(*ranges), _Alignof(NtTableRange));
    if (!ranges) {
        return nt_font_error(NT_ERR_OUT_OF_MEMORY, 0, offset, "sfnt directory", error);
    }
    nt_status status = NT_OK;
    uint32_t previous = 0;
    size_t used = 0;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *record = records.data + i * 16;
        uint32_t tag = nt_be32(record);
        size_t start = nt_be32(record + 8);
        size_t length = nt_be32(record + 12);
        if ((i && tag <= previous) || !nt_span_fits(font->blob, start, length) ||
            (length &&
             (start < 12 || (start < offset + 12 + records.size && start + length > offset)))) {
            status = nt_font_error(NT_ERR_INVALID_FONT, tag, offset + 12 + i * 16,
                                   "invalid sfnt table record", error);
            break;
        }
        previous = tag;
        if (length) {
            ranges[used++] = (NtTableRange){start, start + length};
        }
    }
    if (status == NT_OK) {
        qsort(ranges, used, sizeof(*ranges), compare_ranges);
        for (size_t i = 1; i < used; ++i) {
            if (ranges[i].start < ranges[i - 1].end) {
                status = nt_font_error(NT_ERR_INVALID_FONT, 0, ranges[i].start,
                                       "overlapping sfnt tables", error);
                break;
            }
        }
    }
    nt_free(&font->allocator, ranges, count * sizeof(*ranges));
    return status;
}

static nt_status discover_faces(nt_font *font, nt_error *error)
{
    nt_font_table_view blob = font->blob;
    if (blob.size < 12) {
        return nt_font_error(NT_ERR_INVALID_FONT, 0, blob.size, "truncated font header", error);
    }
    const uint32_t signature = nt_be32(blob.data);
    bool collection = signature == NT_TAG('t', 't', 'c', 'f');
    font->face_count = 1;
    if (collection) {
        uint32_t version = nt_be32(blob.data + 4);
        font->face_count = nt_be32(blob.data + 8);
        size_t extra = version == 0x20000u ? 12 : 0;
        if ((version != 0x10000u && version != 0x20000u) || blob.size < 12 + extra ||
            !font->face_count || font->face_count > (blob.size - 12 - extra) / 4) {
            return nt_font_error(NT_ERR_INVALID_FONT, 0, 4, "invalid collection header", error);
        }
    }
    bool cff = false;
    for (uint32_t i = 0; i < font->face_count; ++i) {
        size_t offset = face_offset(font, i);
        nt_status status = validate_directory(font, offset, error);
        if (status != NT_OK) {
            return status;
        }
        cff = cff || nt_be32(blob.data + offset) == NT_TAG('O', 'T', 'T', 'O');
    }
    font->format = collection ? (cff ? NT_FONT_FORMAT_OTC : NT_FONT_FORMAT_TTC)
                              : (cff ? NT_FONT_FORMAT_OTF : NT_FONT_FORMAT_TTF);
    return NT_OK;
}

static nt_status load_font(nt_context *ctx, nt_font_table_view blob, nt_memory_release_fn release,
                           void *user, bool take_allocation, nt_font **out, nt_error *error)
{
    nt_allocator alloc = nt_allocator_resolve(ctx ? &ctx->allocator : NULL);
    nt_font *font = nt_alloc(&alloc, sizeof(*font), _Alignof(nt_font));
    if (!font) {
        if (release) {
            release(user, blob.data, blob.size);
        } else if (take_allocation) {
            nt_free(&alloc, (void *)blob.data, blob.size);
        }
        return nt_font_error(NT_ERR_OUT_OF_MEMORY, 0, 0, "font container", error);
    }
    font->allocator = alloc;
    font->ctx = nt_context_retain(ctx);
    font->release = release;
    font->release_user = user;
    font->blob = blob;
    nt_ref_init(&font->refs);
    uint32_t signature = blob.size >= 4 ? nt_be32(blob.data) : 0;
    bool woff1 = signature == NT_TAG('w', 'O', 'F', 'F');
    bool woff2 = signature == NT_TAG('w', 'O', 'F', '2');
    if (woff1 || woff2) {
        nt_font_table_view decoded = {0};
        nt_status status = woff2 ? nt_woff2_decode(&alloc, blob, &decoded, error)
                                 : nt_woff_decode(&alloc, blob, &decoded, error);
        if (release) {
            release(user, blob.data, blob.size);
        } else if (take_allocation) {
            nt_free(&alloc, (void *)blob.data, blob.size);
        }
        font->release = NULL;
        font->blob = decoded;
        if (status != NT_OK) {
            nt_font_release(font);
            return status;
        }
    } else if (!release && !take_allocation) {
        uint8_t *copy = nt_alloc(&alloc, blob.size, _Alignof(uint8_t));
        font->blob.data = copy;
        if (!copy) {
            nt_font_release(font);
            return nt_font_error(NT_ERR_OUT_OF_MEMORY, 0, 0, "font bytes", error);
        }
        memcpy(copy, blob.data, blob.size);
    }
    nt_status status = discover_faces(font, error);
    if (status != NT_OK) {
        nt_font_release(font);
        return status;
    }
    if (woff1 || woff2) {
        font->format = woff2 ? NT_FONT_FORMAT_WOFF2 : NT_FONT_FORMAT_WOFF1;
    }
    *out = font;
    if (error) {
        *error = (nt_error){0};
    }
    return NT_OK;
}

nt_status nt_font_from_memory(nt_context *ctx, const void *data, size_t size, nt_font **out_font,
                              nt_error *out_err)
{
    if (out_font) {
        *out_font = NULL;
    }
    if (!out_font || !data || !size) {
        return nt_font_error(NT_ERR_INVALID_ARGUMENT, 0, 0, "font memory", out_err);
    }
    return load_font(ctx, (nt_font_table_view){data, size}, NULL, NULL, false, out_font, out_err);
}

nt_status nt_font_from_memory_external(nt_context *ctx, const void *data, size_t size,
                                       nt_memory_release_fn release_cb, void *release_user,
                                       nt_font **out_font, nt_error *out_err)
{
    if (out_font) {
        *out_font = NULL;
    }
    if (!out_font || !data || !size || !release_cb) {
        return nt_font_error(NT_ERR_INVALID_ARGUMENT, 0, 0, "external font memory", out_err);
    }
    return load_font(ctx, (nt_font_table_view){data, size}, release_cb, release_user, false,
                     out_font, out_err);
}

static nt_status open_font_file(const nt_allocator *alloc, const char *path, FILE **out)
{
    size_t bytes = strlen(path);
    nt_status status = nt_utf8_validate(path, bytes, NULL);
    if (status != NT_OK) {
        return status;
    }
#ifdef _WIN32
    if (bytes >= SIZE_MAX / sizeof(wchar_t)) {
        return NT_ERR_OVERFLOW;
    }
    size_t capacity = bytes + 1;
    uint16_t *wide = nt_alloc(alloc, capacity * sizeof(*wide), _Alignof(wchar_t));
    if (!wide) {
        return NT_ERR_OUT_OF_MEMORY;
    }
    size_t count;
    status = nt_utf8_to_utf16(path, bytes, NT_UTF_STRICT, wide, bytes, &count, NULL);
    if (status == NT_OK) {
        wide[count] = 0;
        if (_wfopen_s(out, (const wchar_t *)wide, L"rb") != 0) {
            status = NT_ERR_IO;
        }
    }
    nt_free(alloc, wide, capacity * sizeof(*wide));
#else
    (void)alloc;
    *out = fopen(path, "rb");
    status = *out ? NT_OK : NT_ERR_IO;
#endif
    return status;
}

nt_status nt_font_from_file(nt_context *ctx, const char *path, nt_font **out_font,
                            nt_error *out_err)
{
    if (out_font) {
        *out_font = NULL;
    }
    if (!path || !out_font) {
        return nt_font_error(NT_ERR_INVALID_ARGUMENT, 0, 0, "font file", out_err);
    }
    nt_allocator alloc = nt_allocator_resolve(ctx ? &ctx->allocator : NULL);
    FILE *file = NULL;
    nt_status status = open_font_file(&alloc, path, &file);
    if (status != NT_OK) {
        return nt_font_error(status, 0, 0, "opening font file", out_err);
    }
    long length = fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    uint8_t *data = NULL;
    size_t size = length > 0 ? (size_t)length : 0;
    if (length < 0 || fseek(file, 0, SEEK_SET) != 0) {
        status = NT_ERR_IO;
    } else if (!size) {
        status = NT_ERR_INVALID_FONT;
    } else {
        data = nt_alloc(&alloc, size, _Alignof(uint8_t));
        if (!data) {
            status = NT_ERR_OUT_OF_MEMORY;
        } else if (fread(data, 1, size, file) != size) {
            status = NT_ERR_IO;
        }
    }
    if (fclose(file) != 0 && status == NT_OK) {
        status = NT_ERR_IO;
    }
    if (status != NT_OK) {
        nt_free(&alloc, data, size);
        return nt_font_error(status, 0, 0, "reading font file", out_err);
    }
    return load_font(ctx, (nt_font_table_view){data, size}, NULL, NULL, true, out_font, out_err);
}

nt_font *nt_font_retain(nt_font *font)
{
    if (font) {
        nt_ref_retain(&font->refs);
    }
    return font;
}

void nt_font_release(nt_font *font)
{
    if (!font || !nt_ref_release(&font->refs)) {
        return;
    }
    if (font->release) {
        font->release(font->release_user, font->blob.data, font->blob.size);
    } else {
        nt_free(&font->allocator, (void *)font->blob.data, font->blob.size);
    }
    nt_context *ctx = font->ctx;
    nt_allocator alloc = font->allocator;
    nt_free(&alloc, font, sizeof(*font));
    nt_context_release(ctx);
}

nt_font_format nt_font_format_get(const nt_font *font)
{
    return font ? font->format : NT_FONT_FORMAT_UNKNOWN;
}

uint32_t nt_font_face_count(const nt_font *font) { return font ? font->face_count : 0; }

nt_status nt_font_face_create(nt_font *font, uint32_t face_index, nt_font_face **out_face,
                              nt_error *out_err)
{
    if (out_face) {
        *out_face = NULL;
    }
    if (!font || !out_face || face_index >= font->face_count) {
        return nt_font_error(NT_ERR_INVALID_ARGUMENT, 0, face_index, "font face index", out_err);
    }
    nt_font_face *face = nt_calloc(&font->allocator, 1, sizeof(*face), _Alignof(nt_font_face));
    if (!face) {
        return nt_font_error(NT_ERR_OUT_OF_MEMORY, 0, 0, "font face", out_err);
    }
    nt_ref_init(&face->refs);
    face->font = nt_font_retain(font);
    face->directory = sfnt_records(font->blob, face_offset(font, face_index));
    nt_status status = nt_font_read_metrics(face, out_err);
    if (status == NT_OK) {
        status = nt_cmap_select(face, out_err);
    }
    if (status != NT_OK) {
        nt_font_face_release(face);
        return status;
    }
    if (out_err) {
        *out_err = (nt_error){0};
    }
    *out_face = face;
    return NT_OK;
}

nt_font_face *nt_font_face_retain(nt_font_face *face)
{
    if (face) {
        nt_ref_retain(&face->refs);
    }
    return face;
}

void nt_font_face_release(nt_font_face *face)
{
    if (face && nt_ref_release(&face->refs)) {
        nt_font *font = face->font;
        nt_free(&font->allocator, face, sizeof(*face));
        nt_font_release(font);
    }
}

nt_status nt_font_face_info(const nt_font_face *face, nt_font_face_metrics *out_metrics)
{
    if (!face || !out_metrics) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    *out_metrics = face->metrics;
    return NT_OK;
}

size_t nt_font_face_table_count(const nt_font_face *face)
{
    return face ? face->directory.size / 16 : 0;
}

nt_status nt_font_face_table_at(const nt_font_face *face, size_t index,
                                nt_font_table_info *out_table)
{
    if (!face || !out_table) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    if (index >= nt_font_face_table_count(face)) {
        return NT_ERR_NOT_FOUND;
    }
    const uint8_t *record = face->directory.data + index * 16;
    *out_table = (nt_font_table_info){nt_be32(record), nt_be32(record + 4), nt_be32(record + 8),
                                      nt_be32(record + 12)};
    return NT_OK;
}

nt_font_table_view nt_font_table(const nt_font_face *face, uint32_t tag)
{
    size_t first = 0;
    size_t end = nt_font_face_table_count(face);
    while (first < end) {
        size_t mid = first + (end - first) / 2;
        const uint8_t *record = face->directory.data + mid * 16;
        uint32_t candidate = nt_be32(record);
        if (candidate == tag) {
            return nt_span_slice(face->font->blob, nt_be32(record + 8), nt_be32(record + 12));
        }
        if (candidate < tag) {
            first = mid + 1;
        } else {
            end = mid;
        }
    }
    return (nt_font_table_view){0};
}

nt_status nt_font_face_find_table(const nt_font_face *face, uint32_t tag, nt_font_table_view *out)
{
    if (!face || !out) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    *out = nt_font_table(face, tag);
    return out->data ? NT_OK : NT_ERR_NOT_FOUND;
}
