function(north_require_submodule rel_path check_file)
    if(NOT EXISTS "${CMAKE_SOURCE_DIR}/${rel_path}/${check_file}")
        message(FATAL_ERROR "Missing submodule in ${rel_path}. Run: git submodule update --init --recursive")
    endif()
endfunction()

if(BUILD_TESTING)
    north_require_submodule(third_party/unity src/unity.c)

    add_library(unity STATIC
        third_party/unity/src/unity.c
        third_party/unity/src/unity.h
        third_party/unity/src/unity_internals.h
    )
    target_include_directories(unity SYSTEM PUBLIC
        "${CMAKE_SOURCE_DIR}/third_party/unity/src"
    )
endif()

if(EXISTS "${CMAKE_SOURCE_DIR}/third_party/Vulkan-Headers/include/vulkan/vulkan_core.h")
    add_library(Vulkan-Headers INTERFACE)
    add_library(Vulkan::Headers ALIAS Vulkan-Headers)
    target_include_directories(Vulkan-Headers SYSTEM INTERFACE
        "${CMAKE_SOURCE_DIR}/third_party/Vulkan-Headers/include"
    )
endif()
