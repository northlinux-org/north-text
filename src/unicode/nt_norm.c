#include "base/nt_str8.h"
#include "unicode/nt_ucd_internal.h"
#include "unicode/nt_unicode_internal.h"

#define HANGUL_S_BASE 0xAC00u
#define HANGUL_L_BASE 0x1100u
#define HANGUL_V_BASE 0x1161u
#define HANGUL_T_BASE 0x11A7u
#define HANGUL_L_COUNT 19u
#define HANGUL_V_COUNT 21u
#define HANGUL_T_COUNT 28u
#define HANGUL_N_COUNT (HANGUL_V_COUNT * HANGUL_T_COUNT)
#define HANGUL_S_COUNT (HANGUL_L_COUNT * HANGUL_N_COUNT)

typedef struct NtNormScalar {
    size_t offset;
    uint32_t cp;
    uint8_t ccc;
} NtNormScalar;

static size_t hangul_decompose(uint32_t cp, uint32_t out[3])
{
    if (cp < HANGUL_S_BASE || cp >= HANGUL_S_BASE + HANGUL_S_COUNT) {
        return 0;
    }
    uint32_t index = cp - HANGUL_S_BASE;
    out[0] = HANGUL_L_BASE + index / HANGUL_N_COUNT;
    out[1] = HANGUL_V_BASE + index % HANGUL_N_COUNT / HANGUL_T_COUNT;
    out[2] = HANGUL_T_BASE + index % HANGUL_T_COUNT;
    return out[2] == HANGUL_T_BASE ? 2 : 3;
}

static uint32_t compose_pair(uint32_t left, uint32_t right)
{
    if (left >= HANGUL_L_BASE && left < HANGUL_L_BASE + HANGUL_L_COUNT && right >= HANGUL_V_BASE &&
        right < HANGUL_V_BASE + HANGUL_V_COUNT) {
        return HANGUL_S_BASE + (left - HANGUL_L_BASE) * HANGUL_N_COUNT +
               (right - HANGUL_V_BASE) * HANGUL_T_COUNT;
    }
    if (left >= HANGUL_S_BASE && left < HANGUL_S_BASE + HANGUL_S_COUNT &&
        (left - HANGUL_S_BASE) % HANGUL_T_COUNT == 0 && right > HANGUL_T_BASE &&
        right < HANGUL_T_BASE + HANGUL_T_COUNT) {
        return left + right - HANGUL_T_BASE;
    }
    return nt_ucd_compose(left, right);
}

static bool decompose(uint32_t cp, size_t offset, bool compatibility, NtNormScalar *scalars,
                      size_t *count)
{
    uint32_t hangul[3];
    const uint32_t *parts = hangul;
    size_t length = hangul_decompose(cp, hangul);
    if (!length) {
        length = nt_ucd_decompose(cp, compatibility, &parts);
    }
    if (length) {
        for (size_t i = 0; i < length; ++i) {
            if (!decompose(parts[i], offset, compatibility, scalars, count)) {
                return false;
            }
        }
        return true;
    }
    if (*count == SIZE_MAX) {
        return false;
    }
    if (scalars) {
        uint8_t ccc = nt_unicode_props(cp).canonical_combining_class;
        scalars[*count] = (NtNormScalar){offset, cp, ccc};
    }
    ++(*count);
    return true;
}

static nt_status decompose_text(nt_utf8_iter it, bool compatibility, NtNormScalar *scalars,
                                size_t *count)
{
    nt_utf8_step step;
    nt_status status;
    *count = 0;
    while (nt_utf8_iter_next(&it, &step, &status)) {
        if (!decompose(step.codepoint, step.byte_offset, compatibility, scalars, count)) {
            return NT_ERR_OVERFLOW;
        }
    }
    return status;
}

static void canonical_order(NtNormScalar *values, size_t count)
{
    for (size_t i = 1; i < count; ++i) {
        NtNormScalar value = values[i];
        if (value.ccc == 0 || values[i - 1].ccc <= value.ccc) {
            continue;
        }
        size_t dest = i;
        do {
            values[dest] = values[dest - 1];
            --dest;
        } while (dest && values[dest - 1].ccc > value.ccc);
        values[dest] = value;
    }
}

static size_t canonical_compose(NtNormScalar *values, size_t count)
{
    size_t starter = SIZE_MAX;
    size_t written = 0;
    uint8_t previous = 0;
    for (size_t i = 0; i < count; ++i) {
        NtNormScalar value = values[i];
        if (starter != SIZE_MAX && (previous == 0 || previous < value.ccc)) {
            uint32_t composed = compose_pair(values[starter].cp, value.cp);
            if (composed) {
                values[starter].cp = composed;
                continue;
            }
        }
        if (!value.ccc) {
            starter = written;
        }
        values[written++] = value;
        previous = value.ccc;
    }
    return written;
}

