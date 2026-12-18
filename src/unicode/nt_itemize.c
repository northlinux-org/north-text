#include "unicode/nt_ucd_internal.h"
#include "unicode/nt_unicode_internal.h"

typedef struct NtScriptSet {
    uint64_t bits[4];
} NtScriptSet;

typedef struct NtScriptBracket {
    size_t previous;
    size_t slot;
    nt_script script;
} NtScriptBracket;

static bool script_empty(NtScriptSet set)
{
    return !(set.bits[0] | set.bits[1] | set.bits[2] | set.bits[3]);
}

static void include_script(NtScriptSet *set, nt_script script)
{
    unsigned value = (unsigned)script;
    set->bits[value / 64u] |= UINT64_C(1) << (value % 64u);
}

static NtScriptSet intersect_scripts(NtScriptSet left, NtScriptSet right)
{
    NtScriptSet result;
    for (size_t i = 0; i < 4; ++i) {
        result.bits[i] = left.bits[i] & right.bits[i];
    }
    return result;
}

static nt_script preferred_script(NtScriptSet set)
{
    for (unsigned word = 0; word < 4; ++word) {
        if (set.bits[word]) {
            unsigned bit = 0;
            while (!(set.bits[word] & (UINT64_C(1) << bit))) {
                ++bit;
            }
            return nt_ucd_script_value(64u * word + bit);
        }
    }
    return NT_SCRIPT_ZYYY;
}

static NtScriptSet script_choices(uint32_t cp)
{
    NtScriptSet result = {0};
    const nt_script *scripts;
    size_t count = nt_unicode_script_extensions(cp, &scripts);
    for (size_t i = 0; i < count; ++i) {
        if (scripts[i] != NT_SCRIPT_ZYYY && scripts[i] != NT_SCRIPT_ZINH) {
            include_script(&result, scripts[i]);
        }
    }
    return result;
}

static NtScriptSet cluster_scripts(nt_utf8_iter *it, size_t end, uint32_t *out_first)
{
    NtScriptSet choices = {0};
    nt_utf8_step step;
    *out_first = 0;
    bool first = true;
    while (it->cursor < end && nt_utf8_iter_next(it, &step, NULL)) {
        if (first) {
            *out_first = step.codepoint;
            first = false;
        }
        if (script_empty(choices)) {
            choices = script_choices(step.codepoint);
        }
    }
    return choices;
}

static size_t script_pass(nt_utf8_iter utf8, NtScriptBracket *brackets, nt_script_run *out)
{
    nt_break_iter break_it;
    nt_grapheme_iter_init(&break_it, utf8.data, utf8.size, utf8.policy);
    size_t end;
    if (!nt_grapheme_iter_next(&break_it, &end, NULL)) {
        return 0;
    }
    size_t written = 0;
    size_t run_start = 0;
    size_t depth = 0;
    size_t unresolved = 0;
    size_t latest[NT_UCD_BRACKET_SLOTS] = {0};
    NtScriptSet current = {0};
    while (nt_grapheme_iter_next(&break_it, &end, NULL)) {
        size_t start = utf8.cursor;
        uint32_t first;
        NtScriptSet choices = cluster_scripts(&utf8, end, &first);
        nt_bidi_bracket bracket = nt_unicode_bidi_bracket(first);
        if (brackets && bracket.type == NT_BRACKET_CLOSE) {
            size_t slot = nt_ucd_bracket_slot(nt_ucd_canonical_close_bracket(first));
            if (slot < NT_UCD_BRACKET_SLOTS && latest[slot]) {
                size_t opening = latest[slot] - 1;
                if (opening < unresolved && brackets[opening].script != NT_SCRIPT_ZYYY) {
                    NtScriptSet paired = {0};
                    include_script(&paired, brackets[opening].script);
                    if (script_empty(choices) ||
                        !script_empty(intersect_scripts(choices, paired))) {
                        choices = paired;
                    }
                }
                while (depth > opening) {
                    --depth;
                    latest[brackets[depth].slot] = brackets[depth].previous;
                }
                if (unresolved > depth) {
                    unresolved = depth;
                }
            }
        }
        if (!script_empty(choices)) {
            NtScriptSet shared = intersect_scripts(current, choices);
            if (!script_empty(current) && script_empty(shared)) {
                nt_script script = preferred_script(current);
                if (out) {
                    out[written] = (nt_script_run){run_start, start, script};
                }
                ++written;
                for (size_t i = unresolved; i < depth; ++i) {
                    brackets[i].script = script;
                }
                unresolved = depth;
                run_start = start;
            }
            current = script_empty(shared) ? choices : shared;
        }
        if (brackets && bracket.type == NT_BRACKET_OPEN) {
            size_t slot = nt_ucd_bracket_slot(nt_ucd_canonical_close_bracket(bracket.paired));
            if (slot < NT_UCD_BRACKET_SLOTS) {
                brackets[depth] = (NtScriptBracket){latest[slot], slot, NT_SCRIPT_ZYYY};
                latest[slot] = ++depth;
            }
        }
    }
    if (out) {
        out[written] = (nt_script_run){run_start, utf8.size, preferred_script(current)};
    }
    return written + 1;
}

