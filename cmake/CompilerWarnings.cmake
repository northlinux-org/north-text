add_library(north_warnings INTERFACE)
add_library(north_deterministic INTERFACE)

if(CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(north_warnings INTERFACE
        /W4
        /WX
        /permissive-
        /utf-8
    )
    target_compile_options(north_deterministic INTERFACE
        /fp:strict
    )
elseif(MSVC)
    target_compile_options(north_warnings INTERFACE
        /W4
        /WX
        /utf-8
    )
    target_compile_options(north_deterministic INTERFACE
        /fp:strict
    )
else()
    target_compile_options(north_warnings INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        -Werror
    )
    target_compile_options(north_deterministic INTERFACE
        -ffp-contract=off
    )
endif()

if(WIN32)
    target_compile_definitions(north_warnings INTERFACE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    )
endif()
