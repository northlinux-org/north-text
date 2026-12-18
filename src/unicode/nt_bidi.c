#include "base/nt_status_internal.h"
#include "nt_unicode.h"
#include "unicode/nt_ucd_internal.h"
#include "unicode/nt_unicode_internal.h"

#define BIDI_MAX_DEPTH 125u
#define BIDI_MAX_BRACKETS 63u

typedef struct NtBidiScalar {
    size_t start;
    size_t end;
    size_t isolate_link;
    size_t filtered_index;
    uint32_t cp;
    nt_bidi original;
    nt_bidi type;
    nt_bidi isolate_strong;
    uint8_t embedding;
    uint8_t level;
} NtBidiScalar;

typedef struct NtBidiWork {
    size_t index;
    size_t run_end;
    size_t run_next;
    size_t sequence_index;
    size_t bracket_close;
    bool linked;
} NtBidiWork;

typedef struct NtBidiStatus {
    nt_bidi override;
    uint8_t level;
    bool isolate;
} NtBidiStatus;

static bool isolate(nt_bidi type)
{
    return type == NT_BIDI_LRI || type == NT_BIDI_RLI || type == NT_BIDI_FSI;
}

static bool embedding(nt_bidi type)
{
    return type == NT_BIDI_LRE || type == NT_BIDI_RLE || type == NT_BIDI_LRO || type == NT_BIDI_RLO;
}

static bool paragraph_strong(nt_bidi type)
{
    return type == NT_BIDI_L || type == NT_BIDI_R || type == NT_BIDI_AL;
}

static nt_bidi direction(uint8_t level) { return level % 2u ? NT_BIDI_R : NT_BIDI_L; }

static void read_scalars(nt_utf8_iter it, size_t start, NtBidiScalar *chars)
{
    nt_utf8_step step;
    size_t i = 0;
    while (nt_utf8_iter_next(&it, &step, NULL)) {
        nt_bidi type = nt_unicode_props(step.codepoint).bidi_class;
        chars[i++] = (NtBidiScalar){
            .start = start + step.byte_offset,
            .end = start + step.byte_offset + step.byte_len,
            .isolate_link = SIZE_MAX,
            .cp = step.codepoint,
            .original = type,
            .type = type,
            .isolate_strong = NT_BIDI_ON,
        };
    }
}

static uint8_t match_isolates(NtBidiScalar *chars, size_t count, nt_bidi_dir base)
{
    size_t active = SIZE_MAX;
    nt_bidi first = NT_BIDI_ON;
    for (size_t i = 0; i < count; ++i) {
        nt_bidi type = chars[i].original;
        if (isolate(type)) {
            chars[i].isolate_link = active;
            active = i;
        } else if (type == NT_BIDI_PDI && active != SIZE_MAX) {
            size_t parent = chars[active].isolate_link;
            chars[active].isolate_link = i;
            active = parent;
        } else if (paragraph_strong(type)) {
            nt_bidi *strong = active == SIZE_MAX ? &first : &chars[active].isolate_strong;
            if (*strong == NT_BIDI_ON) {
                *strong = type;
            }
        }
    }
    while (active != SIZE_MAX) {
        size_t parent = chars[active].isolate_link;
        chars[active].isolate_link = SIZE_MAX;
        active = parent;
    }
    return (uint8_t)(base == NT_BIDI_RTL ||
                     (base == NT_BIDI_AUTO && (first == NT_BIDI_R || first == NT_BIDI_AL)));
}

static uint8_t next_embedding_level(uint8_t current, bool rtl)
{
    unsigned next = (unsigned)current + 1u;
    return (uint8_t)(next + ((next ^ (unsigned)rtl) & 1u));
}

