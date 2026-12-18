#ifndef NT_FONT_NT_CFF_DATA_H
#define NT_FONT_NT_CFF_DATA_H

#include "font/nt_font_internal.h"

typedef struct NtCffIndex {
    const uint8_t *offsets;
    nt_font_table_view data;
    uint32_t count;
    uint8_t width;
} NtCffIndex;

typedef struct NtCffDict {
    uint32_t charstrings;
    uint32_t charset;
    uint32_t fd_array;
    uint32_t fd_select;
    uint32_t private_offset;
    uint32_t private_size;
    uint32_t subrs;
    uint32_t vstore;
    uint32_t vsindex;
    bool has_matrix;
    double matrix[6];
} NtCffDict;

typedef struct NtCffFont {
    nt_font_table_view table;
    nt_font_table_view store;
    NtCffIndex strings;
    NtCffIndex globals;
    NtCffIndex glyphs;
    NtCffDict top;
    bool cff2;
} NtCffFont;

typedef struct NtCffProgram {
    nt_font_table_view code;
    NtCffIndex locals;
    uint32_t vsindex;
    bool has_matrix;
    double matrix[6];
} NtCffProgram;

bool nt_cff_small_integer(NtReader *reader, uint32_t op, int32_t *out);
nt_font_table_view nt_cff_object(const NtCffIndex *index, uint32_t item);
nt_status nt_cff_font_init(const nt_font_face *face, bool cff2, NtCffFont *out);
nt_status nt_cff_program(const NtCffFont *font, uint32_t glyph, NtCffProgram *out);
nt_status nt_cff_glyph_name(const nt_font_face *face, uint32_t glyph, nt_font_table_view *out);
nt_status nt_cff_seac_glyph(const NtCffFont *font, uint32_t code, uint32_t *out);

#endif
