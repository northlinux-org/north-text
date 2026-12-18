#include "base/nt_str8.h"

#include <stdio.h>

NtString8 nt_str8_copy(NtArena *arena, NtString8 str)
{
    NtString8 res = {0};
    if (str.size > 0 && str.str && arena) {
        res.str = (uint8_t *)nt_arena_alloc(arena, str.size, 1);
        if (res.str) {
            memcpy(res.str, str.str, str.size);
            res.size = str.size;
        }
    }
    return res;
}

char *nt_str8_to_cstr(NtArena *arena, NtString8 str)
{
    if (!arena || str.size > SIZE_MAX - 1) {
        return NULL;
    }
    char *cstr = (char *)nt_arena_alloc(arena, str.size + 1, 1);
    if (!cstr) {
        return NULL;
    }
    if (str.size > 0 && str.str) {
        memcpy(cstr, str.str, str.size);
    }
    cstr[str.size] = '\0';
    return cstr;
}

NtString8 nt_str8_concat(NtArena *arena, NtString8 a, NtString8 b)
{
    NtString8 res = {0};
    if (!arena || a.size > SIZE_MAX - b.size) {
        return res;
    }
    size_t total = a.size + b.size;
    if (total == 0) {
        return res;
    }

    res.str = (uint8_t *)nt_arena_alloc(arena, total, 1);
    if (res.str) {
        if (a.size > 0 && a.str) {
            memcpy(res.str, a.str, a.size);
        }
        if (b.size > 0 && b.str) {
            memcpy(res.str + a.size, b.str, b.size);
        }
        res.size = total;
    }
    return res;
}

NtString8 nt_str8_pushfv(NtArena *arena, const char *fmt, va_list args)
{
    NtString8 res = {0};
    if (!arena || !fmt) {
        return res;
    }

    va_list args_copy;
    va_copy(args_copy, args);
    int needed = vsnprintf(NULL, 0, fmt, args_copy);
    va_end(args_copy);

    if (needed < 0) {
        return res;
    }

    size_t alloc_size = (size_t)needed + 1;
    char *buf = (char *)nt_arena_alloc(arena, alloc_size, 1);
    if (!buf) {
        return res;
    }

    if (vsnprintf(buf, alloc_size, fmt, args) < 0) {
        return res;
    }
    res.str = (uint8_t *)buf;
    res.size = (size_t)needed;
    return res;
}

NtString8 nt_str8_pushf(NtArena *arena, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    NtString8 res = nt_str8_pushfv(arena, fmt, args);
    va_end(args);
    return res;
}

void nt_str8_list_push_node(NtString8List *list, NtString8Node *node)
{
    if (!list || !node) {
        return;
    }
    node->next = NULL;
    if (!list->first) {
        list->first = node;
    } else {
        list->last->next = node;
    }
    list->last = node;
    list->node_count++;
    list->total_size += node->string.size;
}

bool nt_str8_list_push(NtArena *arena, NtString8List *list, NtString8 str)
{
    if (!arena || !list) {
        return false;
    }
    NtString8Node *node = nt_arena_push_type(arena, NtString8Node);
    if (!node) {
        return false;
    }
    node->string = str;
    nt_str8_list_push_node(list, node);
    return true;
}

NtString8 nt_str8_join(NtArena *arena, const NtString8List *list, NtString8 separator)
{
    NtString8 res = {0};
    if (!arena || !list || list->node_count == 0) {
        return res;
    }

    size_t sep_count = list->node_count - 1;
    if (separator.size > 0 && sep_count > SIZE_MAX / separator.size) {
        return res;
    }
    size_t sep_total = sep_count * separator.size;
    if (list->total_size > SIZE_MAX - sep_total) {
        return res;
    }
    size_t total_bytes = list->total_size + sep_total;
    if (total_bytes == 0) {
        return res;
    }

    res.str = (uint8_t *)nt_arena_alloc(arena, total_bytes, 1);
    if (!res.str) {
        return res;
    }

    uint8_t *cursor = res.str;
    for (NtString8Node *node = list->first; node; node = node->next) {
        if (node->string.size > 0 && node->string.str) {
            memcpy(cursor, node->string.str, node->string.size);
            cursor += node->string.size;
        }
        if (node->next && separator.size > 0 && separator.str) {
            memcpy(cursor, separator.str, separator.size);
            cursor += separator.size;
        }
    }
    res.size = total_bytes;
    return res;
}

