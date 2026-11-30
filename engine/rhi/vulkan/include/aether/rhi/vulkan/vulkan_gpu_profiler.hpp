#pragma once

#include "aether/core/result.hpp"
#include "aether/profiling/profiler.hpp"
#include "aether/rhi/vulkan/vulkan_context.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace aether::rhi::vulkan {

class VulkanGpuProfiler {
public:
    static constexpr std::uint32_t kMaxPassScopesPerFrame = 32;
    static constexpr std::uint32_t kQueriesPerFrame = 2 + kMaxPassScopesPerFrame * 2;

    VulkanGpuProfiler() = default;
    ~VulkanGpuProfiler();

    VulkanGpuProfiler(const VulkanGpuProfiler&) = delete;
    VulkanGpuProfiler& operator=(const VulkanGpuProfiler&) = delete;

    [[nodiscard]] core::Result<void> initialize(const VulkanDevice& device,
                                                std::uint32_t frames_in_flight);
    void shutdown() noexcept;

    [[nodiscard]] bool supported() const noexcept { return supported_; }

    // Resets query pool slice for `frame_index` and writes frame start timestamp.
    void begin_frame(VkCommandBuffer cmd, std::uint32_t frame_index);
    std::uint32_t begin_pass(VkCommandBuffer cmd, std::uint32_t frame_index, std::string name);
    void end_pass(VkCommandBuffer cmd, std::uint32_t frame_index, std::uint32_t scope_id);
    void end_frame(VkCommandBuffer cmd, std::uint32_t frame_index);

    // Non-blocking readback of results for `frame_index` (which completed at least `frames_in_flight` ago).
    void collect_results(std::uint32_t frame_index,
                         double& out_total_ms,
                         std::vector<profiling::GpuPassTiming>& out_passes);

private:
    struct PassRecord {
        std::string name;
        std::uint32_t start_query{0};
        std::uint32_t end_query{0};
    };

    const VulkanDevice* device_{nullptr};
    VkQueryPool query_pool_{VK_NULL_HANDLE};
    std::uint32_t frames_in_flight_{2};
    float timestamp_period_ns_{1.0f};
    std::uint64_t valid_mask_{UINT64_MAX};
    bool supported_{false};

    std::vector<std::vector<PassRecord>> frame_passes_;
    std::vector<bool> frame_has_data_;
};

} // namespace aether::rhi::vulkan
