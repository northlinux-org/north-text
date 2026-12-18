if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "ENABLE_FUZZERS requires Clang and its libFuzzer runtime.")
endif()

if(CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    execute_process(
        COMMAND "${CMAKE_C_COMPILER}" /clang:--print-resource-dir
        OUTPUT_VARIABLE NORTH_FUZZ_RESOURCE_DIR
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
    )
    file(TO_CMAKE_PATH "${NORTH_FUZZ_RESOURCE_DIR}/lib/windows" NORTH_FUZZ_RT_DIR)
    set(fuzzer_link_options
        "/LIBPATH:${NORTH_FUZZ_RT_DIR}"
        "/WHOLEARCHIVE:${NORTH_FUZZ_RT_DIR}/clang_rt.fuzzer-x86_64.lib"
    )
else()
    set(fuzzer_link_options -fsanitize=fuzzer)
endif()

function(add_north_fuzzer name library)
    add_executable(${name} ${name}.c)
    set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
    target_link_libraries(${name} PRIVATE ${library} north_warnings north_sanitizers)
    target_link_options(${name} PRIVATE ${fuzzer_link_options})
endfunction()

add_north_fuzzer(fuzz_unicode north_text_unicode)
add_north_fuzzer(fuzz_font north_text_font)
add_north_fuzzer(fuzz_outline north_text_outline)
