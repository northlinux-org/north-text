#include "nt_unicode.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct NtTestText {
    char bytes[2048];
    size_t length;
} NtTestText;

static bool append_scalar(NtTestText *text, uint32_t cp)
{
    size_t length;
    if (nt_utf32_to_utf8(&cp, 1, NT_UTF_STRICT, text->bytes + text->length,
                         sizeof(text->bytes) - text->length, &length) != NT_OK) {
        return false;
    }
    text->length += length;
    return true;
}

static bool read_text(const char *cursor, NtTestText *text, const char **next)
{
    text->length = 0;
    while (*cursor) {
        cursor += strspn(cursor, " \t\r\n");
        if (!*cursor || *cursor == ';') {
            break;
        }
        char *end;
        unsigned long value = strtoul(cursor, &end, 16);
        if (cursor == end || value > 0x10FFFFul || !append_scalar(text, (uint32_t)value)) {
            return false;
        }
        cursor = end;
    }
    *next = cursor;
    return true;
}

static bool test_normalization(const char *line)
{
    NtTestText columns[5];
    for (size_t i = 0; i < 5; ++i) {
        if (!read_text(line, &columns[i], &line) || *line != ';') {
            return false;
        }
        ++line;
    }
    const nt_norm_form forms[] = {NT_NORM_NFC, NT_NORM_NFD, NT_NORM_NFKC, NT_NORM_NFKD};
    uint64_t memory[8192];
    nt_scratch scratch = {memory, sizeof(memory)};
    for (size_t i = 0; i < 5; ++i) {
        for (size_t j = 0; j < 4; ++j) {
            size_t expected = j + 1;
            if (i >= 3 && j < 2) {
                expected += 2;
            }
            NtTestText output;
            if (nt_unicode_normalize_utf8(NULL, scratch, forms[j], NT_UTF_STRICT, columns[i].bytes,
                                          columns[i].length, output.bytes, sizeof(output.bytes),
                                          &output.length, NULL, 0) != NT_OK ||
                output.length != columns[expected].length ||
                memcmp(output.bytes, columns[expected].bytes, output.length) != 0) {
                return false;
            }
        }
    }
    return true;
}

typedef enum NtTestSuite {
    NORMALIZATION,
    GRAPHEME,
    WORD,
    SENTENCE,
    EMOJI,
    LINE,
    BIDI,
    BIDI_CHARACTER
} NtTestSuite;

static bool test_breaks(const char *line, NtTestSuite suite)
{
    NtTestText text = {{0}, 0};
    size_t expected[512];
    size_t count = 0;
    if (suite == EMOJI) {
        if (!read_text(line, &text, &line) || *line != ';') {
            return false;
        }
        expected[count++] = 0;
        expected[count++] = text.length;
    } else {
        while (*line) {
            line += strspn(line, " \t\r\n");
            if (!*line) {
                break;
            }
            if (strncmp(line, "\xC3\xB7", 2) == 0) {
                if (count == sizeof(expected) / sizeof(expected[0])) {
                    return false;
                }
                expected[count++] = text.length;
                line += 2;
            } else if (strncmp(line, "\xC3\x97", 2) == 0) {
                line += 2;
            } else {
                char *end;
                unsigned long cp = strtoul(line, &end, 16);
                if (end == line || cp > 0x10FFFFul || !append_scalar(&text, (uint32_t)cp)) {
                    return false;
                }
                line = end;
            }
        }
    }
    nt_break_iter it;
    nt_line_break_iter line_it;
    if (suite == LINE) {
        nt_line_break_iter_init(&line_it, text.bytes, text.length, NT_UTF_STRICT, NULL, NULL);
    } else if (suite == WORD) {
        nt_word_iter_init(&it, text.bytes, text.length, NT_UTF_STRICT);
    } else if (suite == SENTENCE) {
        nt_sentence_iter_init(&it, text.bytes, text.length, NT_UTF_STRICT);
    } else {
        nt_grapheme_iter_init(&it, text.bytes, text.length, NT_UTF_STRICT);
    }
    size_t offset;
    size_t index = 0;
    nt_status status;
    for (;;) {
        bool found;
        if (suite == WORD) {
            found = nt_word_iter_next(&it, &offset, NULL, &status);
        } else if (suite == SENTENCE) {
            found = nt_sentence_iter_next(&it, &offset, &status);
        } else if (suite == LINE) {
            found = nt_line_break_iter_next(&line_it, &offset, NULL, &status);
        } else {
            found = nt_grapheme_iter_next(&it, &offset, &status);
        }
        if (!found) {
            return status == NT_OK && index == count;
        }
        if (index == count || offset != expected[index++]) {
            return false;
        }
    }
}

