add_executable(aether_sandbox
    src/main.cpp
)

target_link_libraries(aether_sandbox
    PRIVATE
        aether::core
        aether::diagnostics
        aether::memory
        aether::math
        aether::config
        aether::profiling
        aether::platform
        aether::jobs
        aether::ecs
        aether::rhi_vulkan
        aether::rendergraph
        aether::renderer
)

aether_configure_target(aether_sandbox)
