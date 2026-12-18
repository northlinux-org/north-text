#include "nt_unicode.h"

typedef bool (*NtBreakRule)(const nt_break_iter *it, nt_ucd_props next, nt_utf8_iter lookahead);
typedef void (*NtBreakConsume)(nt_break_iter *it, nt_ucd_props props);

static void break_init(nt_break_iter *it, const char *utf8, size_t byte_len, nt_utf_policy policy)
{
    if (it) {
        *it = (nt_break_iter){0};
        nt_utf8_iter_init(&it->utf8, utf8, byte_len, policy);
    }
}

static bool grapheme_control(nt_gcb type)
{
    return type == NT_GCB_CONTROL || type == NT_GCB_CR || type == NT_GCB_LF;
}

static bool grapheme_boundary(const nt_break_iter *it, nt_ucd_props next, nt_utf8_iter lookahead)
{
    (void)lookahead;
    nt_gcb left = it->state.grapheme.previous;
    nt_gcb right = next.grapheme_break;
    if (left == NT_GCB_CR && right == NT_GCB_LF) {
        return false;
    }
    if (grapheme_control(left) || grapheme_control(right)) {
        return true;
    }
    if (left == NT_GCB_L &&
        (right == NT_GCB_L || right == NT_GCB_V || right == NT_GCB_LV || right == NT_GCB_LVT)) {
        return false;
    }
    if ((left == NT_GCB_LV || left == NT_GCB_V) && (right == NT_GCB_V || right == NT_GCB_T)) {
        return false;
    }
    if ((left == NT_GCB_LVT || left == NT_GCB_T) && right == NT_GCB_T) {
        return false;
    }
    return right != NT_GCB_EXTEND && right != NT_GCB_ZWJ && right != NT_GCB_SPACINGMARK &&
           left != NT_GCB_PREPEND &&
           !(it->state.grapheme.after_linker && next.indic_conjunct_break == NT_INCB_CONSONANT) &&
           !(it->state.grapheme.after_emoji_zwj &&
             (next.flags & (uint32_t)NT_UCD_EXTENDED_PICTOGRAPHIC)) &&
           !(it->state.grapheme.regional_odd && right == NT_GCB_REGIONAL_INDICATOR);
}

static void grapheme_consume(nt_break_iter *it, nt_ucd_props props)
{
    nt_gcb type = props.grapheme_break;
    it->state.grapheme.after_emoji_zwj = it->state.grapheme.after_pictograph && type == NT_GCB_ZWJ;
    it->state.grapheme.after_pictograph =
        (props.flags & (uint32_t)NT_UCD_EXTENDED_PICTOGRAPHIC) != 0 ||
        (it->state.grapheme.after_pictograph && type == NT_GCB_EXTEND);
    if (props.indic_conjunct_break != NT_INCB_EXTEND) {
        it->state.grapheme.after_linker = props.indic_conjunct_break == NT_INCB_LINKER;
    }
    it->state.grapheme.regional_odd =
        type == NT_GCB_REGIONAL_INDICATOR && !it->state.grapheme.regional_odd;
    it->state.grapheme.previous = type;
}

static bool word_newline(nt_wb type)
{
    return type == NT_WB_CR || type == NT_WB_LF || type == NT_WB_NEWLINE;
}

static bool word_ignore(nt_wb type)
{
    return type == NT_WB_EXTEND || type == NT_WB_FORMAT || type == NT_WB_ZWJ;
}

static bool word_letter(nt_wb type) { return type == NT_WB_ALETTER || type == NT_WB_HEBREW_LETTER; }

static bool word_mid_letter(nt_wb type)
{
    return type == NT_WB_MIDLETTER || type == NT_WB_MIDNUMLET || type == NT_WB_SINGLE_QUOTE;
}

static bool word_mid_number(nt_wb type)
{
    return type == NT_WB_MIDNUM || type == NT_WB_MIDNUMLET || type == NT_WB_SINGLE_QUOTE;
}

static bool word_extendable(nt_wb type)
{
    return word_letter(type) || type == NT_WB_NUMERIC || type == NT_WB_KATAKANA;
}

static nt_wb next_word_type(nt_utf8_iter it)
{
    nt_utf8_step step;
    while (nt_utf8_iter_next(&it, &step, NULL)) {
        nt_wb type = nt_unicode_props(step.codepoint).word_break;
        if (!word_ignore(type)) {
            return type;
        }
    }
    return NT_WB_OTHER;
}

