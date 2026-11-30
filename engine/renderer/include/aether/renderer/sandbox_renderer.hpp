#pragma once

#include "aether/core/result.hpp"
#include "aether/ecs/registry.hpp"
#include "aether/jobs/scheduler.hpp"
#include "aether/math/math.hpp"
#include "aether/profiling/profiler.hpp"
#include "aether/rendergraph/render_graph.hpp"
#include "aether/rhi/vulkan/vulkan_context.hpp"
#include "aether/rhi/vulkan/vulkan_gpu_profiler.hpp"
#include "aether/rhi/vulkan/vulkan_pipeline.hpp"
#include "aether/rhi/vulkan/vulkan_resource_manager.hpp"
#include "aether/rhi/vulkan/vulkan_swapchain.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace aether::renderer {

struct alignas(16) InstanceGpuData {
    math::Mat4 model{1.0f};
    math::Vec4 color{1.0f};
    math::Vec4 base_pos_and_phase{0.0f};
};

struct RendererInitConfig {
    std::uint32_t frames_in_flight{2};
    std::uint32_t max_instances{4096};
    bool enable_pipeline_cache{true};
    std::filesystem::path pipeline_cache_path{"aether_pipeline.cache"};
    std::filesystem::path shader_dir;
    bool enable_gpu_timestamps{true};
};

class SandboxRenderer {
public:
    SandboxRenderer() = default;
    ~SandboxRenderer();

    SandboxRenderer(const SandboxRenderer&) = delete;
    SandboxRenderer& operator=(const SandboxRenderer&) = delete;

    [[nodiscard]] core::Result<void> initialize(const rhi::vulkan::VulkanDevice& device,
                                                rhi::vulkan::VulkanResourceManager& resources,
                                                VkFormat swapchain_format,
                                                const RendererInitConfig& config);
    void shutdown() noexcept;

    [[nodiscard]] core::Result<void> render_frame(const rhi::vulkan::AcquiredFrame& frame,
                                                  const ecs::Registry& world,
                                                  float elapsed_seconds,
                                                  profiling::FrameProfiler* profiler);

    // Executes Compute + Geometry offscreen without a swapchain (for headless verification).
    [[nodiscard]] core::Result<void> render_headless_offscreen(const ecs::Registry& world,
                                                               std::uint32_t width,
                                                               std::uint32_t height,
                                                               float elapsed_seconds);

    [[nodiscard]] std::string last_render_graph_dot() const;
    [[nodiscard]] std::string last_render_graph_json() const;
    [[nodiscard]] std::uint32_t last_instance_count() const noexcept { return last_instance_count_; }

private:
    core::Result<void> create_mesh_buffers();
    core::Result<void> create_pipelines(VkFormat swapchain_format);
    std::uint32_t upload_ecs_instances(std::uint32_t frame_index,
                                       const ecs::Registry& world,
                                       math::Mat4& out_view_proj);

    const rhi::vulkan::VulkanDevice* device_{nullptr};
    rhi::vulkan::VulkanResourceManager* resources_{nullptr};
    RendererInitConfig config_{};
    VkFormat color_target_format_{VK_FORMAT_B8G8R8A8_SRGB};

    rhi::vulkan::VulkanPipelineCache pipeline_cache_;
    rhi::vulkan::VulkanDescriptorAllocator descriptors_;
    rhi::vulkan::VulkanGpuProfiler gpu_profiler_;
    rendergraph::RenderGraph render_graph_;

    rhi::vulkan::VulkanShaderModule comp_shader_;
    rhi::vulkan::VulkanShaderModule geom_vert_;
    rhi::vulkan::VulkanShaderModule geom_frag_;
    rhi::vulkan::VulkanShaderModule comp_vert_;
    rhi::vulkan::VulkanShaderModule comp_frag_;

    VkDescriptorSetLayout ssbo_dsl_{VK_NULL_HANDLE};
    VkDescriptorSetLayout sampler_dsl_{VK_NULL_HANDLE};
    VkPipelineLayout compute_pipe_layout_{VK_NULL_HANDLE};
    VkPipelineLayout geom_pipe_layout_{VK_NULL_HANDLE};
    VkPipelineLayout composite_pipe_layout_{VK_NULL_HANDLE};

    rhi::vulkan::VulkanPipeline compute_pipeline_;
    rhi::vulkan::VulkanPipeline geom_pipeline_;
    rhi::vulkan::VulkanPipeline composite_pipeline_;

    rhi::BufferHandle vertex_buffer_{};
    rhi::BufferHandle index_buffer_{};
    std::uint32_t index_count_{0};
    rhi::SamplerHandle linear_sampler_{};

    std::vector<rhi::BufferHandle> instance_buffers_;
    std::vector<VkDescriptorSet> ssbo_sets_;
    std::vector<VkDescriptorSet> composite_sets_;

    // Cached offscreen targets so descriptor updates are stable and resized cleanly
    rhi::ImageHandle hdr_color_target_{};
    rhi::ImageHandle depth_target_{};
    std::uint32_t cached_extent_w_{0};
    std::uint32_t cached_extent_h_{0};

    std::uint32_t last_instance_count_{0};
};

} // namespace aether::renderer