static size_t resolve_explicit(NtBidiScalar *chars, size_t count, uint8_t base, NtBidiWork *work)
{
    NtBidiStatus stack[BIDI_MAX_DEPTH + 1u] = {{NT_BIDI_ON, base, false}};
    size_t top = 0;
    size_t overflow_isolates = 0;
    size_t overflow_embeddings = 0;
    size_t valid_isolates = 0;
    size_t filtered = 0;
    for (size_t i = 0; i < count; ++i) {
        NtBidiScalar *ch = &chars[i];
        nt_bidi type = ch->original;
        NtBidiStatus current = stack[top];
        bool starts_isolate = isolate(type);
        ch->level = NT_BIDI_REMOVED_LEVEL;
        if (starts_isolate || embedding(type)) {
            if (starts_isolate) {
                ch->embedding = current.level;
                if (current.override != NT_BIDI_ON) {
                    ch->type = current.override;
                }
                ch->filtered_index = filtered;
                work[filtered++].index = i;
            }
            bool rtl = type == NT_BIDI_RLE || type == NT_BIDI_RLO || type == NT_BIDI_RLI ||
                       (type == NT_BIDI_FSI &&
                        (ch->isolate_strong == NT_BIDI_R || ch->isolate_strong == NT_BIDI_AL));
            uint8_t next = next_embedding_level(current.level, rtl);
            if (next <= BIDI_MAX_DEPTH && !overflow_isolates && !overflow_embeddings) {
                nt_bidi override = NT_BIDI_ON;
                if (type == NT_BIDI_LRO || type == NT_BIDI_RLO) {
                    override = direction(next);
                }
                stack[++top] = (NtBidiStatus){override, next, starts_isolate};
                valid_isolates += (size_t)starts_isolate;
            } else if (starts_isolate) {
                ++overflow_isolates;
            } else if (!overflow_isolates) {
                ++overflow_embeddings;
            }
            continue;
        }
        if (type == NT_BIDI_PDF) {
            if (!overflow_isolates) {
                if (overflow_embeddings) {
                    --overflow_embeddings;
                } else if (top && !current.isolate) {
                    --top;
                }
            }
            continue;
        }
        if (type == NT_BIDI_BN) {
            continue;
        }
        if (type == NT_BIDI_PDI) {
            if (overflow_isolates) {
                --overflow_isolates;
            } else if (valid_isolates) {
                overflow_embeddings = 0;
                while (!stack[top].isolate) {
                    --top;
                }
                --top;
                --valid_isolates;
            }
            current = stack[top];
        }
        ch->embedding = type == NT_BIDI_B ? base : current.level;
        if (type != NT_BIDI_B && current.override != NT_BIDI_ON) {
            ch->type = current.override;
        }
        ch->filtered_index = filtered;
        work[filtered++].index = i;
    }
    return filtered;
}

static void build_level_runs(const NtBidiScalar *chars, NtBidiWork *work, size_t count)
{
    for (size_t start = 0; start < count;) {
        uint8_t level = chars[work[start].index].embedding;
        size_t end = start + 1;
        while (end < count && chars[work[end].index].embedding == level) {
            ++end;
        }
        work[start].run_end = end;
        work[start].run_next = SIZE_MAX;
        const NtBidiScalar *last = &chars[work[end - 1].index];
        if (isolate(last->original) && last->isolate_link != SIZE_MAX) {
            size_t target = chars[last->isolate_link].filtered_index;
            if (target >= end) {
                work[start].run_next = target;
                work[target].linked = true;
            }
        }
        start = end;
    }
}

static NtBidiScalar *sequence_char(NtBidiScalar *chars, const NtBidiWork *work, size_t i)
{
    return &chars[work[i].sequence_index];
}

static bool number_type(nt_bidi type) { return type == NT_BIDI_EN || type == NT_BIDI_AN; }