static bool word_boundary(const nt_break_iter *it, nt_ucd_props next, nt_utf8_iter lookahead)
{
    nt_wb raw = it->state.word.raw;
    nt_wb right = next.word_break;
    if (raw == NT_WB_CR && right == NT_WB_LF) {
        return false;
    }
    if (word_newline(raw) || word_newline(right)) {
        return true;
    }
    if ((raw == NT_WB_ZWJ && (next.flags & (uint32_t)NT_UCD_EXTENDED_PICTOGRAPHIC)) ||
        (raw == NT_WB_WSEGSPACE && right == NT_WB_WSEGSPACE) || word_ignore(right)) {
        return false;
    }
    nt_wb left = it->state.word.previous;
    nt_wb before = it->state.word.penultimate;
    if (word_letter(left) && (word_letter(right) || right == NT_WB_NUMERIC)) {
        return false;
    }
    if (word_letter(left) && word_mid_letter(right) && word_letter(next_word_type(lookahead))) {
        return false;
    }
    if (word_letter(before) && word_mid_letter(left) && word_letter(right)) {
        return false;
    }
    if (left == NT_WB_HEBREW_LETTER &&
        (right == NT_WB_SINGLE_QUOTE ||
         (right == NT_WB_DOUBLE_QUOTE && next_word_type(lookahead) == NT_WB_HEBREW_LETTER))) {
        return false;
    }
    if (before == NT_WB_HEBREW_LETTER && left == NT_WB_DOUBLE_QUOTE &&
        right == NT_WB_HEBREW_LETTER) {
        return false;
    }
    if (left == NT_WB_NUMERIC &&
        (right == NT_WB_NUMERIC || word_letter(right) ||
         (word_mid_number(right) && next_word_type(lookahead) == NT_WB_NUMERIC))) {
        return false;
    }
    if (before == NT_WB_NUMERIC && word_mid_number(left) && right == NT_WB_NUMERIC) {
        return false;
    }
    return !(left == NT_WB_KATAKANA && right == NT_WB_KATAKANA) &&
           !(right == NT_WB_EXTENDNUMLET &&
             (word_extendable(left) || left == NT_WB_EXTENDNUMLET)) &&
           !(left == NT_WB_EXTENDNUMLET && word_extendable(right)) &&
           !(it->state.word.regional_odd && right == NT_WB_REGIONAL_INDICATOR);
}

static void word_consume(nt_break_iter *it, nt_ucd_props props)
{
    nt_wb type = props.word_break;
    bool ignored = word_ignore(type);
    if (!ignored || word_newline(it->state.word.raw)) {
        it->state.word.penultimate = it->state.word.previous;
        it->state.word.previous = ignored ? NT_WB_OTHER : type;
        it->state.word.regional_odd =
            type == NT_WB_REGIONAL_INDICATOR && !it->state.word.regional_odd;
    }
    it->state.word.raw = type;
}

static bool sentence_para(nt_sb type)
{
    return type == NT_SB_CR || type == NT_SB_LF || type == NT_SB_SEP;
}
static bool sentence_ignore(nt_sb type) { return type == NT_SB_EXTEND || type == NT_SB_FORMAT; }
static bool sentence_term(nt_sb type) { return type == NT_SB_ATERM || type == NT_SB_STERM; }

static bool lowercase_ahead(nt_sb type, nt_utf8_iter it)
{
    nt_utf8_step step;
    while (type != NT_SB_LOWER) {
        if (type == NT_SB_OLETTER || type == NT_SB_UPPER || sentence_para(type) ||
            sentence_term(type) || !nt_utf8_iter_next(&it, &step, NULL)) {
            return false;
        }
        type = nt_unicode_props(step.codepoint).sentence_break;
    }
    return true;
}

static bool sentence_boundary(const nt_break_iter *it, nt_ucd_props next, nt_utf8_iter lookahead)
{
    nt_sb right = next.sentence_break;
    nt_sb raw = it->state.sentence.raw;
    if (raw == NT_SB_CR && right == NT_SB_LF) {
        return false;
    }
    if (sentence_para(raw)) {
        return true;
    }
    if (sentence_ignore(right) || !sentence_term(it->state.sentence.terminator)) {
        return false;
    }
    nt_sb left = it->state.sentence.previous;
    nt_sb before = it->state.sentence.penultimate;
    if (left == NT_SB_ATERM &&
        (right == NT_SB_NUMERIC ||
         (right == NT_SB_UPPER && (before == NT_SB_UPPER || before == NT_SB_LOWER)))) {
        return false;
    }
    if (right == NT_SB_SCONTINUE || sentence_term(right) || right == NT_SB_SP ||
        sentence_para(right) || (right == NT_SB_CLOSE && !it->state.sentence.trailing_space)) {
        return false;
    }
    return it->state.sentence.terminator != NT_SB_ATERM || !lowercase_ahead(right, lookahead);
}

