#include "base/nt_str8.h"
#include "nt_unicode.h"

static bool valid_policy(nt_utf_policy policy)
{
    return policy == NT_UTF_REPLACE || policy == NT_UTF_STRICT;
}

static bool surrogate(uint32_t cp) { return cp >= 0xD800u && cp <= 0xDFFFu; }

static nt_utf8_step decode_utf8(const unsigned char *input, size_t size, size_t offset)
{
    uint32_t lead = input[0];
    nt_utf8_step step = {NT_UNICODE_REPLACEMENT_CHAR, offset, 1, true};
    if (lead < 0x80u) {
        step.codepoint = lead;
        step.malformed = false;
        return step;
    }
    size_t units;
    uint32_t scalar;
    if (lead >= 0xC2u && lead <= 0xDFu) {
        units = 2;
        scalar = lead & 0x1Fu;
    } else if (lead >= 0xE0u && lead <= 0xEFu) {
        units = 3;
        scalar = lead & 0x0Fu;
    } else if (lead >= 0xF0u && lead <= 0xF4u) {
        units = 4;
        scalar = lead & 0x07u;
    } else {
        return step;
    }
    uint32_t lower = 0x80u;
    uint32_t upper = 0xBFu;
    if (lead == 0xE0u) {
        lower = 0xA0u;
    } else if (lead == 0xEDu) {
        upper = 0x9Fu;
    } else if (lead == 0xF0u) {
        lower = 0x90u;
    } else if (lead == 0xF4u) {
        upper = 0x8Fu;
    }
    while (step.byte_len < units && step.byte_len < size) {
        uint32_t byte = input[step.byte_len];
        if (byte < lower || byte > upper) {
            break;
        }
        scalar = (scalar << 6u) | (byte & 0x3Fu);
        ++step.byte_len;
        lower = 0x80u;
        upper = 0xBFu;
    }
    if (step.byte_len == units) {
        step.codepoint = scalar;
        step.malformed = false;
    }
    return step;
}

void nt_utf8_iter_init(nt_utf8_iter *it, const char *utf8, size_t byte_len, nt_utf_policy policy)
{
    if (it) {
        *it = (nt_utf8_iter){utf8, byte_len, 0, policy};
    }
}

bool nt_utf8_iter_next(nt_utf8_iter *it, nt_utf8_step *out_step, nt_status *out_status)
{
    nt_status status = NT_OK;
    bool decoded = false;
    if (!it || !out_step || (!it->data && it->size) || it->cursor > it->size ||
        !valid_policy(it->policy)) {
        status = NT_ERR_INVALID_ARGUMENT;
    } else if (it->cursor < it->size) {
        *out_step = decode_utf8((const unsigned char *)it->data + it->cursor, it->size - it->cursor,
                                it->cursor);
        if (out_step->malformed && it->policy == NT_UTF_STRICT) {
            status = NT_ERR_MALFORMED_UTF8;
        } else {
            it->cursor += out_step->byte_len;
            decoded = true;
        }
    }
    if (out_status) {
        *out_status = status;
    }
    return decoded;
}

nt_status nt_utf8_validate(const char *utf8, size_t byte_len, size_t *out_invalid_offset)
{
    nt_utf8_iter it;
    nt_utf8_step step;
    nt_status status;
    nt_utf8_iter_init(&it, utf8, byte_len, NT_UTF_STRICT);
    while (nt_utf8_iter_next(&it, &step, &status)) {
    }
    if (out_invalid_offset) {
        *out_invalid_offset = it.cursor;
    }
    return status;
}

typedef enum NtUtfEncoding { UTF8, UTF16, UTF32 } NtUtfEncoding;

static uint32_t read_scalar(const void *input, size_t length, size_t *cursor,
                            NtUtfEncoding encoding, nt_status *status)
{
    size_t offset = *cursor;
    if (encoding == UTF8) {
        nt_utf8_step step =
            decode_utf8((const unsigned char *)input + offset, length - offset, offset);
        *cursor += step.byte_len;
        if (step.malformed) {
            *status = NT_ERR_MALFORMED_UTF8;
        }
        return step.codepoint;
    }
    ++(*cursor);
    if (encoding == UTF16) {
        const uint16_t *units = input;
        uint32_t cp = units[offset];
        if (!surrogate(cp)) {
            return cp;
        }
        if (cp < 0xDC00u && *cursor < length) {
            uint32_t next = units[*cursor];
            if (next >= 0xDC00u && next <= 0xDFFFu) {
                ++(*cursor);
                return 0x10000u + ((cp - 0xD800u) << 10u) + (next - 0xDC00u);
            }
        }
        *status = NT_ERR_MALFORMED_UTF16;
    } else {
        const uint32_t *units = input;
        uint32_t cp = units[offset];
        if (cp <= 0x10FFFFu && !surrogate(cp)) {
            return cp;
        }
        *status = NT_ERR_MALFORMED_UTF32;
    }
    return NT_UNICODE_REPLACEMENT_CHAR;
}

