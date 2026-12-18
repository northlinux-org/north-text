#include "font/nt_font_internal.h"

#define CMAP NT_TAG('c', 'm', 'a', 'p')

static nt_font_table_view cmap_subtable(nt_font_table_view cmap, size_t offset)
{
    nt_font_table_view sub = nt_span_tail(cmap, offset);
    if (sub.size < 4) {
        return (nt_font_table_view){0};
    }
    uint32_t format = nt_be16(sub.data);
    size_t length;
    if (format == 14) {
        if (sub.size < 10) {
            return (nt_font_table_view){0};
        }
        length = nt_be32(sub.data + 2);
    } else if (format >= 8) {
        if (sub.size < 8) {
            return (nt_font_table_view){0};
        }
        length = nt_be32(sub.data + 4);
    } else {
        length = nt_be16(sub.data + 2);
    }
    return nt_span_slice(sub, 0, length);
}

static bool valid_subtable(nt_font_table_view sub, uint32_t format)
{
    switch (format) {
    case 0:
        return sub.size >= 262;
    case 2:
        return sub.size >= 526;
    case 4: {
        if (sub.size < 16) {
            return false;
        }
        uint32_t twice = nt_be16(sub.data + 6);
        return twice && twice % 2u == 0 && twice / 2u <= (sub.size - 16) / 8;
    }
    case 6:
        return sub.size >= 10 && nt_be16(sub.data + 8) <= (sub.size - 10) / 2;
    case 10:
        return sub.size >= 20 && nt_be32(sub.data + 16) <= (sub.size - 20) / 2;
    case 12:
    case 13:
        return sub.size >= 16 && nt_be32(sub.data + 12) <= (sub.size - 16) / 12;
    case 14:
        return sub.size >= 10 && nt_be32(sub.data + 6) <= (sub.size - 10) / 11;
    default:
        return false;
    }
}

nt_status nt_cmap_select(nt_font_face *face, nt_error *error)
{
    nt_font_table_view cmap = nt_font_table(face, CMAP);
    if (cmap.size < 4 || nt_be16(cmap.data) != 0 || nt_be16(cmap.data + 2) > (cmap.size - 4) / 8) {
        size_t offset = cmap.data ? (size_t)(cmap.data - face->font->blob.data) : 0;
        return nt_font_error(NT_ERR_INVALID_FONT, CMAP, offset, "invalid cmap directory", error);
    }
    unsigned best = 0;
    for (uint32_t i = 0; i < nt_be16(cmap.data + 2); ++i) {
        const uint8_t *record = cmap.data + 4 + (size_t)i * 8;
        uint32_t platform = nt_be16(record);
        uint32_t encoding = nt_be16(record + 2);
        nt_font_table_view sub = cmap_subtable(cmap, nt_be32(record + 4));
        if (sub.size < 2) {
            continue;
        }
        uint32_t format = nt_be16(sub.data);
        if (!valid_subtable(sub, format)) {
            continue;
        }
        if (format == 14) {
            if (platform == 0 && encoding == 5) {
                face->uvs = sub;
            }
            continue;
        }
        unsigned priority = 0;
        if (platform == 3 && encoding == 10) {
            priority = 6;
        } else if (platform == 0 && (encoding == 4 || encoding == 6)) {
            priority = 5;
        } else if (platform == 3 && encoding == 1) {
            priority = 4;
        } else if (platform == 0) {
            priority = 3;
        } else if (platform == 1 && encoding == 0) {
            priority = 1;
        } else if (platform == 3 && encoding == 0) {
            priority = 2;
        }
        if (priority > best) {
            face->cmap = sub;
            face->mac_roman_cmap = platform == 1 && encoding == 0;
            best = priority;
        }
    }
    return NT_OK;
}

static uint32_t array_glyph(nt_font_table_view sub, size_t base, uint32_t index, uint32_t delta)
{
    if (index > (SIZE_MAX - base) / 2) {
        return 0;
    }
    size_t offset = base + (size_t)index * 2;
    if (!nt_span_fits(sub, offset, 2)) {
        return 0;
    }
    uint32_t glyph = nt_be16(sub.data + offset);
    return glyph ? (glyph + delta) & 0xFFFFu : 0;
}