static void resolve_weak(NtBidiScalar *chars, NtBidiWork *work, size_t count, nt_bidi sos,
                         nt_bidi eos)
{
    nt_bidi previous = sos;
    nt_bidi strong = sos;
    for (size_t i = 0; i < count; ++i) {
        NtBidiScalar *ch = sequence_char(chars, work, i);
        if (ch->type == NT_BIDI_NSM) {
            ch->type = isolate(previous) || previous == NT_BIDI_PDI ? NT_BIDI_ON : previous;
        }
        previous = ch->type;
        if (ch->type == NT_BIDI_EN && strong == NT_BIDI_AL) {
            ch->type = NT_BIDI_AN;
        }
        if (paragraph_strong(ch->type)) {
            strong = ch->type;
        }
        if (ch->type == NT_BIDI_AL) {
            ch->type = NT_BIDI_R;
        }
    }
    for (size_t i = 1; i + 1 < count; ++i) {
        NtBidiScalar *ch = sequence_char(chars, work, i);
        nt_bidi left = sequence_char(chars, work, i - 1)->type;
        nt_bidi right = sequence_char(chars, work, i + 1)->type;
        if (left == right && ((ch->type == NT_BIDI_ES && left == NT_BIDI_EN) ||
                              (ch->type == NT_BIDI_CS && number_type(left)))) {
            ch->type = left;
        }
    }
    for (size_t i = 0; i < count;) {
        if (sequence_char(chars, work, i)->type != NT_BIDI_ET) {
            ++i;
            continue;
        }
        size_t first = i++;
        while (i < count && sequence_char(chars, work, i)->type == NT_BIDI_ET) {
            ++i;
        }
        nt_bidi left = first ? sequence_char(chars, work, first - 1)->type : sos;
        nt_bidi right = i < count ? sequence_char(chars, work, i)->type : eos;
        if (left == NT_BIDI_EN || right == NT_BIDI_EN) {
            for (size_t j = first; j < i; ++j) {
                sequence_char(chars, work, j)->type = NT_BIDI_EN;
            }
        }
    }
    strong = sos;
    for (size_t i = 0; i < count; ++i) {
        NtBidiScalar *ch = sequence_char(chars, work, i);
        if (ch->type == NT_BIDI_ET || ch->type == NT_BIDI_ES || ch->type == NT_BIDI_CS) {
            ch->type = NT_BIDI_ON;
        } else if (ch->type == NT_BIDI_EN && strong == NT_BIDI_L) {
            ch->type = NT_BIDI_L;
        } else if (paragraph_strong(ch->type)) {
            strong = ch->type;
        }
    }
}

static nt_bidi neutral_strong(nt_bidi type)
{
    if (number_type(type)) {
        return NT_BIDI_R;
    }
    return type == NT_BIDI_L || type == NT_BIDI_R ? type : NT_BIDI_ON;
}

static bool match_brackets(NtBidiScalar *chars, NtBidiWork *work, size_t count)
{
    struct {
        uint32_t closing;
        size_t position;
    } stack[BIDI_MAX_BRACKETS];
    size_t depth = 0;
    for (size_t i = 0; i < count; ++i) {
        work[i].bracket_close = SIZE_MAX;
        NtBidiScalar *ch = sequence_char(chars, work, i);
        if (ch->type != NT_BIDI_ON) {
            continue;
        }
        nt_bidi_bracket bracket = nt_unicode_bidi_bracket(ch->cp);
        if (bracket.type == NT_BRACKET_OPEN) {
            if (depth == BIDI_MAX_BRACKETS) {
                return false;
            }
            stack[depth].closing = nt_ucd_canonical_close_bracket(bracket.paired);
            stack[depth++].position = i;
        } else if (bracket.type == NT_BRACKET_CLOSE) {
            uint32_t closing = nt_ucd_canonical_close_bracket(ch->cp);
            for (size_t j = depth; j > 0; --j) {
                if (stack[j - 1].closing == closing) {
                    work[stack[j - 1].position].bracket_close = i;
                    depth = j - 1;
                    break;
                }
            }
        }
    }
    return true;
}

static void set_bracket_direction(NtBidiScalar *chars, NtBidiWork *work, size_t count,
                                  size_t position, nt_bidi dir)
{
    sequence_char(chars, work, position)->type = dir;
    for (size_t i = position + 1; i < count; ++i) {
        NtBidiScalar *ch = sequence_char(chars, work, i);
        if (ch->original != NT_BIDI_NSM) {
            break;
        }
        ch->type = dir;
    }
}

static void resolve_brackets(NtBidiScalar *chars, NtBidiWork *work, size_t count, nt_bidi sos,
                             nt_bidi embed)
{
    if (!match_brackets(chars, work, count)) {
        return;
    }
    nt_bidi preceding = sos;
    for (size_t i = 0; i < count; ++i) {
        size_t close = work[i].bracket_close;
        if (close != SIZE_MAX) {
            nt_bidi contents = NT_BIDI_ON;
            for (size_t j = i + 1; j < close; ++j) {
                nt_bidi strong = neutral_strong(sequence_char(chars, work, j)->type);
                if (strong != NT_BIDI_ON) {
                    contents = strong;
                    if (strong == embed) {
                        break;
                    }
                }
            }
            if (contents != NT_BIDI_ON) {
                nt_bidi resolved = contents == embed ? embed : preceding;
                set_bracket_direction(chars, work, count, i, resolved);
                set_bracket_direction(chars, work, count, close, resolved);
            }
        }
        nt_bidi strong = neutral_strong(sequence_char(chars, work, i)->type);
        if (strong != NT_BIDI_ON) {
            preceding = strong;
        }
    }
}

