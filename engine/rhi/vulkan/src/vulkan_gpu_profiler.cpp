#include "aether/rhi/vulkan/vulkan_gpu_profiler.hpp"

#include <algorithm>

namespace aether::rhi::vulkan {

VulkanGpuProfiler::~VulkanGpuProfiler() {
    shutdown();
}

core::Result<void> VulkanGpuProfiler::initialize(const VulkanDevice& device,
                                                 std::uint32_t frames_in_flight) {
    device_ = &device;
    frames_in_flight_ = std::max(1U, frames_in_flight);
    const auto& caps = device.capabilities();
    supported_ = caps.timestamp_queries && caps.timestamp_period_ns > 0.0f;
    timestamp_period_ns_ = caps.timestamp_period_ns;

    if (caps.graphics_timestamp_valid_bits > 0 && caps.graphics_timestamp_valid_bits < 64) {
        valid_mask_ = (1ULL << caps.graphics_timestamp_valid_bits) - 1ULL;
    } else {
        valid_mask_ = UINT64_MAX;
    }

    frame_passes_.assign(frames_in_flight_, {});
    frame_has_data_.assign(frames_in_flight_, false);

    if (!supported_) {
        return core::Result<void>::ok();
    }

    VkQueryPoolCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    ci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    ci.queryCount = frames_in_flight_ * kQueriesPerFrame;

    const VkResult res = vkCreateQueryPool(device.handle(), &ci, nullptr, &query_pool_);
    if (res != VK_SUCCESS) {
        supported_ = false;
        return core::Result<void>::fail(
            core::ErrorCode::VulkanError,
            "vkCreateQueryPool(TIMESTAMP) failed: " + std::string(vk_result_to_string(res)));
    }
    return core::Result<void>::ok();
}

void VulkanGpuProfiler::shutdown() noexcept {
    if (device_ && query_pool_ != VK_NULL_HANDLE) {
        vkDestroyQueryPool(device_->handle(), query_pool_, nullptr);
        query_pool_ = VK_NULL_HANDLE;
    }
    frame_passes_.clear();
    frame_has_data_.clear();
    supported_ = false;
    device_ = nullptr;
}

void VulkanGpuProfiler::begin_frame(VkCommandBuffer cmd, std::uint32_t frame_index) {
    if (!supported_ || frame_index >= frames_in_flight_) return;
    frame_passes_[frame_index].clear();
    frame_has_data_[frame_index] = false;
    const std::uint32_t base = frame_index * kQueriesPerFrame;
    vkCmdResetQueryPool(cmd, query_pool_, base, kQueriesPerFrame);
    vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, query_pool_, base);
}

std::uint32_t VulkanGpuProfiler::begin_pass(VkCommandBuffer cmd,
                                            std::uint32_t frame_index,
                                            std::string name) {
    if (!supported_ || frame_index >= frames_in_flight_) return UINT32_MAX;
    auto& passes = frame_passes_[frame_index];
    if (passes.size() >= kMaxPassScopesPerFrame) return UINT32_MAX;

    const std::uint32_t idx = static_cast<std::uint32_t>(passes.size());
    const std::uint32_t base = frame_index * kQueriesPerFrame + 2;
    const std::uint32_t start_q = base + idx * 2;
    const std::uint32_t end_q = start_q + 1;
    passes.push_back(PassRecord{std::move(name), start_q, end_q});
    vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, query_pool_, start_q);
    return idx;
}

void VulkanGpuProfiler::end_pass(VkCommandBuffer cmd, std::uint32_t frame_index, std::uint32_t scope_id) {
    if (!supported_ || frame_index >= frames_in_flight_) return;
    auto& passes = frame_passes_[frame_index];
    if (scope_id >= passes.size()) return;
    vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, query_pool_, passes[scope_id].end_query);
}

void VulkanGpuProfiler::end_frame(VkCommandBuffer cmd, std::uint32_t frame_index) {
    if (!supported_ || frame_index >= frames_in_flight_) return;
    const std::uint32_t base = frame_index * kQueriesPerFrame;
    vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, query_pool_, base + 1);
    frame_has_data_[frame_index] = true;
}

void VulkanGpuProfiler::collect_results(std::uint32_t frame_index,
                                        double& out_total_ms,
                                        std::vector<profiling::GpuPassTiming>& out_passes) {
    out_total_ms = 0.0;
    out_passes.clear();
    if (!supported_ || frame_index >= frames_in_flight_ || !frame_has_data_[frame_index]) {
        return;
    }

    const auto& passes = frame_passes_[frame_index];
    const std::uint32_t used_count = static_cast<std::uint32_t>(2 + passes.size() * 2);
    const std::uint32_t base = frame_index * kQueriesPerFrame;

    // Each query returns [value, availability] because of VK_QUERY_RESULT_WITH_AVAILABILITY_BIT
    std::vector<std::uint64_t> data(used_count * 2, 0ULL);
    const VkResult res = vkGetQueryPoolResults(
        device_->handle(),
        query_pool_,
        base,
        used_count,
        data.size() * sizeof(std::uint64_t),
        data.data(),
        sizeof(std::uint64_t) * 2,
        VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);

    if (res != VK_SUCCESS && res != VK_NOT_READY) {
        return;
    }

    auto diff_ms = [&](std::uint32_t q_start, std::uint32_t q_end) -> double {
        const std::uint32_t i0 = q_start - base;
        const std::uint32_t i1 = q_end - base;
        if (i0 >= used_count || i1 >= used_count) return 0.0;
        if (data[i0 * 2 + 1] == 0 || data[i1 * 2 + 1] == 0) return 0.0;
        const std::uint64_t t0 = data[i0 * 2] & valid_mask_;
        const std::uint64_t t1 = data[i1 * 2] & valid_mask_;
        const std::uint64_t delta = (t1 >= t0) ? (t1 - t0) : 0ULL;
        return (static_cast<double>(delta) * static_cast<double>(timestamp_period_ns_)) / 1e6;
    };

    out_total_ms = diff_ms(base, base + 1);
    out_passes.reserve(passes.size());
    for (const auto& p : passes) {
        out_passes.push_back(profiling::GpuPassTiming{
            .name = p.name,
            .duration_ms = diff_ms(p.start_query, p.end_query),
        });
    }
}

} // namespace aether::rhi::vulkan