NtString8List nt_str8_split(NtArena *arena, NtString8 str, uint8_t delimiter)
{
    NtString8List list = {0};
    if (!arena || !str.str) {
        return list;
    }

    size_t start = 0;
    for (size_t i = 0; i < str.size; ++i) {
        if (str.str[i] == delimiter) {
            NtString8 slice = nt_str8_substr(str, start, i);
            if (!nt_str8_list_push(arena, &list, slice)) {
                return (NtString8List){0};
            }
            start = i + 1;
        }
    }
    if (start <= str.size) {
        NtString8 slice = nt_str8_substr(str, start, str.size);
        if (!nt_str8_list_push(arena, &list, slice)) {
            return (NtString8List){0};
        }
    }
    return list;
}

NtDecodedCodepoint nt_utf8_decode(const uint8_t *ptr, size_t max_len)
{
    NtDecodedCodepoint result = {NT_UNICODE_REPLACEMENT_CHAR, 1};
    if (!ptr || max_len == 0) {
        return (NtDecodedCodepoint){0, 0};
    }

    uint8_t b0 = ptr[0];
    if (b0 < 0x80u) {
        result.codepoint = b0;
        result.advance = 1;
        return result;
    }

    size_t expected = 0;
    uint32_t cp = 0;

    if ((b0 & 0xE0u) == 0xC0u) {
        expected = 2;
        cp = b0 & 0x1Fu;
    } else if ((b0 & 0xF0u) == 0xE0u) {
        expected = 3;
        cp = b0 & 0x0Fu;
    } else if ((b0 & 0xF8u) == 0xF0u) {
        expected = 4;
        cp = b0 & 0x07u;
    } else {
        return result;
    }

    if (max_len < expected) {
        return result;
    }

    for (size_t i = 1; i < expected; ++i) {
        uint32_t b = ptr[i];
        if ((b & 0xC0u) != 0x80u) {
            return result;
        }
        cp = (cp << 6u) | (b & 0x3Fu);
    }

    if (expected == 2 && cp < 0x80u) {
        return result;
    }
    if (expected == 3 && cp < 0x800u) {
        return result;
    }
    if (expected == 4 && cp < 0x10000u) {
        return result;
    }
    if (cp >= 0xD800u && cp <= 0xDFFFu) {
        return result;
    }
    if (cp > 0x10FFFFu) {
        return result;
    }

    result.codepoint = cp;
    result.advance = expected;
    return result;
}

size_t nt_utf8_encode(uint8_t out[4], uint32_t codepoint)
{
    if (codepoint <= 0x7Fu) {
        out[0] = (uint8_t)codepoint;
        return 1;
    }
    if (codepoint <= 0x7FFu) {
        out[0] = (uint8_t)(0xC0u | (codepoint >> 6u));
        out[1] = (uint8_t)(0x80u | (codepoint & 0x3Fu));
        return 2;
    }
    if (codepoint <= 0xFFFFu) {
        if (codepoint >= 0xD800u && codepoint <= 0xDFFFu) {
            codepoint = NT_UNICODE_REPLACEMENT_CHAR;
        }
        out[0] = (uint8_t)(0xE0u | (codepoint >> 12u));
        out[1] = (uint8_t)(0x80u | ((codepoint >> 6u) & 0x3Fu));
        out[2] = (uint8_t)(0x80u | (codepoint & 0x3Fu));
        return 3;
    }
    if (codepoint <= 0x10FFFFu) {
        out[0] = (uint8_t)(0xF0u | (codepoint >> 18u));
        out[1] = (uint8_t)(0x80u | ((codepoint >> 12u) & 0x3Fu));
        out[2] = (uint8_t)(0x80u | ((codepoint >> 6u) & 0x3Fu));
        out[3] = (uint8_t)(0x80u | (codepoint & 0x3Fu));
        return 4;
    }
    return nt_utf8_encode(out, NT_UNICODE_REPLACEMENT_CHAR);
}

bool nt_str8_is_valid_utf8(NtString8 str)
{
    size_t cursor = 0;
    while (cursor < str.size) {
        NtDecodedCodepoint d = nt_utf8_decode(str.str + cursor, str.size - cursor);
        if (d.codepoint == NT_UNICODE_REPLACEMENT_CHAR) {
            if (d.advance != 3 || cursor + 2 >= str.size || str.str[cursor] != 0xEFu ||
                str.str[cursor + 1] != 0xBFu || str.str[cursor + 2] != 0xBDu) {
                return false;
            }
        }
        cursor += d.advance;
    }
    return true;
}