static void resolve_neutral(NtBidiScalar *chars, NtBidiWork *work, size_t count, nt_bidi sos,
                            nt_bidi eos, nt_bidi embed)
{
    nt_bidi left = sos;
    for (size_t i = 0; i < count;) {
        nt_bidi current = neutral_strong(sequence_char(chars, work, i)->type);
        if (current != NT_BIDI_ON) {
            left = current;
            ++i;
            continue;
        }
        size_t first = i;
        do {
            ++i;
            current = i < count ? neutral_strong(sequence_char(chars, work, i)->type) : eos;
        } while (current == NT_BIDI_ON);
        nt_bidi resolved = left == current ? left : embed;
        for (size_t j = first; j < i; ++j) {
            sequence_char(chars, work, j)->type = resolved;
        }
    }
}

static void resolve_sequences(NtBidiScalar *chars, NtBidiWork *work, size_t count, uint8_t base)
{
    build_level_runs(chars, work, count);
    for (size_t first = 0; first < count; first = work[first].run_end) {
        if (work[first].linked) {
            continue;
        }
        size_t length = 0;
        size_t end = 0;
        for (size_t run = first; run != SIZE_MAX; run = work[run].run_next) {
            end = work[run].run_end;
            for (size_t i = run; i < end; ++i) {
                work[length++].sequence_index = work[i].index;
            }
        }
        uint8_t level = chars[work[first].index].embedding;
        uint8_t before = first ? chars[work[first - 1].index].embedding : base;
        uint8_t after = base;
        if (end < count && !isolate(chars[work[end - 1].index].original)) {
            after = chars[work[end].index].embedding;
        }
        nt_bidi sos = direction(level > before ? level : before);
        nt_bidi eos = direction(level > after ? level : after);
        nt_bidi embed = direction(level);
        resolve_weak(chars, work, length, sos, eos);
        resolve_brackets(chars, work, length, sos, embed);
        resolve_neutral(chars, work, length, sos, eos, embed);
        for (size_t i = 0; i < length; ++i) {
            NtBidiScalar *ch = sequence_char(chars, work, i);
            unsigned increment;
            if (embed == NT_BIDI_L) {
                increment = ch->type == NT_BIDI_R ? 1u : (number_type(ch->type) ? 2u : 0u);
            } else {
                increment = ch->type == NT_BIDI_R ? 0u : 1u;
            }
            ch->level = (uint8_t)(level + increment);
        }
    }
}

static void reset_whitespace(NtBidiScalar *chars, size_t count, uint8_t base)
{
    size_t trailing = count;
    for (size_t i = 0; i < count; ++i) {
        if (chars[i].level == NT_BIDI_REMOVED_LEVEL) {
            continue;
        }
        nt_bidi type = chars[i].original;
        if (type == NT_BIDI_WS || type == NT_BIDI_PDI || isolate(type)) {
            if (trailing == count) {
                trailing = i;
            }
            continue;
        }
        if (type == NT_BIDI_B || type == NT_BIDI_S) {
            chars[i].level = base;
            for (size_t j = trailing; j < i; ++j) {
                if (chars[j].level != NT_BIDI_REMOVED_LEVEL) {
                    chars[j].level = base;
                }
            }
        }
        trailing = count;
    }
    for (size_t i = trailing; i < count; ++i) {
        if (chars[i].level != NT_BIDI_REMOVED_LEVEL) {
            chars[i].level = base;
        }
    }
}

static size_t emit_runs(const NtBidiScalar *chars, const size_t *order, size_t count,
                        nt_bidi_run *out)
{
    size_t written = 0;
    nt_bidi_run run = {0};
    for (size_t i = 0; i < count; ++i) {
        const NtBidiScalar *ch = &chars[order ? order[i] : i];
        if (ch->level == NT_BIDI_REMOVED_LEVEL) {
            continue;
        }
        bool reverse = order && ch->level % 2u;
        if (written && run.level == ch->level &&
            (reverse ? ch->end == run.byte_start : ch->start == run.byte_end)) {
            if (reverse) {
                run.byte_start = ch->start;
            } else {
                run.byte_end = ch->end;
            }
        } else {
            if (written && out) {
                out[written - 1] = run;
            }
            ++written;
            run = (nt_bidi_run){ch->start, ch->end, ch->level};
        }
    }
    if (written && out) {
        out[written - 1] = run;
    }
    return written;
}

