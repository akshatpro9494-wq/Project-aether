#pragma once

#include "aether/core/result.hpp"
#include "aether/rhi/types.hpp"
#include "aether/rhi/vulkan/vulkan_context.hpp"

#include <vk_mem_alloc.h>

#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

namespace aether::rhi::vulkan {

struct GpuBuffer {
    VkBuffer buffer{VK_NULL_HANDLE};
    VmaAllocation allocation{VK_NULL_HANDLE};
    VmaAllocationInfo alloc_info{};
    BufferDesc desc{};
    bool host_visible{false};
    bool host_coherent{false};
    VkDeviceAddress device_address{0};
};

struct GpuImage {
    VkImage image{VK_NULL_HANDLE};
    VkImageView default_view{VK_NULL_HANDLE};
    VmaAllocation allocation{VK_NULL_HANDLE};
    VmaAllocationInfo alloc_info{};
    ImageDesc desc{};
    VkFormat vk_format{VK_FORMAT_UNDEFINED};
    VkImageAspectFlags aspect_mask{VK_IMAGE_ASPECT_COLOR_BIT};
    VkImageLayout current_layout{VK_IMAGE_LAYOUT_UNDEFINED};
};

struct GpuSampler {
    VkSampler sampler{VK_NULL_HANDLE};
    SamplerDesc desc{};
};

class VulkanResourceManager {
public:
    VulkanResourceManager() = default;
    ~VulkanResourceManager();

    VulkanResourceManager(const VulkanResourceManager&) = delete;
    VulkanResourceManager& operator=(const VulkanResourceManager&) = delete;

    [[nodiscard]] core::Result<void> initialize(const VulkanDevice& device);
    void shutdown() noexcept;

    [[nodiscard]] core::Result<BufferHandle> create_buffer(const BufferDesc& desc);
    [[nodiscard]] core::Result<ImageHandle> create_image(const ImageDesc& desc);
    [[nodiscard]] core::Result<SamplerHandle> create_sampler(const SamplerDesc& desc);

    // Enqueues GPU objects for completion-tracked deferred destruction.
    void destroy_buffer(BufferHandle handle);
    void destroy_image(ImageHandle handle);
    void destroy_sampler(SamplerHandle handle);

    [[nodiscard]] GpuBuffer* get_buffer(BufferHandle handle) noexcept;
    [[nodiscard]] const GpuBuffer* get_buffer(BufferHandle handle) const noexcept;
    [[nodiscard]] GpuImage* get_image(ImageHandle handle) noexcept;
    [[nodiscard]] const GpuImage* get_image(ImageHandle handle) const noexcept;
    [[nodiscard]] GpuSampler* get_sampler(SamplerHandle handle) noexcept;
    [[nodiscard]] const GpuSampler* get_sampler(SamplerHandle handle) const noexcept;

    // Host-visible upload/flush & invalidate/readback helpers.
    [[nodiscard]] core::Result<void> write_mapped_buffer(BufferHandle handle,
                                                         const void* data,
                                                         std::size_t size_bytes,
                                                         std::size_t dst_offset = 0);
    [[nodiscard]] core::Result<void> upload_buffer_staged(BufferHandle dst,
                                                          const void* data,
                                                          std::size_t size_bytes,
                                                          std::size_t dst_offset = 0);
    [[nodiscard]] core::Result<void> readback_buffer(BufferHandle src,
                                                     void* dst_host,
                                                     std::size_t size_bytes,
                                                     std::size_t src_offset = 0);

    // Timeline semaphore tracking for safe completion-based resource retirement.
    [[nodiscard]] VkSemaphore retirement_semaphore() const noexcept { return retirement_timeline_; }
    [[nodiscard]] std::uint64_t next_submit_timeline_value() noexcept { return ++current_submit_value_; }
    [[nodiscard]] std::uint64_t latest_submitted_timeline_value() const noexcept { return current_submit_value_; }
    [[nodiscard]] core::Result<std::uint64_t> query_completed_timeline_value() const;

    // Retires only resources whose associated timeline value has completed on the GPU.
    std::size_t collect_garbage();
    // Waits for all pending work and destroys all remaining retired resources (shutdown only).
    void flush_all_retirements();

    [[nodiscard]] MemoryStatistics memory_statistics() const;
    [[nodiscard]] VmaAllocator allocator() const noexcept { return allocator_; }

private:
    template <typename T>
    struct Slot {
        T resource{};
        std::uint32_t generation{1};
        bool occupied{false};
    };

    struct PendingRetirement {
        enum class Kind : std::uint8_t { Buffer, Image, Sampler };
        Kind kind{Kind::Buffer};
        std::uint64_t retire_value{0};
        VkBuffer buffer{VK_NULL_HANDLE};
        VkImage image{VK_NULL_HANDLE};
        VkImageView image_view{VK_NULL_HANDLE};
        VkSampler sampler{VK_NULL_HANDLE};
        VmaAllocation allocation{VK_NULL_HANDLE};
    };

    void destroy_retired_entry(const PendingRetirement& entry) noexcept;

    const VulkanDevice* device_{nullptr};
    VmaAllocator allocator_{VK_NULL_HANDLE};
    VkSemaphore retirement_timeline_{VK_NULL_HANDLE};
    std::uint64_t current_submit_value_{0};

    mutable std::mutex mutex_;
    std::vector<Slot<GpuBuffer>> buffers_;
    std::vector<std::uint32_t> free_buffers_;
    std::vector<Slot<GpuImage>> images_;
    std::vector<std::uint32_t> free_images_;
    std::vector<Slot<GpuSampler>> samplers_;
    std::vector<std::uint32_t> free_samplers_;
    std::deque<PendingRetirement> pending_retirements_;
};

} // namespace aether::rhi::vulkan
