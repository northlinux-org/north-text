#include "nt_unicode.h"

#define LB(type) (UINT64_C(1) << (unsigned)NT_LB_##type)
#define HARD (LB(BK) | LB(CR) | LB(LF) | LB(NL))
#define ALPHA (LB(AL) | LB(HL))
#define HYPHEN (LB(HY) | LB(HH))
#define AROUND_NUMBER (LB(PR) | LB(PO))
#define HANGUL (LB(JL) | LB(JV) | LB(JT) | LB(H2) | LB(H3))
#define STARTERLESS (HARD | LB(SP) | LB(ZW))
#define CLOSE (LB(CL) | LB(CP))

typedef struct NtLineScalar {
    uint32_t cp;
    nt_lb type;
    nt_gc category;
    bool wide;
} NtLineScalar;

static bool in_set(nt_lb type, uint64_t mask)
{
    return (mask & (UINT64_C(1) << (unsigned)type)) != 0;
}

static NtLineScalar line_scalar(uint32_t cp)
{
    nt_ucd_props props = nt_unicode_props(cp);
    nt_lb type = props.line_break;
    switch (type) {
    case NT_LB_AI:
    case NT_LB_SG:
    case NT_LB_XX:
        type = NT_LB_AL;
        break;
    case NT_LB_SA:
        type = props.general_category == NT_GC_MN || props.general_category == NT_GC_MC ? NT_LB_CM
                                                                                        : NT_LB_AL;
        break;
    case NT_LB_CJ:
        type = NT_LB_NS;
        break;
    default:
        break;
    }
    bool wide = props.east_asian_width == NT_EA_F || props.east_asian_width == NT_EA_W ||
                props.east_asian_width == NT_EA_H;
    return (NtLineScalar){cp, type, props.general_category, wide};
}

static bool category_inherits(nt_lb type) { return in_set(type, LB(CM) | LB(ZWJ)); }

static bool can_inherit(nt_lb previous)
{
    return previous != NT_LB_XX && !in_set(previous, STARTERLESS);
}

static NtLineScalar resolve_combining(NtLineScalar scalar)
{
    return category_inherits(scalar.type) ? (NtLineScalar){'A', NT_LB_AL, NT_GC_LU, false} : scalar;
}

static NtLineScalar next_effective(nt_utf8_iter *it, nt_lb previous)
{
    nt_utf8_step step;
    while (nt_utf8_iter_next(it, &step, NULL)) {
        NtLineScalar scalar = line_scalar(step.codepoint);
        if (!category_inherits(scalar.type) || !can_inherit(previous)) {
            return resolve_combining(scalar);
        }
    }
    return (NtLineScalar){0};
}

static bool aksara(nt_lb type, uint32_t cp)
{
    return in_set(type, LB(AK) | LB(AS)) || cp == 0x25CCu;
}

static void line_consume(nt_line_break_iter *it, NtLineScalar raw)
{
    it->raw = raw.type;
    if (category_inherits(raw.type) && can_inherit(it->previous)) {
        return;
    }
    NtLineScalar current = resolve_combining(raw);
    nt_lb type = current.type;
    nt_lb previous = it->previous;
    if (type != NT_LB_SP) {
        it->previous_non_space = type;
        it->initial_quote = type == NT_LB_QU && current.category == NT_GC_PI &&
                            in_set(previous, STARTERLESS | LB(XX) | LB(OP) | LB(QU) | LB(GL));
    }
    it->numeric_close = it->numeric_tail && in_set(type, CLOSE);
    it->numeric_tail = type == NT_LB_NU || (it->numeric_tail && in_set(type, LB(SY) | LB(IS)));
    it->regional_odd = type == NT_LB_RI && !it->regional_odd;
    it->penultimate = previous;
    it->penultimate_wide = it->previous_wide;
    it->penultimate_aksara = aksara(previous, it->previous_cp);
    it->previous = type;
    it->previous_cp = current.cp;
    it->previous_category = current.category;
    it->previous_wide = current.wide;
}

