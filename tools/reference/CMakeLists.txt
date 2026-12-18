set(NORTH_SKIA_DIR "" CACHE PATH "Path to a Skia source tree with a Release build")
set(NORTH_SKIA_OUT_DIR "${NORTH_SKIA_DIR}/out/Release" CACHE PATH "Path to built Skia libraries")

if(NOT WIN32 OR NOT EXISTS "${NORTH_SKIA_OUT_DIR}/skia.lib")
    message(FATAL_ERROR "The outline reference requires a Windows Skia build with DirectWrite")
endif()

add_executable(dump_skia_outlines dump_skia_outlines.cpp)
target_compile_features(dump_skia_outlines PRIVATE cxx_std_20)
target_compile_definitions(dump_skia_outlines PRIVATE SK_RELEASE SK_TYPEFACE_FACTORY_DIRECTWRITE)
target_include_directories(dump_skia_outlines SYSTEM PRIVATE "${NORTH_SKIA_DIR}")
target_link_libraries(dump_skia_outlines PRIVATE north_text_outline
    "${NORTH_SKIA_OUT_DIR}/skia.lib" dwrite ole32 gdi32 user32 advapi32)
