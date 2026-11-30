#pragma once

#include "aether/core/result.hpp"
#include "aether/rhi/types.hpp"
#include "aether/rhi/vulkan/vulkan_gpu_profiler.hpp"
#include "aether/rhi/vulkan/vulkan_resource_manager.hpp"

#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <vector>

namespace aether::rendergraph {

struct RGResourceId {
    std::uint32_t index{kInvalid};
    static constexpr std::uint32_t kInvalid = std::numeric_limits<std::uint32_t>::max();
    [[nodiscard]] constexpr bool valid() const noexcept { return index != kInvalid; }
    [[nodiscard]] constexpr bool operator==(const RGResourceId&) const noexcept = default;
};

struct RGPassId {
    std::uint32_t index{kInvalid};
    static constexpr std::uint32_t kInvalid = std::numeric_limits<std::uint32_t>::max();
    [[nodiscard]] constexpr bool valid() const noexcept { return index != kInvalid; }
    [[nodiscard]] constexpr bool operator==(const RGPassId&) const noexcept = default;
};

enum class RGResourceKind : std::uint8_t {
    Buffer = 0,
    Image,
};

enum class ResourceUsage : std::uint8_t {
    Undefined = 0,
    ComputeRead,
    ComputeWrite,
    ComputeReadWrite,
    StorageRead,
    VertexRead,
    IndexRead,
    UniformRead,
    SampledRead,
    ColorAttachmentWrite,
    DepthAttachmentRead,
    DepthAttachmentWrite,
    TransferSrc,
    TransferDst,
    Present,
};

[[nodiscard]] constexpr bool is_write_usage(ResourceUsage usage) noexcept {
    switch (usage) {
        case ResourceUsage::ComputeWrite:
        case ResourceUsage::ComputeReadWrite:
        case ResourceUsage::ColorAttachmentWrite:
        case ResourceUsage::DepthAttachmentWrite:
        case ResourceUsage::TransferDst:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] constexpr bool is_read_usage(ResourceUsage usage) noexcept {
    switch (usage) {
        case ResourceUsage::ComputeRead:
        case ResourceUsage::ComputeReadWrite:
        case ResourceUsage::StorageRead:
        case ResourceUsage::VertexRead:
        case ResourceUsage::IndexRead:
        case ResourceUsage::UniformRead:
        case ResourceUsage::SampledRead:
        case ResourceUsage::DepthAttachmentRead:
        case ResourceUsage::TransferSrc:
        case ResourceUsage::Present:
            return true;
        default:
            return false;
    }
}

[[nodiscard]] constexpr std::string_view to_string(ResourceUsage usage) noexcept {
    switch (usage) {
        case ResourceUsage::Undefined: return "Undefined";
        case ResourceUsage::ComputeRead: return "ComputeRead";
        case ResourceUsage::ComputeWrite: return "ComputeWrite";
        case ResourceUsage::ComputeReadWrite: return "ComputeReadWrite";
        case ResourceUsage::StorageRead: return "StorageRead";
        case ResourceUsage::VertexRead: return "VertexRead";
        case ResourceUsage::IndexRead: return "IndexRead";
        case ResourceUsage::UniformRead: return "UniformRead";
        case ResourceUsage::SampledRead: return "SampledRead";
        case ResourceUsage::ColorAttachmentWrite: return "ColorAttachmentWrite";
        case ResourceUsage::DepthAttachmentRead: return "DepthAttachmentRead";
        case ResourceUsage::DepthAttachmentWrite: return "DepthAttachmentWrite";
        case ResourceUsage::TransferSrc: return "TransferSrc";
        case ResourceUsage::TransferDst: return "TransferDst";
        case ResourceUsage::Present: return "Present";
    }
    return "Unknown";
}

struct SubresourceRange {
    std::uint32_t base_mip{0};
    std::uint32_t mip_count{1};
    std::uint32_t base_layer{0};
    std::uint32_t layer_count{1};

    [[nodiscard]] constexpr bool overlaps(const SubresourceRange& other) const noexcept {
        const bool mip_overlap = base_mip < (other.base_mip + other.mip_count) &&
                                 other.base_mip < (base_mip + mip_count);
        const bool layer_overlap = base_layer < (other.base_layer + other.layer_count) &&
                                   other.base_layer < (base_layer + layer_count);
        return mip_overlap && layer_overlap;
    }

    [[nodiscard]] constexpr bool operator==(const SubresourceRange&) const noexcept = default;
};

struct RGUsageState {
    VkPipelineStageFlags2 stage_mask{VK_PIPELINE_STAGE_2_NONE};
    VkAccessFlags2 access_mask{VK_ACCESS_2_NONE};
    VkImageLayout layout{VK_IMAGE_LAYOUT_UNDEFINED};
};

[[nodiscard]] RGUsageState map_usage_to_vulkan(ResourceUsage usage, bool is_depth_image = false) noexcept;

struct RGResourceAccess {
    RGResourceId resource{};
    ResourceUsage usage{ResourceUsage::Undefined};
    SubresourceRange subresources{};
};

struct RGResourceLifetime {
    RGResourceId resource{};
    std::string name;
    bool external{false};
    std::uint32_t first_pass_order{UINT32_MAX};
    std::uint32_t last_pass_order{0};
};

struct RGBarrierPlan {
    enum class HazardKind : std::uint8_t {
        InitialTransition,
        RAW,
        WAR,
        WAW,
        FinalTransition,
    };

    RGResourceId resource{};
    RGResourceKind kind{RGResourceKind::Image};
    HazardKind hazard{HazardKind::RAW};
    ResourceUsage src_usage{ResourceUsage::Undefined};
    ResourceUsage dst_usage{ResourceUsage::Undefined};
    SubresourceRange subresources{};
    bool is_depth{false};
};

struct RGCompiledPass {
    RGPassId pass_id{};
    std::string name;
    std::vector<RGBarrierPlan> pre_barriers;
    std::vector<RGBarrierPlan> post_barriers;
};

struct RGCompiledPlan {
    std::vector<RGCompiledPass> ordered_passes;
    std::vector<RGResourceLifetime> lifetimes;
    std::vector<std::pair<RGPassId, RGPassId>> edges;
};

class RenderGraphContext {
public:
    RenderGraphContext(VkCommandBuffer cmd,
                       const rhi::vulkan::VulkanResourceManager& resources,
                       const std::vector<rhi::BufferHandle>& transient_buffers,
                       const std::vector<rhi::ImageHandle>& transient_images,
                       const std::vector<VkImage>& external_vk_images,
                       const std::vector<VkImageView>& external_vk_views)
        : cmd_(cmd),
          resources_(resources),
          transient_buffers_(transient_buffers),
          transient_images_(transient_images),
          external_vk_images_(external_vk_images),
          external_vk_views_(external_vk_views) {}

    [[nodiscard]] VkCommandBuffer cmd() const noexcept { return cmd_; }
    [[nodiscard]] const rhi::vulkan::VulkanResourceManager& resources() const noexcept { return resources_; }
    [[nodiscard]] rhi::BufferHandle buffer_handle(RGResourceId id) const noexcept;
    [[nodiscard]] rhi::ImageHandle image_handle(RGResourceId id) const noexcept;
    [[nodiscard]] VkImage vk_image(RGResourceId id) const noexcept;
    [[nodiscard]] VkImageView vk_image_view(RGResourceId id) const noexcept;

private:
    VkCommandBuffer cmd_;
    const rhi::vulkan::VulkanResourceManager& resources_;
    const std::vector<rhi::BufferHandle>& transient_buffers_;
    const std::vector<rhi::ImageHandle>& transient_images_;
    const std::vector<VkImage>& external_vk_images_;
    const std::vector<VkImageView>& external_vk_views_;
};

class RenderGraph {
public:
    using ExecuteCallback = std::function<void(const RenderGraphContext&)>;

    void reset();

    [[nodiscard]] RGResourceId create_transient_buffer(std::string name, const rhi::BufferDesc& desc);
    [[nodiscard]] RGResourceId create_transient_image(std::string name, const rhi::ImageDesc& desc);

    [[nodiscard]] RGResourceId import_external_buffer(std::string name,
                                                      rhi::BufferHandle handle,
                                                      ResourceUsage initial_usage,
                                                      ResourceUsage final_usage);

    [[nodiscard]] RGResourceId import_external_image(std::string name,
                                                     VkImage image,
                                                     VkImageView view,
                                                     rhi::Format format,
                                                     std::uint32_t mip_levels,
                                                     std::uint32_t array_layers,
                                                     ResourceUsage initial_usage,
                                                     ResourceUsage final_usage);

    [[nodiscard]] RGResourceId import_external_image(std::string name,
                                                     rhi::ImageHandle handle,
                                                     ResourceUsage initial_usage,
                                                     ResourceUsage final_usage);

    RGPassId add_pass(std::string name,
                      std::vector<RGResourceAccess> accesses,
                      ExecuteCallback execute_fn = {},
                      std::vector<RGPassId> explicit_dependencies = {});

    [[nodiscard]] core::Result<RGCompiledPlan> compile();

    [[nodiscard]] core::Result<void> execute(VkCommandBuffer cmd,
                                             rhi::vulkan::VulkanResourceManager& resources,
                                             rhi::vulkan::VulkanGpuProfiler* gpu_profiler = nullptr,
                                             std::uint32_t frame_index = 0);

    [[nodiscard]] const RGCompiledPlan& compiled_plan() const noexcept { return compiled_plan_; }
    [[nodiscard]] std::string export_dot() const;
    [[nodiscard]] std::string export_json() const;

    void release_transient_resources(rhi::vulkan::VulkanResourceManager& resources);

private:
    struct ResourceNode {
        std::string name;
        RGResourceKind kind{RGResourceKind::Image};
        bool external{false};
        bool is_depth{false};
        std::uint32_t mip_levels{1};
        std::uint32_t array_layers{1};
        rhi::BufferDesc buffer_desc{};
        rhi::ImageDesc image_desc{};
        rhi::BufferHandle external_buffer{};
        rhi::ImageHandle external_image{};
        VkImage external_vk_image{VK_NULL_HANDLE};
        VkImageView external_vk_view{VK_NULL_HANDLE};
        ResourceUsage initial_usage{ResourceUsage::Undefined};
        ResourceUsage final_usage{ResourceUsage::Undefined};
    };

    struct PassNode {
        std::string name;
        std::vector<RGResourceAccess> accesses;
        std::vector<RGPassId> explicit_deps;
        ExecuteCallback execute_fn;
    };

    void emit_barrier_batch(VkCommandBuffer cmd,
                            const std::vector<RGBarrierPlan>& plans,
                            rhi::vulkan::VulkanResourceManager& resources) const;

    std::vector<ResourceNode> resources_;
    std::vector<PassNode> passes_;
    RGCompiledPlan compiled_plan_{};
    bool compiled_{false};

    // Cached transient resource handles allocated during execute()
    std::vector<rhi::BufferHandle> transient_buffers_;
    std::vector<rhi::ImageHandle> transient_images_;
    std::vector<VkImage> resolved_vk_images_;
    std::vector<VkImageView> resolved_vk_views_;
};

} // namespace aether::rendergraph
