#include "nt_unicode.h"

#include <stdlib.h>
#include <string.h>

#define MAX_BYTES 1024

static void verify(bool condition)
{
    if (!condition) {
        abort();
    }
}

static size_t check_codecs(const char *text, size_t size, nt_utf_policy policy)
{
    char utf8[MAX_BYTES * 3];
    uint32_t utf32[MAX_BYTES];
    uint16_t utf16[MAX_BYTES];
    size_t scalars;
    size_t units;
    size_t length;
    verify(nt_utf8_to_utf32(text, size, policy, utf32, MAX_BYTES, &scalars, NULL) == NT_OK);
    verify(nt_utf8_to_utf16(text, size, policy, utf16, MAX_BYTES, &units, NULL) == NT_OK);
    verify(nt_utf16_to_utf8(utf16, units, NT_UTF_STRICT, utf8, sizeof(utf8), &length, NULL) ==
           NT_OK);
    char from_utf32[MAX_BYTES * 3];
    size_t other;
    verify(nt_utf32_to_utf8(utf32, scalars, NT_UTF_STRICT, from_utf32, sizeof(from_utf32),
                            &other) == NT_OK);
    verify(length == other && memcmp(utf8, from_utf32, length) == 0);
    if (policy == NT_UTF_STRICT) {
        verify(length == size && memcmp(text, utf8, length) == 0);
    }
    return scalars;
}

static void check_normalization(nt_scratch scratch, const char *text, size_t size,
                                nt_utf_policy policy)
{
    const nt_norm_form forms[] = {NT_NORM_NFD, NT_NORM_NFC, NT_NORM_NFKD, NT_NORM_NFKC};
    for (size_t i = 0; i < sizeof(forms) / sizeof(forms[0]); ++i) {
        char output[MAX_BYTES * 12];
        char again[MAX_BYTES * 12];
        size_t length;
        size_t other;
        verify(nt_unicode_normalize_utf8(NULL, scratch, forms[i], policy, text, size, output,
                                         sizeof(output), &length, NULL, 0) == NT_OK);
        verify(nt_unicode_normalize_utf8(NULL, scratch, forms[i], NT_UTF_STRICT, output, length,
                                         again, sizeof(again), &other, NULL, 0) == NT_OK);
        verify(length == other && memcmp(output, again, length) == 0);
    }
}

static void check_breaks(const char *text, size_t size, nt_utf_policy policy)
{
    nt_break_iter it;
    nt_status status;
    size_t offset;
    size_t previous = 0;
    bool start = true;
    nt_grapheme_iter_init(&it, text, size, policy);
    while (nt_grapheme_iter_next(&it, &offset, &status)) {
        verify(offset <= size && (start ? offset == 0 : offset > previous));
        previous = offset;
        start = false;
    }
    verify(status == NT_OK && previous == size);
    nt_line_break_iter line;
    nt_line_break_iter_init(&line, text, size, policy, NULL, NULL);
    nt_line_break_kind kind;
    previous = 0;
    while (nt_line_break_iter_next(&line, &offset, &kind, &status)) {
        verify(offset <= size && (!size || offset > previous) && kind != NT_LINE_BREAK_NONE);
        previous = offset;
    }
    verify(status == NT_OK && previous == size);
    nt_word_iter_init(&it, text, size, policy);
    while (nt_word_iter_next(&it, &offset, NULL, &status)) {
        verify(offset <= size);
    }
    verify(status == NT_OK);
    nt_sentence_iter_init(&it, text, size, policy);
    while (nt_sentence_iter_next(&it, &offset, &status)) {
        verify(offset <= size);
    }
    verify(status == NT_OK);
}

static void check_itemization(nt_scratch scratch, const char *text, size_t size,
                              nt_utf_policy policy)
{
    nt_script_run scripts[MAX_BYTES];
    nt_vert_run orientations[MAX_BYTES];
    size_t count;
    verify(nt_script_itemize(NULL, scratch, text, size, policy, scripts, MAX_BYTES, &count) ==
           NT_OK);
    verify(count ? scripts[0].byte_start == 0 && scripts[count - 1].byte_end == size : size == 0);
    verify(nt_vert_itemize(text, size, policy, orientations, MAX_BYTES, &count) == NT_OK);
    verify(count ? orientations[0].byte_start == 0 && orientations[count - 1].byte_end == size
                 : size == 0);
}

static void check_bidi(nt_scratch scratch, const char *text, size_t size, nt_utf_policy policy,
                       size_t scalars)
{
    uint8_t levels[MAX_BYTES];
    nt_bidi_run runs[MAX_BYTES];
    size_t run_count;
    nt_bidi_dir dir;
    nt_status status = nt_bidi_resolve(NULL, scratch, text, size, policy, NT_BIDI_AUTO, &dir,
                                       levels, MAX_BYTES, runs, MAX_BYTES, &run_count, NULL);
    if (status == NT_ERR_INVALID_ARGUMENT) {
        return;
    }
    verify(status == NT_OK);
    verify(nt_bidi_reorder_line(NULL, scratch, text, size, 0, size, policy, dir, levels, scalars,
                                runs, MAX_BYTES, &run_count) == NT_OK);
    for (size_t i = 0; i < run_count; ++i) {
        verify(runs[i].byte_start < runs[i].byte_end && runs[i].byte_end <= size);
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size > MAX_BYTES) {
        return 0;
    }
    const char *text = (const char *)data;
    uint64_t memory[32768];
    nt_scratch scratch = {memory, sizeof(memory)};
    nt_utf_policy policy =
        nt_utf8_validate(text, size, NULL) == NT_OK ? NT_UTF_STRICT : NT_UTF_REPLACE;
    size_t scalars = check_codecs(text, size, policy);
    check_normalization(scratch, text, size, policy);
    check_breaks(text, size, policy);
    check_itemization(scratch, text, size, policy);
    check_bidi(scratch, text, size, policy, scalars);
    return 0;
}
