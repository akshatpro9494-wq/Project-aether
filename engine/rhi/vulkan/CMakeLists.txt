add_library(aether_rhi_vulkan STATIC
    src/vulkan_context.cpp
    src/vulkan_resource_manager.cpp
    src/vulkan_swapchain.cpp
    src/vulkan_pipeline.cpp
    src/vulkan_gpu_profiler.cpp
)

add_library(aether::rhi_vulkan ALIAS aether_rhi_vulkan)

target_include_directories(aether_rhi_vulkan
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_definitions(aether_rhi_vulkan
    PUBLIC
        VK_NO_PROTOTYPES
)

target_link_libraries(aether_rhi_vulkan
    PUBLIC
        aether::rhi
        aether::platform
        aether::diagnostics
        aether::profiling
        Vulkan::Headers
        volk::volk
        GPUOpen::VulkanMemoryAllocator
)

aether_configure_target(aether_rhi_vulkan)
