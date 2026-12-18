add_library(north_text_base STATIC
    base/nt_alloc.c
    base/nt_arena.c
    base/nt_collections.c
    base/nt_context.c
    base/nt_diag.c
    base/nt_pool.c
    base/nt_str8.c
    base/nt_thread.c
)

target_compile_features(north_text_base PUBLIC c_std_11)

target_include_directories(north_text_base
    PUBLIC
        "${CMAKE_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(north_text_base
    PRIVATE
        north_warnings
        north_deterministic
        north_sanitizers
)

if(NOT WIN32)
    find_package(Threads REQUIRED)
    target_link_libraries(north_text_base PRIVATE Threads::Threads)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(north_text_base PRIVATE _GNU_SOURCE)
    endif()
endif()

add_library(north_text_unicode STATIC
    unicode/nt_utf.c
    unicode/nt_ucd.c
    unicode/nt_norm.c
    unicode/nt_break.c
    unicode/nt_line_break.c
    unicode/nt_bidi.c
    unicode/nt_itemize.c
)
target_link_libraries(north_text_unicode
    PUBLIC north_text_base
    PRIVATE north_warnings north_deterministic north_sanitizers
)

add_library(north_text_font STATIC
    font/nt_font.c
    font/nt_cmap.c
    font/nt_tables.c
    font/nt_names.c
    font/nt_inspect.c
    font/nt_cff_data.c
    font/nt_inflate.c
    font/nt_brotli.c
    font/nt_woff.c
    font/nt_woff2.c
    font/nt_woff2_glyf.c
    font/nt_var.c
    font/nt_glyf.c
    font/nt_gvar.c
)
target_link_libraries(north_text_font
    PUBLIC north_text_unicode
    PRIVATE north_warnings north_deterministic north_sanitizers
)

add_library(north_text_outline STATIC
    outline/nt_outline.c
    outline/nt_glyf.c
    outline/nt_cff.c
)
target_link_libraries(north_text_outline
    PUBLIC north_text_font
    PRIVATE north_warnings north_deterministic north_sanitizers
)

add_library(north_text STATIC
    base/nt_umbrella.c
)

target_link_libraries(north_text
    PUBLIC
        north_text_outline
    PRIVATE
        north_warnings
        north_sanitizers
)
