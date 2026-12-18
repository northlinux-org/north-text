#include "unicode/nt_ucd_internal.h"

typedef struct NtUcdProfile {
    uint32_t words[3];
} NtUcdProfile;

typedef struct NtUcdMap {
    uint32_t cp;
    uint32_t value;
} NtUcdMap;

typedef struct NtUcdRange {
    uint32_t first;
    uint32_t last;
    uint16_t start;
    uint8_t length;
} NtUcdRange;

typedef struct NtUcdSequence {
    uint32_t cp;
    uint16_t start;
    uint8_t length;
    bool compatibility;
} NtUcdSequence;

typedef struct NtUcdComposition {
    uint64_t pair;
    uint32_t composed;
} NtUcdComposition;

#include "gen/nt_ucd_tables.inc"

#define NT_COUNT(array) (sizeof(array) / sizeof((array)[0]))

nt_ucd_props nt_unicode_props(uint32_t cp)
{
    if (cp > 0x10FFFFu) {
        return (nt_ucd_props){0};
    }
    uint32_t mid = ucd_top[cp >> 12u];
    uint32_t leaf = ucd_mid[(mid << 6u) | ((cp >> 6u) & 63u)];
    const NtUcdProfile *profile = &ucd_profiles[ucd_leaf[(leaf << 6u) | (cp & 63u)]];
    uint32_t a = profile->words[0];
    uint32_t b = profile->words[1];
    uint32_t c = profile->words[2];
    return (nt_ucd_props){
        .general_category = (nt_gc)(a & 31u),
        .script = (nt_script)((a >> 5u) & 255u),
        .bidi_class = (nt_bidi)((a >> 13u) & 31u),
        .canonical_combining_class = (uint8_t)((a >> 18u) & 255u),
        .line_break = (nt_lb)(a >> 26u),
        .grapheme_break = (nt_gcb)(b & 15u),
        .word_break = (nt_wb)((b >> 4u) & 31u),
        .sentence_break = (nt_sb)((b >> 9u) & 15u),
        .joining_type = (nt_jt)((b >> 13u) & 7u),
        .hangul_type = (nt_hst)((b >> 16u) & 7u),
        .east_asian_width = (nt_ea)((b >> 19u) & 7u),
        .vertical_orientation = (nt_vo)((b >> 22u) & 3u),
        .indic_conjunct_break = (nt_incb)((b >> 24u) & 3u),
        .normalization_quick_check = (uint8_t)(b >> 26u),
        .flags = c & 1023u,
        .indic_syllabic_category = (nt_insc)((c >> 10u) & 63u),
        .indic_positional_category = (nt_inpc)((c >> 16u) & 15u),
        .joining_group = (nt_jg)(c >> 20u),
    };
}

nt_indic_props nt_unicode_indic_props(uint32_t cp)
{
    nt_ucd_props props = nt_unicode_props(cp);
    return (nt_indic_props){props.indic_syllabic_category, props.indic_positional_category,
                            props.indic_conjunct_break};
}

nt_norm_quick_check nt_unicode_norm_quick_check(uint32_t cp, nt_norm_form form)
{
    if (form != NT_NORM_NFD && form != NT_NORM_NFC && form != NT_NORM_NFKD &&
        form != NT_NORM_NFKC) {
        return NT_NORM_QC_NO;
    }
    uint32_t quick_check = nt_unicode_props(cp).normalization_quick_check;
    uint32_t mask = form == NT_NORM_NFD || form == NT_NORM_NFKD ? 1u : 3u;
    return (nt_norm_quick_check)((quick_check >> (unsigned)form) & mask);
}

static uint32_t map_lookup(const NtUcdMap *map, size_t count, uint32_t cp, uint32_t missing)
{
    size_t first = 0;
    while (first < count) {
        size_t mid = first + (count - first) / 2;
        if (map[mid].cp == cp) {
            return map[mid].value;
        }
        if (map[mid].cp < cp) {
            first = mid + 1;
        } else {
            count = mid;
        }
    }
    return missing;
}

