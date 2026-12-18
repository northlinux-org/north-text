#include "base/nt_str8.h"
#include "font/nt_cff_data.h"
#include "font/nt_font_internal.h"

#include <string.h>

typedef struct NtLanguageId {
    uint16_t id;
    const char *tag;
} NtLanguageId;

typedef struct NtMacMapping {
    uint16_t code;
    uint16_t value;
} NtMacMapping;

typedef struct NtMacEncoding {
    const NtMacMapping *entries;
    size_t count;
} NtMacEncoding;

#include "gen/nt_font_names.inc"
#include "gen/nt_mac_encodings.inc"

#define NAME NT_TAG('n', 'a', 'm', 'e')
#define POST NT_TAG('p', 'o', 's', 't')

uint32_t nt_mac_roman_byte(uint32_t cp)
{
    if (cp < 128)
        return cp;
    for (size_t i = 0; i < sizeof(mac_roman) / sizeof(mac_roman[0]); ++i) {
        if (mac_roman[i] == cp)
            return (uint32_t)i + 128;
    }
    return UINT32_MAX;
}

static nt_status name_table(const nt_font_face *face, nt_font_table_view *table, size_t *count,
                            nt_font_table_view *strings)
{
    *table = nt_font_table(face, NAME);
    if (!table->data)
        return NT_ERR_NOT_FOUND;
    if (table->size < 6 || nt_be16(table->data) > 1)
        return NT_ERR_INVALID_FONT;
    *count = nt_be16(table->data + 2);
    size_t start = nt_be16(table->data + 4);
    if (*count > (table->size - 6) / 12 || start < 6 + *count * 12 || start > table->size)
        return NT_ERR_INVALID_FONT;
    *strings = nt_span_tail(*table, start);
    return NT_OK;
}

size_t nt_font_face_name_count(const nt_font_face *face)
{
    nt_font_table_view table;
    nt_font_table_view strings;
    size_t count;
    return face && name_table(face, &table, &count, &strings) == NT_OK ? count : 0;
}

static nt_status name_record(nt_font_table_view table, nt_font_table_view strings, size_t index,
                             nt_font_name_record *out)
{
    const uint8_t *record = table.data + 6 + index * 12;
    nt_font_table_view bytes = nt_span_slice(strings, nt_be16(record + 10), nt_be16(record + 8));
    if (!bytes.data)
        return NT_ERR_INVALID_FONT;
    *out =
        (nt_font_name_record){(uint16_t)nt_be16(record), (uint16_t)nt_be16(record + 2),
                              (uint16_t)nt_be16(record + 4), (uint16_t)nt_be16(record + 6), bytes};
    return NT_OK;
}

nt_status nt_font_face_name_at(const nt_font_face *face, size_t index, nt_font_name_record *out)
{
    if (!face || !out)
        return NT_ERR_INVALID_ARGUMENT;
    nt_font_table_view table;
    nt_font_table_view strings;
    size_t count;
    nt_status status = name_table(face, &table, &count, &strings);
    if (status != NT_OK)
        return status;
    return index < count ? name_record(table, strings, index, out) : NT_ERR_NOT_FOUND;
}

typedef enum NtNameEncoding {
    NAME_UNSUPPORTED,
    NAME_UTF16,
    NAME_ROMAN,
    NAME_MAC,
    NAME_LATIN1,
    NAME_ASCII
} NtNameEncoding;

#define MAC_ENCODING(name) ((NtMacEncoding){mac_##name, sizeof(mac_##name) / sizeof(*mac_##name)})

static NtMacEncoding mac_encoding(const nt_font_name_record *record)
{
    switch (record->encoding_id) {
    case 0:
        switch (record->language_id) {
        case 15:
        case 30:
            return MAC_ENCODING(iceland);
        case 17:
            return MAC_ENCODING(turkish);
        case 18:
            return MAC_ENCODING(croatian);
        case 37:
            return MAC_ENCODING(romanian);
        case 128:
        case 142:
            return MAC_ENCODING(celtic);
        case 146:
            return MAC_ENCODING(gaelic);
        default:
            return (NtMacEncoding){0};
        }
    case 1:
        return MAC_ENCODING(japanese);
    case 2:
        return MAC_ENCODING(chintrad);
    case 3:
        return MAC_ENCODING(korean);
    case 4:
        return record->language_id == 31 ? MAC_ENCODING(farsi) : MAC_ENCODING(arabic);
    case 5:
        return MAC_ENCODING(hebrew);
    case 6:
        return MAC_ENCODING(greek);
    case 7:
        return MAC_ENCODING(cyrillic);
    case 8:
        return MAC_ENCODING(symbol);
    case 9:
        return MAC_ENCODING(devanaga);
    case 10:
        return MAC_ENCODING(gurmukhi);
    case 11:
        return MAC_ENCODING(gujarati);
    case 21:
        return MAC_ENCODING(thai);
    case 25:
        return MAC_ENCODING(chinsimp);
    case 29:
        return MAC_ENCODING(centeuro);
    default:
        return (NtMacEncoding){0};
    }
}

