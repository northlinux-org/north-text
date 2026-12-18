#include "font/nt_font_internal.h"

#define HEAD NT_TAG('h', 'e', 'a', 'd')
#define MAXP NT_TAG('m', 'a', 'x', 'p')
#define HHEA NT_TAG('h', 'h', 'e', 'a')
#define HMTX NT_TAG('h', 'm', 't', 'x')
#define VHEA NT_TAG('v', 'h', 'e', 'a')
#define VMTX NT_TAG('v', 'm', 't', 'x')

static nt_status table_error(const nt_font_face *face, uint32_t tag, const char *message,
                             nt_error *error)
{
    nt_font_table_view table = nt_font_table(face, tag);
    size_t offset = table.data ? (size_t)(table.data - face->font->blob.data) : 0;
    return nt_font_error(NT_ERR_INVALID_FONT, tag, offset, message, error);
}

static bool has_table(const nt_font_face *face, uint32_t tag)
{
    return nt_font_table(face, tag).data != NULL;
}

static bool read_metric_count(const nt_font_face *face, uint32_t header_tag, uint32_t metric_tag,
                              uint16_t *count)
{
    nt_font_table_view header = nt_font_table(face, header_tag);
    nt_font_table_view table = nt_font_table(face, metric_tag);
    if (header.size < 36) {
        return false;
    }
    uint32_t long_metrics = nt_be16(header.data + 34);
    uint32_t glyphs = face->metrics.glyph_count;
    if (!long_metrics || long_metrics > glyphs ||
        table.size < ((size_t)glyphs + long_metrics) * 2u) {
        return false;
    }
    *count = (uint16_t)long_metrics;
    return true;
}

nt_status nt_font_read_metrics(nt_font_face *face, nt_error *error)
{
    nt_font_face_metrics *info = &face->metrics;
    nt_font_table_view head = nt_font_table(face, HEAD);
    nt_font_table_view maxp = nt_font_table(face, MAXP);
    nt_font_table_view hhea = nt_font_table(face, HHEA);
    if (head.size < 54 || nt_be32(head.data + 12) != 0x5F0F3CF5u) {
        return table_error(face, HEAD, "invalid head table", error);
    }
    uint32_t units = nt_be16(head.data + 18);
    if (units < 16 || units > 16384) {
        return table_error(face, HEAD, "invalid units per em", error);
    }
    if (maxp.size < 6 || !nt_be16(maxp.data + 4)) {
        return table_error(face, MAXP, "invalid glyph count", error);
    }
    info->units_per_em = (uint16_t)units;
    info->glyph_count = nt_be16(maxp.data + 4);
    info->x_min = (int16_t)nt_signed16(nt_be16(head.data + 36));
    info->y_min = (int16_t)nt_signed16(nt_be16(head.data + 38));
    info->x_max = (int16_t)nt_signed16(nt_be16(head.data + 40));
    info->y_max = (int16_t)nt_signed16(nt_be16(head.data + 42));
    info->italic = (nt_be16(head.data + 44) & 2u) != 0;
    info->weight_class = 400;
    info->width_class = 5;
    if (!read_metric_count(face, HHEA, HMTX, &face->hmetric_count)) {
        return table_error(face, HHEA, "invalid horizontal metrics", error);
    }
    info->ascent = (int16_t)nt_signed16(nt_be16(hhea.data + 4));
    info->descent = (int16_t)nt_signed16(nt_be16(hhea.data + 6));
    info->line_gap = (int16_t)nt_signed16(nt_be16(hhea.data + 8));
    if (has_table(face, VHEA) || has_table(face, VMTX)) {
        if (!read_metric_count(face, VHEA, VMTX, &face->vmetric_count)) {
            return table_error(face, VHEA, "invalid vertical metrics", error);
        }
    }
    nt_font_table_view os2 = nt_font_table(face, NT_TAG('O', 'S', '/', '2'));
    if (os2.size >= 78) {
        info->weight_class = (uint16_t)nt_be16(os2.data + 4);
        info->width_class = (uint16_t)nt_be16(os2.data + 6);
        info->strikeout_thickness = (int16_t)nt_signed16(nt_be16(os2.data + 26));
        info->strikeout_position = (int16_t)nt_signed16(nt_be16(os2.data + 28));
        info->italic = info->italic || (nt_be16(os2.data + 62) & 1u) != 0;
        if ((nt_be16(os2.data + 62) & 128u) != 0) {
            info->ascent = (int16_t)nt_signed16(nt_be16(os2.data + 68));
            info->descent = (int16_t)nt_signed16(nt_be16(os2.data + 70));
            info->line_gap = (int16_t)nt_signed16(nt_be16(os2.data + 72));
        }
        if (os2.size >= 96 && nt_be16(os2.data) >= 2) {
            info->x_height = (int16_t)nt_signed16(nt_be16(os2.data + 86));
            info->cap_height = (int16_t)nt_signed16(nt_be16(os2.data + 88));
        }
    }
    nt_font_table_view post = nt_font_table(face, NT_TAG('p', 'o', 's', 't'));
    if (post.size >= 12) {
        info->underline_position = (int16_t)nt_signed16(nt_be16(post.data + 8));
        info->underline_thickness = (int16_t)nt_signed16(nt_be16(post.data + 10));
    }
    if (has_table(face, NT_TAG('g', 'l', 'y', 'f'))) {
        info->outline_kind = NT_OUTLINE_TRUETYPE;
        uint32_t format = nt_be16(head.data + 50);
        nt_font_table_view loca = nt_font_table(face, NT_TAG('l', 'o', 'c', 'a'));
        if (format > 1 || loca.size < (size_t)(info->glyph_count + 1u) * (format ? 4u : 2u)) {
            return table_error(face, NT_TAG('l', 'o', 'c', 'a'), "invalid glyph locations", error);
        }
        face->loca_format = (uint16_t)format;
    } else if (has_table(face, NT_TAG('C', 'F', 'F', '2'))) {
        info->outline_kind = NT_OUTLINE_CFF2;
    } else if (has_table(face, NT_TAG('C', 'F', 'F', ' '))) {
        info->outline_kind = NT_OUTLINE_CFF;
    }
    info->variable = has_table(face, NT_TAG('f', 'v', 'a', 'r'));
    if (has_table(face, NT_TAG('C', 'O', 'L', 'R'))) {
        info->color_flags |= NT_FONT_COLOR_COLR;
    }
    if (has_table(face, NT_TAG('C', 'B', 'D', 'T'))) {
        info->color_flags |= NT_FONT_COLOR_CBDT;
    }
    if (has_table(face, NT_TAG('s', 'b', 'i', 'x'))) {
        info->color_flags |= NT_FONT_COLOR_SBIX;
    }
    if (has_table(face, NT_TAG('S', 'V', 'G', ' '))) {
        info->color_flags |= NT_FONT_COLOR_SVG;
    }
    return NT_OK;
}