static uint32_t map_format2(nt_font_table_view sub, uint32_t cp)
{
    uint32_t high = cp >> 8u;
    uint32_t low = cp & 255u;
    uint32_t key = nt_be16(sub.data + 6 + (size_t)(high ? high : low) * 2u);
    if ((key & 7u) || ((!high) != (!key))) {
        return 0;
    }
    size_t offset = 518u + key;
    if (!nt_span_fits(sub, offset, 8)) {
        return 0;
    }
    const uint8_t *record = sub.data + offset;
    uint32_t first = nt_be16(record);
    uint32_t count = nt_be16(record + 2);
    if (low < first || low - first >= count) {
        return 0;
    }
    return array_glyph(sub, offset + 6 + nt_be16(record + 6), low - first, nt_be16(record + 4));
}

static uint32_t map_format4(nt_font_table_view sub, uint32_t cp)
{
    const uint8_t *p = sub.data;
    size_t n = nt_be16(p + 6) / 2u;
    size_t start = 0;
    size_t end = n;
    while (start < end) {
        size_t mid = start + (end - start) / 2;
        if (nt_be16(p + 14 + 2 * mid) < cp) {
            start = mid + 1;
        } else {
            end = mid;
        }
    }
    if (start == n) {
        return 0;
    }
    uint32_t first = nt_be16(p + 16 + 2 * n + 2 * start);
    if (cp < first) {
        return 0;
    }
    uint32_t delta = nt_be16(p + 16 + 4 * n + 2 * start);
    size_t offset = 16 + 6 * n + 2 * start;
    uint32_t range_offset = nt_be16(p + offset);
    return range_offset ? array_glyph(sub, offset + range_offset, cp - first, delta)
                        : (cp + delta) & 0xFFFFu;
}

static uint32_t map_groups(nt_font_table_view sub, uint32_t cp, bool constant)
{
    size_t first = 0;
    size_t end = nt_be32(sub.data + 12);
    while (first < end) {
        size_t mid = first + (end - first) / 2;
        const uint8_t *group = sub.data + 16 + mid * 12;
        uint32_t start = nt_be32(group);
        if (cp < start) {
            end = mid;
        } else if (cp > nt_be32(group + 4)) {
            first = mid + 1;
        } else {
            uint32_t glyph = nt_be32(group + 8);
            uint32_t delta = constant ? 0 : cp - start;
            return glyph <= UINT32_MAX - delta ? glyph + delta : 0;
        }
    }
    return 0;
}

uint32_t nt_font_face_map_codepoint(const nt_font_face *face, uint32_t cp)
{
    if (!face || !face->cmap.data || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
        return 0;
    }
    if (face->mac_roman_cmap) {
        cp = nt_mac_roman_byte(cp);
        if (cp == UINT32_MAX)
            return 0;
    }
    nt_font_table_view sub = face->cmap;
    uint32_t format = nt_be16(sub.data);
    uint32_t glyph = 0;
    if (format == 0 && cp < 256) {
        glyph = sub.data[6 + cp];
    } else if (format == 2 && cp <= UINT16_MAX) {
        glyph = map_format2(sub, cp);
    } else if (format == 4 && cp <= UINT16_MAX) {
        glyph = map_format4(sub, cp);
    } else if (format == 6 || format == 10) {
        uint32_t first = format == 6 ? nt_be16(sub.data + 6) : nt_be32(sub.data + 12);
        uint32_t count = format == 6 ? nt_be16(sub.data + 8) : nt_be32(sub.data + 16);
        if (cp >= first && cp - first < count) {
            glyph = array_glyph(sub, format == 6 ? 10u : 20u, cp - first, 0);
        }
    } else if (format == 12 || format == 13) {
        glyph = map_groups(sub, cp, format == 13);
    }
    return glyph < face->metrics.glyph_count ? glyph : 0;
}