static NtNameEncoding encoding(const nt_font_name_record *record, NtMacEncoding *mac)
{
    *mac = (NtMacEncoding){0};
    if (record->platform_id == 0 || record->platform_id == 3 ||
        (record->platform_id == 2 && record->encoding_id == 1))
        return NAME_UTF16;
    if (record->platform_id == 1) {
        *mac = mac_encoding(record);
        if (mac->entries)
            return NAME_MAC;
        return record->encoding_id == 0 ? NAME_ROMAN : NAME_UNSUPPORTED;
    }
    if (record->platform_id == 2 && record->encoding_id == 2)
        return NAME_LATIN1;
    if (record->platform_id == 2 && record->encoding_id == 0)
        return NAME_ASCII;
    return NAME_UNSUPPORTED;
}

static uint32_t name_scalar(nt_font_table_view data, size_t *position, NtNameEncoding code)
{
    size_t i = *position;
    if (code != NAME_UTF16) {
        uint32_t cp = data.data[i];
        *position = i + 1;
        if (cp < 128)
            return cp;
        if (code == NAME_ROMAN)
            return mac_roman[cp - 128u];
        return code == NAME_ASCII ? 0xFFFDu : cp;
    }
    uint32_t cp = nt_be16(data.data + i);
    i += 2;
    *position = i;
    if (cp < 0xD800u || cp > 0xDFFFu)
        return cp;
    if (cp < 0xDC00u && i < data.size) {
        uint32_t low = nt_be16(data.data + i);
        if (low >= 0xDC00u && low <= 0xDFFFu) {
            *position = i + 2;
            return 0x10000u + ((cp - 0xD800u) << 10u) + (low - 0xDC00u);
        }
    }
    return 0xFFFDu;
}

static uint32_t mac_lookup(NtMacEncoding mac, uint32_t code)
{
    size_t first = 0;
    size_t end = mac.count;
    while (first < end) {
        size_t mid = first + (end - first) / 2;
        if (code < mac.entries[mid].code)
            end = mid;
        else if (code > mac.entries[mid].code)
            first = mid + 1;
        else
            return mac.entries[mid].value;
    }
    return 0xFFFDu;
}

static uint32_t mac_next(NtMacEncoding mac, nt_font_table_view data, size_t *position)
{
    uint32_t code = data.data[(*position)++];
    if (code >= 0x20 && *position < data.size) {
        uint32_t value = mac_lookup(mac, (code << 8u) | data.data[*position]);
        if (value != 0xFFFDu) {
            ++*position;
            return value;
        }
    }
    return code < 0x20 || code == 0x7Fu ? code : mac_lookup(mac, code);
}

static size_t append_scalar(char *out, size_t offset, uint32_t cp)
{
    uint8_t bytes[4];
    size_t count = nt_utf8_encode(bytes, cp);
    if (out)
        memcpy(out + offset, bytes, count);
    return offset + count;
}

static size_t convert_name(nt_font_table_view data, NtNameEncoding code, NtMacEncoding mac,
                           char *out)
{
    size_t written = 0;
    for (size_t i = 0; i < data.size;) {
        uint32_t cp = code == NAME_MAC ? mac_next(mac, data, &i) : name_scalar(data, &i, code);
        if (cp >= 0xD800u && cp < 0xE000u) {
            const uint16_t *seq = mac_sequences[cp - 0xD800u];
            for (size_t j = 0; j < 5 && seq[j]; ++j)
                written = append_scalar(out, written, seq[j]);
        } else {
            written = append_scalar(out, written, cp);
        }
    }
    if (out)
        out[written] = 0;
    return written;
}

nt_status nt_font_name_record_utf8(const nt_font_name_record *record, char *out, size_t cap,
                                   size_t *out_length)
{
    if (!record || !out_length || (!record->bytes.data && record->bytes.size))
        return NT_ERR_INVALID_ARGUMENT;
    *out_length = 0;
    NtMacEncoding mac;
    NtNameEncoding code = encoding(record, &mac);
    if (code == NAME_UNSUPPORTED)
        return NT_ERR_UNSUPPORTED;
    if (code == NAME_UTF16 && record->bytes.size % 2)
        return NT_ERR_INVALID_FONT;
    if (record->bytes.size > (SIZE_MAX - 1u) / 15u)
        return NT_ERR_OVERFLOW;
    *out_length = convert_name(record->bytes, code, mac, NULL);
    if (out && cap <= *out_length)
        return NT_ERR_BUFFER_TOO_SMALL;
    if (out)
        *out_length = convert_name(record->bytes, code, mac, out);
    return NT_OK;
}