static bool line_late_rules(const nt_line_break_iter *it, NtLineScalar next, NtLineScalar after,
                            nt_utf8_iter lookahead)
{
    nt_lb left = it->previous;
    nt_lb right = next.type;
    if ((right == NT_LB_QU && (next.category != NT_GC_PI || !it->previous_wide || !after.wide)) ||
        (left == NT_LB_QU &&
         (it->previous_category != NT_GC_PF || !next.wide || !it->penultimate_wide))) {
        return false;
    }
    if (left == NT_LB_CB || right == NT_LB_CB) {
        return true;
    }
    if (in_set(left, HYPHEN) && ((in_set(it->penultimate, STARTERLESS | LB(XX) | LB(CB) | LB(GL)) &&
                                  in_set(right, ALPHA)) ||
                                 (it->penultimate == NT_LB_HL && right != NT_LB_HL))) {
        return false;
    }
    if (in_set(right, HYPHEN | LB(BA) | LB(NS) | LB(IN)) || left == NT_LB_BB ||
        (left == NT_LB_SY && right == NT_LB_HL)) {
        return false;
    }
    if ((in_set(left, ALPHA) && in_set(right, ALPHA | LB(NU) | AROUND_NUMBER)) ||
        (in_set(left, AROUND_NUMBER | LB(NU) | LB(IS)) && in_set(right, ALPHA)) ||
        (left == NT_LB_PR && in_set(right, LB(ID) | LB(EB) | LB(EM) | HANGUL)) ||
        (in_set(left, LB(ID) | LB(EB) | LB(EM) | HANGUL) && right == NT_LB_PO)) {
        return false;
    }
    if ((in_set(right, AROUND_NUMBER) && (it->numeric_tail || it->numeric_close)) ||
        (right == NT_LB_NU &&
         (it->numeric_tail || in_set(left, AROUND_NUMBER | LB(HY) | LB(IS)))) ||
        (in_set(left, AROUND_NUMBER) && right == NT_LB_OP &&
         (after.type == NT_LB_NU ||
          (after.type == NT_LB_IS && next_effective(&lookahead, after.type).type == NT_LB_NU)))) {
        return false;
    }
    if ((left == NT_LB_JL && in_set(right, LB(JL) | LB(JV) | LB(H2) | LB(H3))) ||
        (in_set(left, LB(JV) | LB(H2)) && in_set(right, LB(JV) | LB(JT))) ||
        (in_set(left, LB(JT) | LB(H3)) && right == NT_LB_JT)) {
        return false;
    }
    if ((left == NT_LB_AP && aksara(right, next.cp)) ||
        (aksara(left, it->previous_cp) &&
         (in_set(right, LB(VF) | LB(VI)) || (aksara(right, next.cp) && after.type == NT_LB_VF))) ||
        (left == NT_LB_VI && it->penultimate_aksara && (right == NT_LB_AK || next.cp == 0x25CCu))) {
        return false;
    }
    if ((in_set(left, ALPHA | LB(NU)) && right == NT_LB_OP && !next.wide) ||
        (left == NT_LB_CP && !it->previous_wide && in_set(right, ALPHA | LB(NU))) ||
        (it->regional_odd && right == NT_LB_RI)) {
        return false;
    }
    return right != NT_LB_EM ||
           (left != NT_LB_EB &&
            (it->previous_category != NT_GC_CN ||
             !(nt_unicode_props(it->previous_cp).flags & (uint32_t)NT_UCD_EXTENDED_PICTOGRAPHIC)));
}