#define MAX_BIDI_SCALARS 512

typedef struct NtBidiExpected {
    int levels[MAX_BIDI_SCALARS];
    int order[MAX_BIDI_SCALARS];
    size_t level_count;
    size_t order_count;
} NtBidiExpected;

static bool parse_numbers(const char **cursor, int *values, size_t *count)
{
    *count = 0;
    for (;;) {
        *cursor += strspn(*cursor, " \t\r\n");
        if (!**cursor || **cursor == ';') {
            return true;
        }
        if (*count == MAX_BIDI_SCALARS) {
            return false;
        }
        if (**cursor == 'x') {
            values[(*count)++] = NT_BIDI_REMOVED_LEVEL;
            ++(*cursor);
        } else {
            char *end;
            long value = strtol(*cursor, &end, 10);
            if (end == *cursor || value < 0 || value >= MAX_BIDI_SCALARS) {
                return false;
            }
            values[(*count)++] = (int)value;
            *cursor = end;
        }
    }
}

static bool check_bidi(const NtTestText *text, const NtBidiExpected *expected, nt_bidi_dir dir,
                       int expected_dir)
{
    nt_bidi_dir resolved;
    uint8_t levels[MAX_BIDI_SCALARS];
    nt_bidi_run visual[MAX_BIDI_SCALARS];
    uint64_t memory[8192];
    nt_scratch scratch = {memory, sizeof(memory)};
    size_t run_count;
    if (nt_bidi_resolve(NULL, scratch, text->bytes, text->length, NT_UTF_STRICT, dir, &resolved,
                        levels, sizeof(levels), NULL, 0, &run_count, NULL) != NT_OK ||
        (expected_dir >= 0 && (int)resolved != expected_dir)) {
        return false;
    }
    size_t offsets[MAX_BIDI_SCALARS + 1];
    nt_utf8_iter it;
    nt_utf8_step step;
    nt_utf8_iter_init(&it, text->bytes, text->length, NT_UTF_STRICT);
    size_t count = 0;
    while (nt_utf8_iter_next(&it, &step, NULL)) {
        if (count >= expected->level_count || levels[count] != expected->levels[count]) {
            return false;
        }
        offsets[count++] = step.byte_offset;
    }
    offsets[count] = text->length;
    if (count != expected->level_count ||
        nt_bidi_reorder_line(NULL, scratch, text->bytes, text->length, 0, text->length,
                             NT_UTF_STRICT, resolved, levels, count, visual, MAX_BIDI_SCALARS,
                             &run_count) != NT_OK) {
        return false;
    }
    size_t order = 0;
    for (size_t i = 0; i < run_count; ++i) {
        size_t first = 0;
        size_t last = 0;
        while (first < count && offsets[first] < visual[i].byte_start) {
            ++first;
        }
        while (last < count && offsets[last] < visual[i].byte_end) {
            ++last;
        }
        for (size_t j = first; j < last; ++j) {
            size_t index = visual[i].level % 2u ? last - 1 - (j - first) : j;
            if (order >= expected->order_count || index != (size_t)expected->order[order++]) {
                return false;
            }
        }
    }
    return order == expected->order_count;
}

static bool test_bidi_characters(const char *line)
{
    NtTestText text;
    NtBidiExpected expected;
    int direction[512];
    size_t size;
    if (!read_text(line, &text, &line) || *line++ != ';' ||
        !parse_numbers(&line, direction, &size) || size != 1 || *line++ != ';') {
        return false;
    }
    nt_bidi_dir dir = (nt_bidi_dir)direction[0];
    if (!parse_numbers(&line, direction, &size) || size != 1 || *line++ != ';' ||
        !parse_numbers(&line, expected.levels, &expected.level_count) || *line++ != ';' ||
        !parse_numbers(&line, expected.order, &expected.order_count) || *line) {
        return false;
    }
    return check_bidi(&text, &expected, dir, direction[0]);
}