static const char *windows_language(uint16_t id)
{
    size_t first = 0;
    size_t end = sizeof(windows_languages) / sizeof(windows_languages[0]);
    while (first < end) {
        size_t mid = first + (end - first) / 2;
        if (id == windows_languages[mid].id)
            return windows_languages[mid].tag;
        if (id < windows_languages[mid].id)
            end = mid;
        else
            first = mid + 1;
    }
    return NULL;
}

static uint32_t lower_ascii(uint32_t ch)
{
    if (ch >= 'A' && ch <= 'Z')
        return ch + 32u;
    return ch == '_' ? '-' : ch;
}

static unsigned language_match(const char *requested, const char *tag)
{
    if (!requested || !tag)
        return 0;
    size_t i = 0;
    while (tag[i] && requested[i] &&
           lower_ascii((unsigned char)tag[i]) == lower_ascii((unsigned char)requested[i]))
        ++i;
    if (!tag[i] && !requested[i])
        return 2;
    if (!i)
        return 0;
    size_t prefix_a = strcspn(tag, "-_");
    size_t prefix_b = strcspn(requested, "-_");
    return prefix_a == prefix_b && i >= prefix_a ? 1u : 0u;
}

static const char *record_language(nt_font_table_view table, nt_font_table_view strings,
                                   size_t count, const nt_font_name_record *record, char tag[128])
{
    uint32_t lang = record->language_id;
    if (lang >= 0x8000u && nt_be16(table.data) == 1) {
        nt_font_table_view tags = nt_span_tail(table, 6 + count * 12);
        size_t index = lang - 0x8000u;
        if (tags.size < 2 || index >= nt_be16(tags.data) || !nt_span_fits(tags, 2 + index * 4, 4))
            return NULL;
        const uint8_t *entry = tags.data + 2 + index * 4;
        nt_font_table_view value = nt_span_slice(strings, nt_be16(entry + 2), nt_be16(entry));
        if (!value.data || value.size % 2 || value.size >= 256)
            return NULL;
        for (size_t i = 0; i < value.size / 2; ++i) {
            uint32_t ch = nt_be16(value.data + i * 2);
            if (!ch || ch > 127)
                return NULL;
            tag[i] = (char)ch;
        }
        tag[value.size / 2] = 0;
        return tag;
    }
    if (record->platform_id == 3)
        return windows_language(record->language_id);
    if (record->platform_id == 1) {
        static const char *const mac[] = {
            "en", "fr",      "de", "it",      "nl",      "sv",      "es",      "da",    "pt",
            "no", "he",      "ja", "ar",      "fi",      "el",      "is",      "mt",    "tr",
            "hr", "zh-Hant", "ur", "hi",      "th",      "ko",      "lt",      "pl",    "hu",
            "et", "lv",      "se", "fo",      "fa",      "ru",      "zh-Hans", "nl-BE", "ga",
            "sq", "ro",      "cs", "sk",      "sl",      "yi",      "sr",      "mk",    "bg",
            "uk", "be",      "uz", "kk",      "az-Cyrl", "az-Arab", "hy",      "ka",    "ro-MD",
            "ky", "tg",      "tk", "mn-Mong", "mn-Cyrl", "ps",      "ku",      "ks",    "sd",
            "bo", "ne",      "sa", "mr",      "bn",      "as",      "gu",      "pa",    "or",
            "ml", "kn",      "ta", "te",      "si",      "my",      "km",      "lo",    "vi",
            "id", "tl",      "ms", "ms-Arab", "am",      "ti",      "om",      "so",    "sw",
            "rw", "rn",      "ny", "mg",      "eo"};
        static const char *const extended[] = {
            "cy", "eu", "ca", "la", "qu", "gn", "ay", "tt", "ug",         "dz", "jv",     "su",
            "gl", "af", "br", "iu", "gd", "gv", "ga", "to", "el-polyton", "kl", "az-Latn"};
        if (lang < sizeof(mac) / sizeof(mac[0]))
            return mac[lang];
        if (lang >= 128 && lang - 128 < sizeof(extended) / sizeof(extended[0]))
            return extended[lang - 128];
    }
    return NULL;
}

