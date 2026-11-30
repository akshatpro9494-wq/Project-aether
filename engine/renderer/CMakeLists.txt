add_library(aether_renderer STATIC
    src/sandbox_renderer.cpp
)

add_library(aether::renderer ALIAS aether_renderer)

target_include_directories(aether_renderer
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(aether_renderer
    PUBLIC
        aether::core
        aether::math
        aether::ecs
        aether::jobs
        aether::profiling
        aether::rhi_vulkan
        aether::rendergraph
)

add_dependencies(aether_renderer aether_shaders)

target_compile_definitions(aether_renderer
    PRIVATE
        AETHER_COMPILED_SHADER_DIR="${CMAKE_BINARY_DIR}/shaders"
)

aether_configure_target(aether_renderer)