static void sentence_consume(nt_break_iter *it, nt_ucd_props props)
{
    nt_sb type = props.sentence_break;
    bool ignored = sentence_ignore(type);
    if (!ignored || sentence_para(it->state.sentence.raw)) {
        it->state.sentence.penultimate = it->state.sentence.previous;
        it->state.sentence.previous = ignored ? NT_SB_OTHER : type;
        if (sentence_term(type)) {
            it->state.sentence.terminator = type;
            it->state.sentence.trailing_space = false;
        } else if (type == NT_SB_SP) {
            it->state.sentence.trailing_space = true;
        } else if (type != NT_SB_CLOSE || it->state.sentence.trailing_space) {
            it->state.sentence.terminator = NT_SB_OTHER;
        }
    }
    it->state.sentence.raw = type;
}

static nt_word_kind word_kind(nt_ucd_props props)
{
    if (word_letter(props.word_break) || props.word_break == NT_WB_KATAKANA ||
        props.general_category == NT_GC_LO) {
        return NT_WORD_TEXT;
    }
    if (props.word_break == NT_WB_NUMERIC) {
        return NT_WORD_NUMBER;
    }
    return props.word_break == NT_WB_WSEGSPACE || word_newline(props.word_break) ? NT_WORD_SPACE
                                                                                 : NT_WORD_OTHER;
}

static bool break_next(nt_break_iter *it, size_t *out_offset, nt_word_kind *out_kind,
                       nt_status *out_status, NtBreakRule boundary, NtBreakConsume consume)
{
    nt_status local_status;
    nt_status *status = out_status ? out_status : &local_status;
    *status = NT_OK;
    if (!it || !out_offset) {
        *status = NT_ERR_INVALID_ARGUMENT;
        return false;
    }
    if (out_kind) {
        *out_kind = NT_WORD_OTHER;
    }
    if (it->ended) {
        return false;
    }
    nt_utf8_iter lookahead = it->utf8;
    nt_utf8_step step;
    if (!it->started) {
        if (!nt_utf8_iter_next(&lookahead, &step, status)) {
            return false;
        }
        it->started = true;
        *out_offset = 0;
        return true;
    }
    bool consumed = false;
    while (nt_utf8_iter_next(&lookahead, &step, status)) {
        nt_ucd_props props = nt_unicode_props(step.codepoint);
        if (consumed && boundary(it, props, lookahead)) {
            *out_offset = step.byte_offset;
            return true;
        }
        consume(it, props);
        it->utf8 = lookahead;
        consumed = true;
        if (out_kind) {
            nt_word_kind kind = word_kind(props);
            if (kind > *out_kind) {
                *out_kind = kind;
            }
        }
    }
    if (*status != NT_OK) {
        return false;
    }
    it->ended = true;
    *out_offset = it->utf8.size;
    return true;
}

void nt_grapheme_iter_init(nt_break_iter *it, const char *utf8, size_t byte_len,
                           nt_utf_policy policy)
{
    break_init(it, utf8, byte_len, policy);
}

bool nt_grapheme_iter_next(nt_break_iter *it, size_t *out_offset, nt_status *out_status)
{
    return break_next(it, out_offset, NULL, out_status, grapheme_boundary, grapheme_consume);
}

void nt_word_iter_init(nt_break_iter *it, const char *utf8, size_t byte_len, nt_utf_policy policy)
{
    break_init(it, utf8, byte_len, policy);
}

bool nt_word_iter_next(nt_break_iter *it, size_t *out_offset, nt_word_kind *out_kind,
                       nt_status *out_status)
{
    return break_next(it, out_offset, out_kind, out_status, word_boundary, word_consume);
}

void nt_sentence_iter_init(nt_break_iter *it, const char *utf8, size_t byte_len,
                           nt_utf_policy policy)
{
    break_init(it, utf8, byte_len, policy);
}

bool nt_sentence_iter_next(nt_break_iter *it, size_t *out_offset, nt_status *out_status)
{
    return break_next(it, out_offset, NULL, out_status, sentence_boundary, sentence_consume);
}