nt_status nt_script_itemize(nt_context *ctx, nt_scratch scratch, const char *utf8, size_t byte_len,
                            nt_utf_policy policy, nt_script_run *out_runs, size_t cap,
                            size_t *out_count)
{
    if (!out_count || (scratch.size && !scratch.data)) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    *out_count = 0;
    nt_utf8_iter input;
    nt_utf8_iter_init(&input, utf8, byte_len, policy);
    nt_utf8_iter scan = input;
    nt_utf8_step step;
    nt_status status;
    size_t openings = 0;
    while (nt_utf8_iter_next(&scan, &step, &status)) {
        openings += (size_t)(nt_unicode_bidi_bracket(step.codepoint).type == NT_BRACKET_OPEN);
    }
    if (status != NT_OK || !byte_len) {
        return status;
    }
    if (openings > SIZE_MAX / sizeof(NtScriptBracket)) {
        return NT_ERR_OVERFLOW;
    }
    NtArena arena = nt_unicode_scratch_arena(ctx, scratch);
    NtScriptBracket *brackets =
        openings ? nt_arena_push_array(&arena, NtScriptBracket, openings) : NULL;
    if (openings && !brackets) {
        status = nt_arena_last_failure_status(&arena);
    } else {
        *out_count = script_pass(input, brackets, NULL);
        if (out_runs && cap < *out_count) {
            status = NT_ERR_BUFFER_TOO_SMALL;
        } else if (out_runs) {
            *out_count = script_pass(input, brackets, out_runs);
        }
    }
    nt_arena_destroy(&arena);
    return status;
}

static nt_vo cluster_orientation(nt_utf8_iter *it, size_t end)
{
    nt_utf8_step step;
    if (!nt_utf8_iter_next(it, &step, NULL)) {
        return NT_VO_R;
    }
    nt_ucd_props props = nt_unicode_props(step.codepoint);
    nt_vo orientation = props.vertical_orientation;
    bool enclosing = props.general_category == NT_GC_ME;
    while (it->cursor < end && nt_utf8_iter_next(it, &step, NULL)) {
        enclosing = enclosing || nt_unicode_props(step.codepoint).general_category == NT_GC_ME;
    }
    return enclosing ? NT_VO_U : orientation;
}

static nt_status vertical_pass(nt_utf8_iter utf8, nt_vert_run *out, size_t *count)
{
    nt_break_iter it;
    nt_grapheme_iter_init(&it, utf8.data, utf8.size, utf8.policy);
    nt_status status;
    size_t end;
    if (!nt_grapheme_iter_next(&it, &end, &status)) {
        return status;
    }
    nt_vert_run run = {0};
    size_t written = 0;
    while (nt_grapheme_iter_next(&it, &end, &status)) {
        size_t start = utf8.cursor;
        nt_vo orientation = cluster_orientation(&utf8, end);
        if (run.byte_end && orientation != run.orientation) {
            if (out) {
                out[written] = run;
            }
            ++written;
            run.byte_start = start;
        }
        run.orientation = orientation;
        run.byte_end = end;
    }
    if (status == NT_OK) {
        if (out) {
            out[written] = run;
        }
        *count = written + 1;
    }
    return status;
}

nt_status nt_vert_itemize(const char *utf8, size_t byte_len, nt_utf_policy policy,
                          nt_vert_run *out_runs, size_t cap, size_t *out_count)
{
    if (!out_count) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    *out_count = 0;
    nt_utf8_iter input;
    nt_utf8_iter_init(&input, utf8, byte_len, policy);
    nt_status status = vertical_pass(input, NULL, out_count);
    if (!out_runs || status != NT_OK || !*out_count) {
        return status;
    }
    if (*out_count > cap) {
        return NT_ERR_BUFFER_TOO_SMALL;
    }
    return vertical_pass(input, out_runs, out_count);
}
