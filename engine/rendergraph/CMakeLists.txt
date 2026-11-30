add_library(aether_rendergraph STATIC
    src/render_graph.cpp
)

add_library(aether::rendergraph ALIAS aether_rendergraph)

target_include_directories(aether_rendergraph
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(aether_rendergraph
    PUBLIC
        aether::rhi
        aether::rhi_vulkan
        aether::diagnostics
        aether::profiling
)

aether_configure_target(aether_rendergraph)
