#ifndef NORTH_TEXT_NT_UNICODE_H
#define NORTH_TEXT_NT_UNICODE_H

#include "nt_base.h"
#include "nt_ucd_values.h"

#if defined(__cplusplus)
extern "C" {
#endif

/* Independent operations share immutable Unicode tables. Use separate iterators, outputs,
 * and scratch buffers for concurrent calls. A context may be shared. */
typedef enum nt_utf_policy { NT_UTF_REPLACE = 0, NT_UTF_STRICT = 1 } nt_utf_policy;

typedef struct nt_utf8_iter {
    const char *data;
    size_t size;
    size_t cursor;
    nt_utf_policy policy;
} nt_utf8_iter;

typedef struct nt_utf8_step {
    uint32_t codepoint;
    size_t byte_offset;
    size_t byte_len;
    bool malformed;
} nt_utf8_step;

/* End of input returns false with NT_OK. Strict errors leave the cursor at the invalid byte. */
NT_API void nt_utf8_iter_init(nt_utf8_iter *it, const char *utf8, size_t byte_len,
                              nt_utf_policy policy);
NT_API bool nt_utf8_iter_next(nt_utf8_iter *it, nt_utf8_step *out_step, nt_status *out_status);
NT_API nt_status nt_utf8_validate(const char *utf8, size_t byte_len, size_t *out_invalid_offset);

/* NULL output sizes the result. Lengths exclude any terminator. Input, output and maps must
 * not overlap. If provided with an output buffer, the map has room for cap entries and maps
 * each output unit to its input unit. Short buffers are left untouched and report the required
 * length. NT_UTF_REPLACE emits U+FFFD for each maximal invalid subpart. */
NT_API nt_status nt_utf8_to_utf16(const char *utf8, size_t byte_len, nt_utf_policy policy,
                                  uint16_t *out_utf16, size_t cap, size_t *out_len,
                                  uint32_t *out_src_byte_offsets);
NT_API nt_status nt_utf8_to_utf32(const char *utf8, size_t byte_len, nt_utf_policy policy,
                                  uint32_t *out_utf32, size_t cap, size_t *out_len,
                                  uint32_t *out_src_byte_offsets);
NT_API nt_status nt_utf16_to_utf8(const uint16_t *utf16, size_t len16, nt_utf_policy policy,
                                  char *out_utf8, size_t cap, size_t *out_len,
                                  uint32_t *out_src_u16_offsets);
NT_API nt_status nt_utf32_to_utf8(const uint32_t *utf32, size_t len32, nt_utf_policy policy,
                                  char *out_utf8, size_t cap, size_t *out_len);

#define NT_UNICODE_VERSION "18.0.0"

typedef enum nt_ucd_flag {
    NT_UCD_BIDI_MIRRORED = 1u << 0u,
    NT_UCD_DEFAULT_IGNORABLE = 1u << 1u,
    NT_UCD_FULL_COMPOSITION_EXCLUSION = 1u << 2u,
    NT_UCD_EMOJI = 1u << 3u,
    NT_UCD_EMOJI_PRESENTATION = 1u << 4u,
    NT_UCD_EMOJI_MODIFIER = 1u << 5u,
    NT_UCD_EMOJI_MODIFIER_BASE = 1u << 6u,
    NT_UCD_EMOJI_COMPONENT = 1u << 7u,
    NT_UCD_EXTENDED_PICTOGRAPHIC = 1u << 8u,
    NT_UCD_COMPOSITION_EXCLUSION = 1u << 9u
} nt_ucd_flag;

typedef enum nt_norm_form {
    NT_NORM_NFD = 0,
    NT_NORM_NFC = 1,
    NT_NORM_NFKD = 3,
    NT_NORM_NFKC = 4
} nt_norm_form;

typedef enum nt_norm_quick_check {
    NT_NORM_QC_YES = 0,
    NT_NORM_QC_NO = 1,
    NT_NORM_QC_MAYBE = 2
} nt_norm_quick_check;

typedef struct nt_ucd_props {
    nt_gc general_category;
    nt_script script;
    nt_bidi bidi_class;
    uint8_t canonical_combining_class;
    nt_lb line_break;
    nt_gcb grapheme_break;
    nt_wb word_break;
    nt_sb sentence_break;
    nt_jt joining_type;
    nt_hst hangul_type;
    nt_ea east_asian_width;
    nt_vo vertical_orientation;
    nt_incb indic_conjunct_break;
    uint8_t normalization_quick_check;
    uint32_t flags;
    nt_insc indic_syllabic_category;
    nt_inpc indic_positional_category;
    nt_jg joining_group;
} nt_ucd_props;

typedef enum nt_bracket_type {
    NT_BRACKET_NONE = 0,
    NT_BRACKET_OPEN = 1,
    NT_BRACKET_CLOSE = 2
} nt_bracket_type;

typedef struct nt_bidi_bracket {
    uint32_t paired;
    nt_bracket_type type;
} nt_bidi_bracket;

typedef struct nt_indic_props {
    nt_insc syllabic_category;
    nt_inpc positional_category;
    nt_incb conjunct_break;
} nt_indic_props;

NT_API nt_ucd_props nt_unicode_props(uint32_t cp);
NT_API nt_indic_props nt_unicode_indic_props(uint32_t cp);
NT_API nt_norm_quick_check nt_unicode_norm_quick_check(uint32_t cp, nt_norm_form form);
NT_API uint32_t nt_unicode_bidi_mirror(uint32_t cp);
NT_API nt_bidi_bracket nt_unicode_bidi_bracket(uint32_t cp);
/* The returned script list is immutable and valid for the life of the library. */
NT_API size_t nt_unicode_script_extensions(uint32_t cp, const nt_script **out_scripts);
NT_API size_t nt_unicode_case_fold(uint32_t cp, uint32_t out_folded[3]);

/* Each output byte maps to its source scalar. Composition uses the starter's source offset.
 * Pass NULL output to size the result. The input, output, map and scratch ranges must be disjoint.
 * An operation that needs more scratch returns NT_ERR_SCRATCH_EXHAUSTED unless ctx enables
 * NT_CONTEXT_FLAG_SCRATCH_FALLBACK. This scratch rule also applies to the bidi and script APIs. */
NT_API nt_status nt_unicode_normalize_utf8(nt_context *ctx, nt_scratch scratch, nt_norm_form form,
                                           nt_utf_policy policy, const char *utf8, size_t byte_len,
                                           char *out_utf8, size_t out_cap, size_t *out_len,
                                           uint32_t *out_src_byte_offsets, size_t offset_cap);

typedef enum nt_word_kind {
    NT_WORD_OTHER = 0,
    NT_WORD_SPACE = 1,
    NT_WORD_NUMBER = 2,
    NT_WORD_TEXT = 3
} nt_word_kind;

typedef struct nt_break_iter {
    nt_utf8_iter utf8;
    union {
        struct {
            nt_gcb previous;
            bool regional_odd;
            bool after_pictograph;
            bool after_emoji_zwj;
            bool after_linker;
        } grapheme;
        struct {
            nt_wb raw;
            nt_wb previous;
            nt_wb penultimate;
            bool regional_odd;
        } word;
        struct {
            nt_sb raw;
            nt_sb previous;
            nt_sb penultimate;
            nt_sb terminator;
            bool trailing_space;
        } sentence;
    } state;
    bool started;
    bool ended;
} nt_break_iter;

/* These iterators yield start, interior and end offsets in UTF-8 bytes. Empty input has no
 * boundaries. The input must remain immutable for the life of the iterator. */
NT_API void nt_grapheme_iter_init(nt_break_iter *it, const char *utf8, size_t byte_len,
                                  nt_utf_policy policy);
NT_API bool nt_grapheme_iter_next(nt_break_iter *it, size_t *out_offset, nt_status *out_status);
NT_API void nt_word_iter_init(nt_break_iter *it, const char *utf8, size_t byte_len,
                              nt_utf_policy policy);
/* The word kind describes the segment ending at the returned boundary. */
NT_API bool nt_word_iter_next(nt_break_iter *it, size_t *out_offset, nt_word_kind *out_kind,
                              nt_status *out_status);
NT_API void nt_sentence_iter_init(nt_break_iter *it, const char *utf8, size_t byte_len,
                                  nt_utf_policy policy);
NT_API bool nt_sentence_iter_next(nt_break_iter *it, size_t *out_offset, nt_status *out_status);

typedef enum nt_line_break_kind {
    NT_LINE_BREAK_NONE = 0,
    NT_LINE_BREAK_ALLOW = 1,
    NT_LINE_BREAK_MANDATORY = 2,
    NT_LINE_BREAK_HYPHEN = 3
} nt_line_break_kind;

typedef nt_line_break_kind (*nt_line_break_tailor_fn)(void *user, size_t offset,
                                                      nt_line_break_kind default_kind);

typedef struct nt_line_break_iter {
    nt_utf8_iter utf8;
    nt_line_break_tailor_fn tailor;
    void *tailor_user;
    uint32_t previous_cp;
    nt_lb raw;
    nt_lb previous;
    nt_lb penultimate;
    nt_lb previous_non_space;
    nt_gc previous_category;
    bool previous_wide;
    bool penultimate_wide;
    bool penultimate_aksara;
    bool initial_quote;
    bool numeric_tail;
    bool numeric_close;
    bool regional_odd;
    bool ended;
} nt_line_break_iter;

/* Yields permitted and mandatory breaks. Tailoring may alter discretionary positions.
 * Mandatory breaks include the end of text. */
NT_API void nt_line_break_iter_init(nt_line_break_iter *it, const char *utf8, size_t byte_len,
                                    nt_utf_policy policy, nt_line_break_tailor_fn tailor,
                                    void *tailor_user);
NT_API bool nt_line_break_iter_next(nt_line_break_iter *it, size_t *out_offset,
                                    nt_line_break_kind *out_kind, nt_status *out_status);

typedef enum nt_bidi_dir { NT_BIDI_LTR = 0, NT_BIDI_RTL = 1, NT_BIDI_AUTO = 2 } nt_bidi_dir;

#define NT_BIDI_REMOVED_LEVEL UINT8_MAX

typedef struct nt_bidi_run {
    size_t byte_start;
    size_t byte_end;
    uint8_t level;
} nt_bidi_run;

/* Resolve one paragraph, optionally ending with a paragraph separator or CRLF. Levels are
 * indexed by decoded scalar, including formatting controls. Logical runs omit removed controls. */
NT_API nt_status nt_bidi_resolve(nt_context *ctx, nt_scratch scratch, const char *utf8,
                                 size_t byte_len, nt_utf_policy policy, nt_bidi_dir base_dir,
                                 nt_bidi_dir *out_resolved_dir, uint8_t *out_cp_levels,
                                 size_t cp_cap, nt_bidi_run *out_runs, size_t run_cap,
                                 size_t *out_run_count, nt_error *out_err);

/* Apply line-specific whitespace resets and return visual runs from left to right. Byte offsets
 * are relative to the paragraph. Traverse scalars inside odd-level runs in reverse order. */
NT_API nt_status nt_bidi_reorder_line(nt_context *ctx, nt_scratch scratch, const char *utf8,
                                      size_t byte_len, size_t byte_start, size_t byte_end,
                                      nt_utf_policy policy, nt_bidi_dir resolved_dir,
                                      const uint8_t *cp_levels, size_t cp_count,
                                      nt_bidi_run *out_visual_runs, size_t run_cap,
                                      size_t *out_run_count);

typedef struct nt_script_run {
    size_t byte_start;
    size_t byte_end;
    nt_script script;
} nt_script_run;

typedef struct nt_vert_run {
    size_t byte_start;
    size_t byte_end;
    nt_vo orientation;
} nt_vert_run;

/* Both itemizers preserve extended grapheme boundaries. Pass NULL runs to size the result. */
NT_API nt_status nt_script_itemize(nt_context *ctx, nt_scratch scratch, const char *utf8,
                                   size_t byte_len, nt_utf_policy policy, nt_script_run *out_runs,
                                   size_t cap, size_t *out_count);
NT_API nt_status nt_vert_itemize(const char *utf8, size_t byte_len, nt_utf_policy policy,
                                 nt_vert_run *out_runs, size_t cap, size_t *out_count);

#if defined(__cplusplus)
}
#endif

#endif