static nt_status resolve_paragraph(nt_context *ctx, nt_scratch scratch, nt_utf8_iter input,
                                   nt_bidi_dir dir, nt_bidi_dir *resolved_dir, uint8_t *levels,
                                   size_t cp_cap, nt_bidi_run *runs, size_t run_cap,
                                   size_t *run_count, size_t *error_offset)
{
    if (!run_count || (scratch.size && !scratch.data) ||
        (dir != NT_BIDI_LTR && dir != NT_BIDI_RTL && dir != NT_BIDI_AUTO)) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    *run_count = 0;
    nt_utf8_iter scan = input;
    nt_utf8_step step;
    nt_status status;
    size_t count = 0;
    while (nt_utf8_iter_next(&scan, &step, &status)) {
        bool final_crlf = step.codepoint == 0x000Du && scan.size - scan.cursor == 1 &&
                          scan.data[scan.cursor] == '\n';
        if (scan.cursor != scan.size && !final_crlf &&
            nt_unicode_props(step.codepoint).bidi_class == NT_BIDI_B) {
            *error_offset = step.byte_offset;
            return NT_ERR_INVALID_ARGUMENT;
        }
        ++count;
    }
    if (status != NT_OK) {
        *error_offset = scan.cursor;
        return status;
    }
    if (levels && count > cp_cap) {
        return NT_ERR_BUFFER_TOO_SMALL;
    }
    if (!count) {
        if (resolved_dir) {
            *resolved_dir = dir == NT_BIDI_AUTO ? NT_BIDI_LTR : dir;
        }
        return NT_OK;
    }
    if (count > SIZE_MAX / sizeof(NtBidiScalar) || count > SIZE_MAX / sizeof(NtBidiWork)) {
        return NT_ERR_OVERFLOW;
    }
    NtArena arena = nt_unicode_scratch_arena(ctx, scratch);
    NtBidiScalar *chars = nt_arena_push_array(&arena, NtBidiScalar, count);
    NtBidiWork *work = nt_arena_push_array_zero(&arena, NtBidiWork, count);
    if (!chars || !work) {
        status = nt_arena_last_failure_status(&arena);
    } else {
        read_scalars(input, 0, chars);
        uint8_t base = match_isolates(chars, count, dir);
        size_t filtered = resolve_explicit(chars, count, base, work);
        resolve_sequences(chars, work, filtered, base);
        reset_whitespace(chars, count, base);
        *run_count = emit_runs(chars, NULL, count, NULL);
        if (runs && *run_count > run_cap) {
            status = NT_ERR_BUFFER_TOO_SMALL;
        } else {
            if (runs) {
                *run_count = emit_runs(chars, NULL, count, runs);
            }
            if (levels) {
                for (size_t i = 0; i < count; ++i) {
                    levels[i] = chars[i].level;
                }
            }
            if (resolved_dir) {
                *resolved_dir = base == 0 ? NT_BIDI_LTR : NT_BIDI_RTL;
            }
        }
    }
    nt_arena_destroy(&arena);
    return status;
}

nt_status nt_bidi_resolve(nt_context *ctx, nt_scratch scratch, const char *utf8, size_t byte_len,
                          nt_utf_policy policy, nt_bidi_dir base_dir, nt_bidi_dir *out_resolved_dir,
                          uint8_t *out_cp_levels, size_t cp_cap, nt_bidi_run *out_runs,
                          size_t run_cap, size_t *out_run_count, nt_error *out_err)
{
    nt_utf8_iter it;
    nt_utf8_iter_init(&it, utf8, byte_len, policy);
    size_t offset = 0;
    nt_status status =
        resolve_paragraph(ctx, scratch, it, base_dir, out_resolved_dir, out_cp_levels, cp_cap,
                          out_runs, run_cap, out_run_count, &offset);
    if (out_err) {
        if (status == NT_OK) {
            *out_err = (nt_error){0};
        } else {
            NtErrorTrace trace =
                NT_ERR_CREATE_FONT(status, NT_SUBSYSTEM_UNICODE, 0, offset, "bidi paragraph");
            nt_err_to_public(&trace, out_err);
        }
    }
    return status;
}

