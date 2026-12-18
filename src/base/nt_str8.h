#ifndef NT_BASE_NT_STR8_H
#define NT_BASE_NT_STR8_H

#include "base/nt_arena.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define NT_UNICODE_REPLACEMENT_CHAR 0xFFFDu

typedef struct NtString8 {
    uint8_t *str;
    size_t size;
} NtString8;

typedef struct NtString8Node {
    struct NtString8Node *next;
    NtString8 string;
} NtString8Node;

typedef struct NtString8List {
    NtString8Node *first;
    NtString8Node *last;
    size_t node_count;
    size_t total_size;
} NtString8List;

typedef struct NtDecodedCodepoint {
    uint32_t codepoint;
    size_t advance;
} NtDecodedCodepoint;

#define nt_str8_lit(s) ((NtString8){(uint8_t *)(s), sizeof(s) - 1})

static inline NtString8 nt_str8(uint8_t *str, size_t size) { return (NtString8){str, size}; }

static inline NtString8 nt_str8_from_cstr(const char *cstr)
{
    return (NtString8){(uint8_t *)(uintptr_t)cstr, cstr ? strlen(cstr) : 0};
}

static inline bool nt_str8_equal(NtString8 a, NtString8 b)
{
    if (a.size != b.size) {
        return false;
    }
    if (a.size == 0) {
        return true;
    }
    if (!a.str || !b.str) {
        return false;
    }
    return memcmp(a.str, b.str, a.size) == 0;
}

static inline NtString8 nt_str8_substr(NtString8 str, size_t start, size_t end)
{
    if (start > str.size) {
        start = str.size;
    }
    if (end > str.size) {
        end = str.size;
    }
    if (start > end) {
        start = end;
    }
    return (NtString8){str.str ? str.str + start : NULL, end - start};
}

static inline NtString8 nt_str8_prefix(NtString8 str, size_t len)
{
    return nt_str8_substr(str, 0, len);
}

static inline NtString8 nt_str8_skip(NtString8 str, size_t len)
{
    return nt_str8_substr(str, len, str.size);
}

static inline NtString8 nt_str8_chop(NtString8 str, size_t len)
{
    return nt_str8_substr(str, 0, str.size > len ? str.size - len : 0);
}

NtString8 nt_str8_copy(NtArena *arena, NtString8 str);
char *nt_str8_to_cstr(NtArena *arena, NtString8 str);
NtString8 nt_str8_concat(NtArena *arena, NtString8 a, NtString8 b);
NtString8 nt_str8_pushfv(NtArena *arena, const char *fmt, va_list args);
NtString8 nt_str8_pushf(NtArena *arena, const char *fmt, ...);

void nt_str8_list_push_node(NtString8List *list, NtString8Node *node);
bool nt_str8_list_push(NtArena *arena, NtString8List *list, NtString8 str);
NtString8 nt_str8_join(NtArena *arena, const NtString8List *list, NtString8 separator);
NtString8List nt_str8_split(NtArena *arena, NtString8 str, uint8_t delimiter);

NtDecodedCodepoint nt_utf8_decode(const uint8_t *ptr, size_t max_len);
size_t nt_utf8_encode(uint8_t out[4], uint32_t codepoint);
bool nt_str8_is_valid_utf8(NtString8 str);

#endif