nt_status nt_font_face_name_utf8(const nt_font_face *face, uint16_t name_id,
                                 const char *language_tag, char *out, size_t cap,
                                 size_t *out_length)
{
    if (!face || !out_length)
        return NT_ERR_INVALID_ARGUMENT;
    *out_length = 0;
    nt_font_table_view table;
    nt_font_table_view strings;
    size_t count;
    nt_status status = name_table(face, &table, &count, &strings);
    if (status != NT_OK)
        return status;
    nt_font_name_record best = {0};
    unsigned rank = 0;
    bool unsupported = false;
    for (size_t i = 0; i < count; ++i) {
        nt_font_name_record record;
        if (nt_be16(table.data + 6 + i * 12 + 6) != name_id)
            continue;
        status = name_record(table, strings, i, &record);
        if (status != NT_OK)
            return status;
        NtMacEncoding mac;
        NtNameEncoding code = encoding(&record, &mac);
        if (code == NAME_UNSUPPORTED) {
            unsupported = true;
            continue;
        }
        char tag[128];
        const char *lang = record_language(table, strings, count, &record, tag);
        unsigned language = language_match(language_tag, lang);
        unsigned score = (language ? 1u + language : language_match("en", lang) != 0) * 4u;
        score += code == NAME_UTF16 ? 3u : 1u;
        if (score > rank) {
            rank = score;
            best = record;
        }
    }
    if (!rank)
        return unsupported ? NT_ERR_UNSUPPORTED : NT_ERR_NOT_FOUND;
    return nt_font_name_record_utf8(&best, out, cap, out_length);
}

static nt_status copy_glyph_name(nt_font_table_view text, char *out, size_t cap, size_t *length)
{
    *length = text.size;
    if (out && cap <= text.size)
        return NT_ERR_BUFFER_TOO_SMALL;
    if (out) {
        memcpy(out, text.data, text.size);
        out[text.size] = 0;
    }
    return NT_OK;
}

static nt_status cff_glyph_name(const nt_font_face *face, uint32_t glyph, char *out, size_t cap,
                                size_t *out_length)
{
    nt_font_table_view text;
    nt_status status = nt_cff_glyph_name(face, glyph, &text);
    return status == NT_OK ? copy_glyph_name(text, out, cap, out_length) : status;
}

nt_status nt_font_face_glyph_name(const nt_font_face *face, uint32_t glyph, char *out, size_t cap,
                                  size_t *out_length)
{
    if (!face || glyph >= face->metrics.glyph_count || !out_length)
        return NT_ERR_INVALID_ARGUMENT;
    *out_length = 0;
    nt_font_table_view post = nt_font_table(face, POST);
    if (!post.data)
        return cff_glyph_name(face, glyph, out, cap, out_length);
    if (post.size < 32)
        return NT_ERR_INVALID_FONT;
    uint32_t version = nt_be32(post.data);
    uint32_t index = glyph;
    const size_t standard_count = sizeof(mac_post_names) / sizeof(mac_post_names[0]);
    if (version == 0x20000u || version == 0x28000u) {
        size_t width = version == 0x20000u ? 2 : 1;
        if (post.size < 34)
            return NT_ERR_INVALID_FONT;
        size_t count = nt_be16(post.data + 32);
        if (count > (post.size - 34) / width || glyph >= count)
            return NT_ERR_INVALID_FONT;
        if (width == 1) {
            uint32_t entry = post.data[34u + glyph];
            int32_t delta = entry < 128u ? (int32_t)entry : (int32_t)entry - 256;
            int32_t adjusted = (int32_t)glyph + delta;
            if (adjusted < 0 || (size_t)adjusted >= standard_count)
                return NT_ERR_INVALID_FONT;
            index = (uint32_t)adjusted;
        } else {
            index = nt_be16(post.data + 34 + (size_t)glyph * 2);
            if (index >= standard_count) {
                NtReader reader = {post, 34 + count * 2};
                for (size_t i = standard_count; i <= index; ++i) {
                    const uint8_t *size = nt_read_bytes(&reader, 1);
                    if (!size)
                        return NT_ERR_INVALID_FONT;
                    const uint8_t *bytes = nt_read_bytes(&reader, *size);
                    if (!bytes)
                        return NT_ERR_INVALID_FONT;
                    if (i == index)
                        return copy_glyph_name((nt_font_table_view){bytes, *size}, out, cap,
                                               out_length);
                }
            }
        }
    } else if (version != 0x10000u) {
        return cff_glyph_name(face, glyph, out, cap, out_length);
    }
    if (index >= standard_count)
        return NT_ERR_INVALID_FONT;
    const char *name = mac_post_names[index];
    return copy_glyph_name((nt_font_table_view){(const uint8_t *)name, strlen(name)}, out, cap,
                           out_length);
}