static bool test_bidi_classes(const char *line, const NtBidiExpected *expected)
{
    const struct {
        const char *name;
        uint32_t cp;
    } representatives[] = {
        {"L", 'A'},      {"R", 0x05D0},   {"AL", 0x0627},  {"AN", 0x0661},  {"B", 0x2029},
        {"BN", 0x00AD},  {"CS", ','},     {"EN", '1'},     {"ES", '+'},     {"ET", '$'},
        {"FSI", 0x2068}, {"LRE", 0x202A}, {"LRI", 0x2066}, {"LRO", 0x202D}, {"NSM", 0x0300},
        {"ON", '!'},     {"PDF", 0x202C}, {"PDI", 0x2069}, {"RLE", 0x202B}, {"RLI", 0x2067},
        {"RLO", 0x202E}, {"S", 0x0009},   {"WS", ' '},
    };
    NtTestText text = {{0}, 0};
    for (;;) {
        line += strspn(line, " \t");
        if (*line == ';') {
            break;
        }
        size_t length = strcspn(line, " \t;");
        size_t i = 0;
        while (i < sizeof(representatives) / sizeof(representatives[0]) &&
               (strlen(representatives[i].name) != length ||
                strncmp(line, representatives[i].name, length) != 0)) {
            ++i;
        }
        if (i == sizeof(representatives) / sizeof(representatives[0]) ||
            !append_scalar(&text, representatives[i].cp)) {
            return false;
        }
        line += length;
    }
    unsigned long modes = strtoul(line + 1, NULL, 16);
    const nt_bidi_dir dirs[] = {NT_BIDI_AUTO, NT_BIDI_LTR, NT_BIDI_RTL};
    for (unsigned i = 0; i < 3; ++i) {
        if ((modes & (1ul << i)) && !check_bidi(&text, expected, dirs[i], -1)) {
            return false;
        }
    }
    return modes > 0 && modes <= 7;
}

int main(int argc, char **argv)
{
    const char *names[] = {"normalization", "grapheme", "word", "sentence",
                           "emoji",         "line",     "bidi", "bidi_character"};
    size_t suite = 0;
    if (argc != 3) {
        return EXIT_FAILURE;
    }
    while (suite < sizeof(names) / sizeof(names[0]) && strcmp(argv[1], names[suite]) != 0) {
        ++suite;
    }
    if (suite == sizeof(names) / sizeof(names[0])) {
        return EXIT_FAILURE;
    }
#ifdef _WIN32
    FILE *file = NULL;
    errno_t open_error = fopen_s(&file, argv[2], "rb");
#else
    FILE *file = fopen(argv[2], "rb");
    int open_error = file ? 0 : errno;
#endif
    if (!file) {
        fprintf(stderr, "Cannot open %s\n", argv[2]);
        return open_error == ENOENT ? 77 : EXIT_FAILURE;
    }
    char line[8192];
    size_t passed = 0;
    size_t failed = 0;
    size_t number = 0;
    NtBidiExpected bidi_expected = {0};
    while (fgets(line, sizeof(line), file)) {
        ++number;
        char *comment = strchr(line, '#');
        if (!strchr(line, '\n') && !feof(file)) {
            if (!comment) {
                fprintf(stderr, "%s:%zu: test record exceeds the input buffer\n", argv[2], number);
                ++failed;
            }
            int ch;
            do {
                ch = fgetc(file);
            } while (ch != '\n' && ch != EOF);
            if (!comment) {
                continue;
            }
        }
        if (comment) {
            *comment = '\0';
        }
        char *data = line + strspn(line, " \t\r\n");
        if (suite == BIDI && *data == '@') {
            const char *values = strchr(data, ':');
            if (values && strncmp(data, "@Levels:", 8) == 0) {
                ++values;
                if (!parse_numbers(&values, bidi_expected.levels, &bidi_expected.level_count)) {
                    ++failed;
                }
            } else if (values && strncmp(data, "@Reorder:", 9) == 0) {
                ++values;
                if (!parse_numbers(&values, bidi_expected.order, &bidi_expected.order_count)) {
                    ++failed;
                }
            }
        }
        if (!*data || *data == '@') {
            continue;
        }
        bool pass;
        switch (suite) {
        case NORMALIZATION:
            pass = test_normalization(data);
            break;
        case BIDI:
            pass = test_bidi_classes(data, &bidi_expected);
            break;
        case BIDI_CHARACTER:
            pass = test_bidi_characters(data);
            break;
        default:
            pass = test_breaks(data, (NtTestSuite)suite);
            break;
        }
        if (pass) {
            ++passed;
        } else {
            if (failed < 10) {
                fprintf(stderr, "%s:%zu: %s\n", argv[2], number, data);
            }
            ++failed;
        }
    }
    bool read_error = ferror(file) != 0;
    if (fclose(file) != 0) {
        read_error = true;
    }
    printf("%s: %zu passed, %zu failed\n", argv[1], passed, failed);
    return failed || !passed || read_error ? EXIT_FAILURE : EXIT_SUCCESS;
}
