function(add_north_test test_target test_source)
    set(module north_text)
    if(ARGC GREATER 2)
        set(module "${ARGV2}")
    endif()
    add_executable(${test_target} ${test_source})
    target_link_libraries(${test_target}
        PRIVATE
            ${module}
            unity
            north_warnings
            north_sanitizers
    )
    target_include_directories(${test_target}
        PRIVATE
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_SOURCE_DIR}/src"
    )
    add_test(NAME ${test_target} COMMAND ${test_target})
endfunction()

add_north_test(test_arena unit/test_arena.c)
add_north_test(test_alloc_and_diag unit/test_alloc_and_diag.c)
add_north_test(test_str8_collections unit/test_str8_collections.c)
add_north_test(test_fixed unit/test_fixed.c)
add_north_test(test_concurrency_and_jobs unit/test_concurrency_and_jobs.c)
add_north_test(test_utf unit/test_utf.c)
add_north_test(test_ucd unit/test_ucd.c)
add_north_test(test_norm unit/test_norm.c)
add_north_test(test_itemize unit/test_itemize.c)
add_north_test(test_breaks unit/test_breaks.c)
add_north_test(test_bidi unit/test_bidi.c)
add_north_test(test_font_containers unit/test_font_containers.c north_text_font)
set_tests_properties(test_font_containers PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/fonts/synthetic")
add_north_test(test_variations unit/test_variations.c)
add_north_test(test_codecs unit/test_codecs.c)
add_north_test(test_font_tables unit/test_font_tables.c north_text_font)
add_north_test(test_outlines unit/test_outlines.c north_text_outline)
set_tests_properties(test_variations test_outlines test_font_tables PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/fonts/synthetic")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/fonts/corpus/InterVariable.ttf" AND
   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/fonts/corpus/InterVariable.woff2" AND
   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/fonts/corpus/SourceSans3VF-Upright.otf" AND
   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/fonts/corpus/SourceSans3VF-Upright.woff2")
    add_north_test(test_font_corpus unit/test_font_corpus.c)
    set_tests_properties(test_font_corpus PROPERTIES WORKING_DIRECTORY
        "${CMAKE_CURRENT_SOURCE_DIR}/fonts/corpus")
endif()

add_executable(test_ucd_conformance conformance/test_ucd_conformance.c)
target_link_libraries(test_ucd_conformance PRIVATE north_text_unicode north_warnings north_sanitizers)

function(add_ucd_conformance name path)
    add_test(NAME "conformance_${name}" COMMAND test_ucd_conformance "${name}"
             "${CMAKE_SOURCE_DIR}/data/ucd/18.0.0/${path}")
    set_tests_properties("conformance_${name}" PROPERTIES SKIP_RETURN_CODE 77)
endfunction()

add_ucd_conformance(normalization ucd/NormalizationTest.txt)
add_ucd_conformance(grapheme ucd/auxiliary/GraphemeBreakTest.txt)
add_ucd_conformance(word ucd/auxiliary/WordBreakTest.txt)
add_ucd_conformance(sentence ucd/auxiliary/SentenceBreakTest.txt)
add_ucd_conformance(emoji emoji/emoji-test.txt)
add_ucd_conformance(line ucd/auxiliary/LineBreakTest.txt)
add_ucd_conformance(bidi ucd/BidiTest.txt)
add_ucd_conformance(bidi_character ucd/BidiCharacterTest.txt)