static const uint8_t *find_uvs(const uint8_t *records, size_t count, size_t width, uint32_t cp,
                               bool ranges)
{
    size_t first = 0;
    while (first < count) {
        size_t mid = first + (count - first) / 2;
        const uint8_t *record = records + mid * width;
        uint32_t start = nt_be24(record);
        if (cp < start) {
            count = mid;
        } else if (cp > start + (ranges ? record[3] : 0u)) {
            first = mid + 1;
        } else {
            return record;
        }
    }
    return NULL;
}

uint32_t nt_font_face_map_variation(const nt_font_face *face, uint32_t cp, uint32_t selector)
{
    if (!face || !face->uvs.data || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
        return 0;
    }
    nt_font_table_view uvs = face->uvs;
    const uint8_t *record = find_uvs(uvs.data + 10, nt_be32(uvs.data + 6), 11, selector, false);
    if (!record) {
        return 0;
    }
    uint32_t offset = nt_be32(record + 7);
    nt_font_table_view mappings = offset ? nt_span_tail(uvs, offset) : (nt_font_table_view){0};
    if (mappings.size >= 4) {
        uint32_t count = nt_be32(mappings.data);
        if (count <= (mappings.size - 4) / 5) {
            const uint8_t *entry = find_uvs(mappings.data + 4, count, 5, cp, false);
            if (entry) {
                uint32_t glyph = nt_be16(entry + 3);
                return glyph < face->metrics.glyph_count ? glyph : 0;
            }
        }
    }
    offset = nt_be32(record + 3);
    mappings = offset ? nt_span_tail(uvs, offset) : (nt_font_table_view){0};
    if (mappings.size >= 4) {
        uint32_t count = nt_be32(mappings.data);
        if (count <= (mappings.size - 4) / 4 && find_uvs(mappings.data + 4, count, 4, cp, true)) {
            return nt_font_face_map_codepoint(face, cp);
        }
    }
    return 0;
}

static size_t coverage_pass(const nt_font_face *face, nt_codepoint_range *out)
{
    if (!face->cmap.data)
        return 0;
    const uint8_t *data = face->cmap.data;
    uint32_t format = nt_be16(data);
    uint32_t limit = format <= 6 ? 0x10000u : 0x110000u;
    uint32_t first = 0;
    if (face->mac_roman_cmap) {
        limit = 0x10000u;
    } else if (format == 0) {
        limit = 256;
    } else if (format == 6 || format == 10) {
        first = format == 6 ? nt_be16(data + 6) : nt_be32(data + 12);
        uint32_t count = format == 6 ? nt_be16(data + 8) : nt_be32(data + 16);
        if (first < limit && count < limit - first)
            limit = first + count;
    } else if ((format == 12 || format == 13) && nt_be32(data + 12)) {
        size_t count = nt_be32(data + 12);
        first = nt_be32(data + 16);
        uint32_t last = nt_be32(data + 8 + count * 12);
        if (last < limit)
            limit = last + 1;
    }
    size_t written = 0;
    bool active = false;
    uint32_t start = 0;
    for (uint32_t cp = first; cp < limit; ++cp) {
        if (nt_font_face_map_codepoint(face, cp)) {
            if (!active)
                start = cp;
            active = true;
        } else if (active) {
            if (out)
                out[written] = (nt_codepoint_range){start, cp - 1};
            ++written;
            active = false;
        }
    }
    if (active) {
        if (out)
            out[written] = (nt_codepoint_range){start, limit - 1};
        ++written;
    }
    return written;
}

nt_status nt_font_face_codepoint_ranges(const nt_font_face *face, nt_codepoint_range *out,
                                        size_t cap, size_t *out_count)
{
    if (!face || !out_count)
        return NT_ERR_INVALID_ARGUMENT;
    *out_count = coverage_pass(face, NULL);
    if (out && cap < *out_count)
        return NT_ERR_BUFFER_TOO_SMALL;
    if (out)
        *out_count = coverage_pass(face, out);
    return NT_OK;
}