static nt_line_break_kind line_boundary(const nt_line_break_iter *it, NtLineScalar raw,
                                        nt_utf8_iter lookahead, size_t offset)
{
    nt_lb left = it->previous;
    if (it->raw == NT_LB_CR && raw.type == NT_LB_LF) {
        return NT_LINE_BREAK_NONE;
    }
    if (in_set(left, HARD)) {
        return NT_LINE_BREAK_MANDATORY;
    }
    if (left == NT_LB_XX || in_set(raw.type, STARTERLESS)) {
        return NT_LINE_BREAK_NONE;
    }
    nt_lb significant = it->previous_non_space;
    if (significant == NT_LB_ZW) {
        return NT_LINE_BREAK_ALLOW;
    }
    if (it->raw == NT_LB_ZWJ || (can_inherit(left) && category_inherits(raw.type))) {
        return NT_LINE_BREAK_NONE;
    }
    NtLineScalar next = resolve_combining(raw);
    nt_lb right = next.type;
    if (left == NT_LB_WJ || right == NT_LB_WJ || left == NT_LB_GL) {
        return NT_LINE_BREAK_NONE;
    }
    NtLineScalar after = {0};
    if (in_set(right, LB(QU) | LB(IS) | LB(OP) | LB(AK) | LB(AS)) || next.cp == 0x25CCu) {
        after = next_effective(&lookahead, right);
    }
    bool blocked_early = (right == NT_LB_GL && !in_set(left, LB(SP) | HYPHEN)) ||
                         in_set(right, CLOSE | LB(EX) | LB(SY)) || significant == NT_LB_OP ||
                         it->initial_quote ||
                         (right == NT_LB_QU && next.category == NT_GC_PF &&
                          in_set(after.type, STARTERLESS | CLOSE | LB(XX) | LB(GL) | LB(WJ) |
                                                 LB(QU) | LB(EX) | LB(IS) | LB(SY)));
    bool decimal_after_space = left == NT_LB_SP && right == NT_LB_IS && after.type == NT_LB_NU;
    bool blocked_before_space = right == NT_LB_IS ||
                                (in_set(significant, CLOSE) && right == NT_LB_NS) ||
                                (significant == NT_LB_B2 && right == NT_LB_B2);
    bool permit =
        !blocked_early && (decimal_after_space ||
                           (!blocked_before_space &&
                            (left == NT_LB_SP || line_late_rules(it, next, after, lookahead))));
    nt_line_break_kind kind = NT_LINE_BREAK_NONE;
    if (permit) {
        kind = it->previous_cp == 0x00ADu ? NT_LINE_BREAK_HYPHEN : NT_LINE_BREAK_ALLOW;
    }
    if (it->tailor) {
        nt_line_break_kind tailored = it->tailor(it->tailor_user, offset, kind);
        if (tailored == NT_LINE_BREAK_NONE || tailored == NT_LINE_BREAK_ALLOW ||
            tailored == NT_LINE_BREAK_HYPHEN) {
            kind = tailored;
        }
    }
    return kind;
}

void nt_line_break_iter_init(nt_line_break_iter *it, const char *utf8, size_t byte_len,
                             nt_utf_policy policy, nt_line_break_tailor_fn tailor,
                             void *tailor_user)
{
    if (it) {
        *it = (nt_line_break_iter){.tailor = tailor, .tailor_user = tailor_user};
        nt_utf8_iter_init(&it->utf8, utf8, byte_len, policy);
    }
}

bool nt_line_break_iter_next(nt_line_break_iter *it, size_t *out_offset,
                             nt_line_break_kind *out_kind, nt_status *out_status)
{
    nt_status local_status;
    nt_status *status = out_status ? out_status : &local_status;
    *status = NT_OK;
    if (!it || !out_offset) {
        *status = NT_ERR_INVALID_ARGUMENT;
        return false;
    }
    if (it->ended) {
        return false;
    }
    nt_utf8_step step;
    while (nt_utf8_iter_next(&it->utf8, &step, status)) {
        NtLineScalar scalar = line_scalar(step.codepoint);
        nt_line_break_kind kind = line_boundary(it, scalar, it->utf8, step.byte_offset);
        line_consume(it, scalar);
        if (kind != NT_LINE_BREAK_NONE) {
            *out_offset = step.byte_offset;
            if (out_kind) {
                *out_kind = kind;
            }
            return true;
        }
    }
    if (*status != NT_OK) {
        return false;
    }
    it->ended = true;
    *out_offset = it->utf8.size;
    if (out_kind) {
        *out_kind = NT_LINE_BREAK_MANDATORY;
    }
    return true;
}
