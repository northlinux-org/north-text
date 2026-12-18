#ifndef NT_UCD_INTERNAL_H
#define NT_UCD_INTERNAL_H

#include "nt_unicode.h"

size_t nt_ucd_decompose(uint32_t cp, bool compatibility, const uint32_t **out);
uint32_t nt_ucd_compose(uint32_t left, uint32_t right);

#define NT_UCD_BRACKET_SLOTS 256
size_t nt_ucd_bracket_slot(uint32_t cp);
nt_script nt_ucd_script_value(unsigned index);

static inline uint32_t nt_ucd_canonical_close_bracket(uint32_t cp)
{
    return cp == 0x232Au ? 0x3009u : cp;
}

#endif