static nt_status quick_check(nt_utf8_iter it, nt_norm_form form, bool *unchanged)
{
    uint8_t previous = 0;
    nt_utf8_step step;
    nt_status status;
    *unchanged = true;
    while (nt_utf8_iter_next(&it, &step, &status)) {
        uint8_t ccc = nt_unicode_props(step.codepoint).canonical_combining_class;
        if (step.malformed || (ccc && previous > ccc) ||
            nt_unicode_norm_quick_check(step.codepoint, form) != NT_NORM_QC_YES) {
            *unchanged = false;
        }
        previous = ccc;
    }
    return status;
}

static nt_status output_size(size_t count, size_t *out_len, const char *out, size_t capacity,
                             const uint32_t *map, size_t map_capacity)
{
    *out_len = count;
    return (out && count > capacity) || (map && count > map_capacity) ? NT_ERR_BUFFER_TOO_SMALL
                                                                      : NT_OK;
}

static void write_unchanged(nt_utf8_iter it, char *out, uint32_t *map)
{
    nt_utf8_step step;
    while (nt_utf8_iter_next(&it, &step, NULL)) {
        for (size_t i = 0; i < step.byte_len; ++i) {
            size_t index = step.byte_offset + i;
            if (out) {
                out[index] = it.data[index];
            }
            if (map) {
                map[index] = (uint32_t)step.byte_offset;
            }
        }
    }
}

static nt_status write_normalized(const NtNormScalar *values, size_t count, char *out,
                                  size_t capacity, uint32_t *map, size_t map_capacity,
                                  size_t *out_len)
{
    size_t length = 0;
    uint8_t bytes[4];
    for (size_t i = 0; i < count; ++i) {
        size_t units = nt_utf8_encode(bytes, values[i].cp);
        if (length > SIZE_MAX - units) {
            return NT_ERR_OVERFLOW;
        }
        length += units;
    }
    nt_status status = output_size(length, out_len, out, capacity, map, map_capacity);
    if (status != NT_OK || (!out && !map)) {
        return status;
    }
    size_t offset = 0;
    for (size_t i = 0; i < count; ++i) {
        size_t units = nt_utf8_encode(bytes, values[i].cp);
        for (size_t j = 0; j < units; ++j, ++offset) {
            if (out) {
                ((unsigned char *)out)[offset] = bytes[j];
            }
            if (map) {
                map[offset] = (uint32_t)values[i].offset;
            }
        }
    }
    return NT_OK;
}

nt_status nt_unicode_normalize_utf8(nt_context *ctx, nt_scratch scratch, nt_norm_form form,
                                    nt_utf_policy policy, const char *utf8, size_t byte_len,
                                    char *out_utf8, size_t out_cap, size_t *out_len,
                                    uint32_t *out_src_byte_offsets, size_t offset_cap)
{
    if (!out_len || (scratch.size && !scratch.data) ||
        (form != NT_NORM_NFD && form != NT_NORM_NFC && form != NT_NORM_NFKD &&
         form != NT_NORM_NFKC)) {
        return NT_ERR_INVALID_ARGUMENT;
    }
    *out_len = 0;
    if (out_src_byte_offsets && byte_len && byte_len - 1 > UINT32_MAX) {
        return NT_ERR_OVERFLOW;
    }
    nt_utf8_iter it;
    nt_utf8_iter_init(&it, utf8, byte_len, policy);
    bool unchanged;
    nt_status status = quick_check(it, form, &unchanged);
    if (status != NT_OK) {
        return status;
    }
    if (unchanged) {
        status =
            output_size(byte_len, out_len, out_utf8, out_cap, out_src_byte_offsets, offset_cap);
        if (status == NT_OK && (out_utf8 || out_src_byte_offsets)) {
            write_unchanged(it, out_utf8, out_src_byte_offsets);
        }
        return status;
    }

    bool compatibility = form == NT_NORM_NFKD || form == NT_NORM_NFKC;
    size_t count;
    status = decompose_text(it, compatibility, NULL, &count);
    if (status != NT_OK || count > SIZE_MAX / sizeof(NtNormScalar)) {
        return status != NT_OK ? status : NT_ERR_OVERFLOW;
    }
    NtArena arena = nt_unicode_scratch_arena(ctx, scratch);
    NtNormScalar *values = nt_arena_push_array(&arena, NtNormScalar, count);
    if (!values) {
        status = nt_arena_last_failure_status(&arena);
    } else {
        status = decompose_text(it, compatibility, values, &count);
        if (status == NT_OK) {
            canonical_order(values, count);
            if (form == NT_NORM_NFC || form == NT_NORM_NFKC) {
                count = canonical_compose(values, count);
            }
            status = write_normalized(values, count, out_utf8, out_cap, out_src_byte_offsets,
                                      offset_cap, out_len);
        }
    }
    nt_arena_destroy(&arena);
    return status;
}