uint32_t nt_unicode_bidi_mirror(uint32_t cp)
{
    return map_lookup(ucd_mirrors, NT_COUNT(ucd_mirrors), cp, cp);
}

nt_bidi_bracket nt_unicode_bidi_bracket(uint32_t cp)
{
    uint32_t value = map_lookup(ucd_brackets, NT_COUNT(ucd_brackets), cp, 0);
    return (nt_bidi_bracket){value ? value >> 2u : cp, (nt_bracket_type)(value & 3u)};
}

size_t nt_ucd_bracket_slot(uint32_t cp)
{
    _Static_assert(NT_COUNT(ucd_brackets) <= NT_UCD_BRACKET_SLOTS, "UCD bracket slots");
    size_t first = 0;
    size_t end = NT_COUNT(ucd_brackets);
    while (first < end) {
        size_t mid = first + (end - first) / 2;
        if (ucd_brackets[mid].cp == cp) {
            return mid;
        }
        if (ucd_brackets[mid].cp < cp) {
            first = mid + 1;
        } else {
            end = mid;
        }
    }
    return NT_UCD_BRACKET_SLOTS;
}

size_t nt_unicode_script_extensions(uint32_t cp, const nt_script **out_scripts)
{
    size_t first = 0;
    size_t end = NT_COUNT(ucd_script_ranges);
    while (first < end) {
        size_t mid = first + (end - first) / 2;
        const NtUcdRange *range = &ucd_script_ranges[mid];
        if (cp < range->first) {
            end = mid;
        } else if (cp > range->last) {
            first = mid + 1;
        } else {
            if (out_scripts) {
                *out_scripts = &ucd_scripts[range->start];
            }
            return range->length;
        }
    }
    if (out_scripts) {
        *out_scripts = &ucd_single_scripts[nt_unicode_props(cp).script];
    }
    return 1;
}

nt_script nt_ucd_script_value(unsigned index)
{
    return index < NT_COUNT(ucd_single_scripts) ? ucd_single_scripts[index] : NT_SCRIPT_ZZZZ;
}

static const NtUcdSequence *find_sequence(const NtUcdSequence *table, size_t count, uint32_t cp)
{
    size_t first = 0;
    while (first < count) {
        size_t mid = first + (count - first) / 2;
        if (table[mid].cp == cp) {
            return &table[mid];
        }
        if (table[mid].cp < cp) {
            first = mid + 1;
        } else {
            count = mid;
        }
    }
    return NULL;
}

size_t nt_unicode_case_fold(uint32_t cp, uint32_t out_folded[3])
{
    const NtUcdSequence *fold = find_sequence(ucd_fold, NT_COUNT(ucd_fold), cp);
    if (!fold) {
        out_folded[0] = cp;
        return 1;
    }
    for (size_t i = 0; i < fold->length; ++i) {
        out_folded[i] = ucd_fold_pool[fold->start + i];
    }
    return fold->length;
}

size_t nt_ucd_decompose(uint32_t cp, bool compatibility, const uint32_t **out)
{
    const NtUcdSequence *entry = find_sequence(ucd_decomp, NT_COUNT(ucd_decomp), cp);
    if (!entry || (!compatibility && entry->compatibility)) {
        return 0;
    }
    *out = &ucd_decomp_pool[entry->start];
    return entry->length;
}

uint32_t nt_ucd_compose(uint32_t left, uint32_t right)
{
    uint64_t pair = ((uint64_t)left << 21u) | right;
    size_t first = 0;
    size_t end = NT_COUNT(ucd_compositions);
    while (first < end) {
        size_t mid = first + (end - first) / 2;
        if (ucd_compositions[mid].pair == pair) {
            return ucd_compositions[mid].composed;
        }
        if (ucd_compositions[mid].pair < pair) {
            first = mid + 1;
        } else {
            end = mid;
        }
    }
    return 0;
}
