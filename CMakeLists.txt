cmake_minimum_required(VERSION 3.25)

if(WIN32)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded" CACHE STRING "Static CRT" FORCE)
endif()

project(north_text VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(BUILD_TESTING "Build test suite" OFF)
option(ENABLE_FUZZERS "Build libFuzzer targets" OFF)
option(ENABLE_BENCHMARKS "Build benchmark targets" OFF)
option(NORTH_BUILD_EXAMPLES "Build example applications" ON)
option(NORTH_BUILD_REFERENCE_TOOLS "Build Skia reference golden generator" OFF)

include(CTest)
include(cmake/CompilerWarnings.cmake)
include(cmake/Sanitizers.cmake)
include(cmake/Dependencies.cmake)
include(cmake/Shaders.cmake)

add_subdirectory(src)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

if(ENABLE_FUZZERS)
    add_subdirectory(tests/fuzz)
endif()

if(NORTH_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

if(NORTH_BUILD_REFERENCE_TOOLS)
    enable_language(CXX)
    add_subdirectory(tools/reference)
endif()