static size_t visual_order(const NtBidiScalar *chars, size_t count, size_t *order)
{
    unsigned highest = 0;
    unsigned lowest_odd = UINT8_MAX;
    size_t visible = 0;
    for (size_t i = 0; i < count; ++i) {
        unsigned level = chars[i].level;
        if (level == NT_BIDI_REMOVED_LEVEL) {
            continue;
        }
        order[visible++] = i;
        if (level > highest) {
            highest = level;
        }
        if (level % 2u && level < lowest_odd) {
            lowest_odd = level;
        }
    }
    for (unsigned level = highest; level >= lowest_odd; --level) {
        for (size_t start = 0; start < visible;) {
            if (chars[order[start]].level < level) {
                ++start;
                continue;
            }
            size_t end = start + 1;
            while (end < visible && chars[order[end]].level >= level) {
                ++end;
            }
            for (size_t i = start, j = end - 1; i < j; ++i, --j) {
                size_t swap = order[i];
                order[i] = order[j];
                order[j] = swap;
            }
            start = end;
        }
    }
    return visible;
}

nt_status nt_bidi_reorder_line(nt_context *ctx, nt_scratch scratch, const char *utf8,
                               size_t byte_len, size_t byte_start, size_t byte_end,
                               nt_utf_policy policy, nt_bidi_dir resolved_dir,
                               const uint8_t *cp_levels, size_t cp_count,
                               nt_bidi_run *out_visual_runs, size_t run_cap, size_t *out_run_count)
{
    if (!out_run_count || (scratch.size && !scratch.data) || (!cp_levels && cp_count) ||
        byte_start > byte_end || byte_end > byte_len ||
        (resolved_dir != NT_BIDI_LTR && resolved_dir != NT_BIDI_RTL)) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    *out_run_count = 0;
    nt_utf8_iter it;
    nt_utf8_iter_init(&it, utf8, byte_len, policy);
    nt_utf8_step step;
    nt_status status;
    size_t first = SIZE_MAX;
    size_t end = SIZE_MAX;
    size_t i = 0;
    while (nt_utf8_iter_next(&it, &step, &status)) {
        if (step.byte_offset == byte_start) {
            first = i;
        }
        if (step.byte_offset == byte_end) {
            end = i;
        }
        ++i;
    }
    if (status != NT_OK) {
        return status;
    }
    if (byte_start == byte_len) {
        first = i;
    }
    if (byte_end == byte_len) {
        end = i;
    }
    if (first == SIZE_MAX || end == SIZE_MAX || i != cp_count) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    size_t count = end - first;
    if (!count) {
        return NT_OK;
    }
    if (count > SIZE_MAX / sizeof(NtBidiScalar) || count > SIZE_MAX / sizeof(size_t)) {
        return NT_ERR_OVERFLOW;
    }
    NtArena arena = nt_unicode_scratch_arena(ctx, scratch);
    NtBidiScalar *chars = nt_arena_push_array(&arena, NtBidiScalar, count);
    size_t *order = nt_arena_push_array(&arena, size_t, count);
    if (!chars || !order) {
        status = nt_arena_last_failure_status(&arena);
    } else {
        nt_utf8_iter_init(&it, utf8 + byte_start, byte_end - byte_start, policy);
        read_scalars(it, byte_start, chars);
        for (size_t j = 0; j < count; ++j) {
            uint8_t level = cp_levels[first + j];
            if (level > BIDI_MAX_DEPTH + 1u && level != NT_BIDI_REMOVED_LEVEL) {
                status = NT_ERR_INVALID_ARGUMENT;
                break;
            }
            chars[j].level = level;
        }
        if (status == NT_OK) {
            reset_whitespace(chars, count, (uint8_t)resolved_dir);
            size_t visible = visual_order(chars, count, order);
            *out_run_count = emit_runs(chars, order, visible, NULL);
            if (out_visual_runs) {
                if (*out_run_count > run_cap) {
                    status = NT_ERR_BUFFER_TOO_SMALL;
                } else {
                    *out_run_count = emit_runs(chars, order, visible, out_visual_runs);
                }
            }
        }
    }
    nt_arena_destroy(&arena);
    return status;
}