static nt_status convert_pass(const void *input, size_t length, NtUtfEncoding from,
                              nt_utf_policy policy, void *output, NtUtfEncoding to, size_t *out_len,
                              uint32_t *map)
{
    size_t written = 0;
    size_t cursor = 0;
    while (cursor < length) {
        size_t offset = cursor;
        nt_status status = NT_OK;
        uint32_t cp = read_scalar(input, length, &cursor, from, &status);
        if (status != NT_OK && policy == NT_UTF_STRICT) {
            return status;
        }
        uint8_t bytes[4];
        size_t units = 1;
        if (to == UTF8) {
            units = nt_utf8_encode(bytes, cp);
        } else if (to == UTF16 && cp >= 0x10000u) {
            units = 2;
        }
        if (written > SIZE_MAX - units) {
            return NT_ERR_OVERFLOW;
        }
        if (output) {
            if (to == UTF8) {
                unsigned char *dest = output;
                for (size_t j = 0; j < units; ++j) {
                    dest[written + j] = bytes[j];
                }
            } else if (to == UTF16) {
                uint16_t *dest = output;
                if (units == 2) {
                    uint32_t pair = cp - 0x10000u;
                    dest[written] = (uint16_t)(0xD800u + (pair >> 10u));
                    dest[written + 1] = (uint16_t)(0xDC00u + (pair & 0x3FFu));
                } else {
                    dest[written] = (uint16_t)cp;
                }
            } else {
                uint32_t *dest = output;
                dest[written] = cp;
            }
            if (map) {
                for (size_t j = 0; j < units; ++j) {
                    map[written + j] = (uint32_t)offset;
                }
            }
        }
        written += units;
    }
    *out_len = written;
    return NT_OK;
}

static nt_status convert(const void *input, size_t length, NtUtfEncoding from, nt_utf_policy policy,
                         void *output, size_t cap, NtUtfEncoding to, size_t *out_len, uint32_t *map)
{
    if (!out_len || (!input && length) || (!output && map) || !valid_policy(policy)) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    *out_len = 0;
    if (map && length && length - 1 > UINT32_MAX) {
        return NT_ERR_OVERFLOW;
    }
    nt_status status = convert_pass(input, length, from, policy, NULL, to, out_len, NULL);
    if (status != NT_OK || !output) {
        return status;
    }
    if (*out_len > cap) {
        return NT_ERR_BUFFER_TOO_SMALL;
    }
    return convert_pass(input, length, from, policy, output, to, out_len, map);
}

nt_status nt_utf8_to_utf16(const char *utf8, size_t byte_len, nt_utf_policy policy,
                           uint16_t *out_utf16, size_t cap, size_t *out_len,
                           uint32_t *out_src_byte_offsets)
{
    return convert(utf8, byte_len, UTF8, policy, out_utf16, cap, UTF16, out_len,
                   out_src_byte_offsets);
}

nt_status nt_utf8_to_utf32(const char *utf8, size_t byte_len, nt_utf_policy policy,
                           uint32_t *out_utf32, size_t cap, size_t *out_len,
                           uint32_t *out_src_byte_offsets)
{
    return convert(utf8, byte_len, UTF8, policy, out_utf32, cap, UTF32, out_len,
                   out_src_byte_offsets);
}

nt_status nt_utf16_to_utf8(const uint16_t *utf16, size_t len16, nt_utf_policy policy,
                           char *out_utf8, size_t cap, size_t *out_len,
                           uint32_t *out_src_u16_offsets)
{
    return convert(utf16, len16, UTF16, policy, out_utf8, cap, UTF8, out_len, out_src_u16_offsets);
}

nt_status nt_utf32_to_utf8(const uint32_t *utf32, size_t len32, nt_utf_policy policy,
                           char *out_utf8, size_t cap, size_t *out_len)
{
    return convert(utf32, len32, UTF32, policy, out_utf8, cap, UTF8, out_len, NULL);
}
