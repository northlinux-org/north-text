option(ENABLE_ASAN "Enable AddressSanitizer" OFF)
option(ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer" OFF)
option(ENABLE_TSAN "Enable ThreadSanitizer" OFF)

if(ENABLE_ASAN AND ENABLE_TSAN)
    message(FATAL_ERROR "ASan and TSan are mutually exclusive. Use separate build directories.")
endif()

add_library(north_sanitizers INTERFACE)

if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    if(CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        if(ENABLE_ASAN)
            execute_process(
                COMMAND "${CMAKE_C_COMPILER}" /clang:--print-resource-dir
                OUTPUT_VARIABLE NORTH_CLANG_RESOURCE_DIR
                OUTPUT_STRIP_TRAILING_WHITESPACE
            )
            file(TO_CMAKE_PATH "${NORTH_CLANG_RESOURCE_DIR}/lib/windows" NORTH_CLANG_RT_DIR)
            set(NORTH_ASAN_DLL "${NORTH_CLANG_RT_DIR}/clang_rt.asan_dynamic-x86_64.dll" CACHE INTERNAL "")

            target_compile_options(north_sanitizers INTERFACE
                -fsanitize=address
                /Oy-
                /Zi
            )
            target_link_options(north_sanitizers INTERFACE
                "${NORTH_CLANG_RT_DIR}/clang_rt.asan_dynamic-x86_64.lib"
                "/WHOLEARCHIVE:${NORTH_CLANG_RT_DIR}/clang_rt.asan_static_runtime_thunk-x86_64.lib"
            )
        endif()

        if(ENABLE_FUZZERS)
            target_compile_options(north_sanitizers INTERFACE -fsanitize=fuzzer-no-link)
        endif()

        if(ENABLE_UBSAN OR ENABLE_TSAN)
            message(WARNING "UBSan and TSan are not supported on clang-cl MSVC frontend.")
        endif()
    else()
        if(ENABLE_ASAN)
            target_compile_options(north_sanitizers INTERFACE
                -fsanitize=address
                -fsanitize-address-use-after-scope
                -fno-omit-frame-pointer
                -g
                -O1
            )
            target_link_options(north_sanitizers INTERFACE -fsanitize=address)
        endif()

        if(ENABLE_UBSAN)
            target_compile_options(north_sanitizers INTERFACE
                -fsanitize=undefined
                -fno-omit-frame-pointer
                -g
                -O1
            )
            target_link_options(north_sanitizers INTERFACE -fsanitize=undefined)
        endif()

        if(ENABLE_TSAN)
            target_compile_options(north_sanitizers INTERFACE
                -fsanitize=thread
                -fno-omit-frame-pointer
                -g
                -O1
            )
            target_link_options(north_sanitizers INTERFACE -fsanitize=thread)
        endif()

        if(ENABLE_FUZZERS)
            target_compile_options(north_sanitizers INTERFACE -fsanitize=fuzzer-no-link)
        endif()
    endif()
elseif(MSVC)
    if(ENABLE_ASAN)
        target_compile_options(north_sanitizers INTERFACE
            /fsanitize=address
            /Zi
            /Oy-
        )
    endif()
    if(ENABLE_UBSAN OR ENABLE_TSAN)
        message(WARNING "UBSan and TSan are not supported natively by MSVC cl.exe.")
    endif()
endif()
