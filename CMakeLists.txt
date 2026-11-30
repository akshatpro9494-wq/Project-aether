cmake_minimum_required(VERSION 3.24)

project(AETHER
    VERSION 0.1.0
    DESCRIPTION "PROJECT AETHER — High-Performance Cross-Platform 3D Game Engine"
    LANGUAGES CXX C
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(AETHER_BUILD_TESTS "Build automated unit and integration tests" ON)
option(AETHER_BUILD_BENCHMARKS "Build performance benchmarks" ON)
option(AETHER_BUILD_SANDBOX "Build AETHER Sandbox demonstration application" ON)
option(AETHER_ENABLE_VULKAN "Enable Vulkan 1.3 RHI backend and renderer" ON)
option(AETHER_ENABLE_PLATFORM_WINDOW "Enable GLFW windowing in platform module" ON)
option(AETHER_ENABLE_SANITIZERS "Enable ASan + UBSan on engine targets" OFF)
option(AETHER_ENABLE_LTO "Enable Link-Time Optimization on Release builds" OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")
include(CompilerWarnings)
include(Dependencies)

aether_configure_dependencies()

if(AETHER_ENABLE_VULKAN)
    include(SlangShaders)
endif()

# Target-scoped sanitizer / LTO helper for engine-owned targets only
function(aether_configure_target target_name)
    aether_apply_warnings(${target_name})

    if(MSVC)
        target_compile_definitions(${target_name} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
        target_compile_options(${target_name} PRIVATE /utf-8)
    endif()

    if(AETHER_ENABLE_SANITIZERS AND NOT MSVC)
        target_compile_options(${target_name} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(${target_name} PRIVATE -fsanitize=address,undefined)
    endif()

    if(AETHER_ENABLE_LTO AND CMAKE_BUILD_TYPE STREQUAL "Release")
        include(CheckIPOSupported)
        check_ipo_supported(RESULT lto_supported OUTPUT lto_error)
        if(lto_supported)
            set_property(TARGET ${target_name} PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
        endif()
    endif()
endfunction()

# Engine modules (ordered by dependency layer)
add_subdirectory(engine/core)
add_subdirectory(engine/diagnostics)
add_subdirectory(engine/memory)
add_subdirectory(engine/math)
add_subdirectory(engine/config)
add_subdirectory(engine/profiling)
add_subdirectory(engine/platform)
add_subdirectory(engine/jobs)
add_subdirectory(engine/ecs)

if(AETHER_ENABLE_VULKAN)
    add_subdirectory(shaders)
    add_subdirectory(engine/rhi)
    add_subdirectory(engine/rhi/vulkan)
    add_subdirectory(engine/rendergraph)
    add_subdirectory(engine/renderer)
endif()

if(AETHER_BUILD_SANDBOX AND AETHER_ENABLE_VULKAN)
    add_subdirectory(applications/sandbox)
endif()

if(AETHER_BUILD_TESTS OR AETHER_BUILD_BENCHMARKS)
    enable_testing()
    include(CTest)
    add_subdirectory(tests)
endif()
