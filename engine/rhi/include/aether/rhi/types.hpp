#pragma once

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace aether::rhi {

// Generation-packed 64-bit resource handle: lower 32 bits = slot index, upper 32 bits = generation.
template <typename Tag>
struct ResourceHandle {
    std::uint32_t index{kInvalid};
    std::uint32_t generation{0};

    static constexpr std::uint32_t kInvalid = std::numeric_limits<std::uint32_t>::max();

    [[nodiscard]] constexpr bool valid() const noexcept { return index != kInvalid; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return valid(); }
    [[nodiscard]] constexpr bool operator==(const ResourceHandle&) const noexcept = default;
    [[nodiscard]] constexpr std::uint64_t raw() const noexcept {
        return (static_cast<std::uint64_t>(generation) << 32U) | index;
    }
};

struct BufferTag {};
struct ImageTag {};
struct ImageViewTag {};
struct SamplerTag {};
struct PipelineTag {};
struct ShaderTag {};

using BufferHandle = ResourceHandle<BufferTag>;
using ImageHandle = ResourceHandle<ImageTag>;
using ImageViewHandle = ResourceHandle<ImageViewTag>;
using SamplerHandle = ResourceHandle<SamplerTag>;
using PipelineHandle = ResourceHandle<PipelineTag>;
using ShaderHandle = ResourceHandle<ShaderTag>;

enum class Format : std::uint32_t {
    Undefined = 0,
    R8G8B8A8_Unorm,
    R8G8B8A8_Srgb,
    B8G8R8A8_Unorm,
    B8G8R8A8_Srgb,
    R16G16B16A16_Float,
    R32G32B32A32_Float,
    D32_Float,
    D24_Unorm_S8_Uint,
};

enum class MemoryUsage : std::uint8_t {
    GpuOnly = 0,
    CpuToGpu,
    GpuToCpu,
};

enum class BufferUsage : std::uint32_t {
    None = 0,
    Vertex = 1u << 0,
    Index = 1u << 1,
    Uniform = 1u << 2,
    Storage = 1u << 3,
    TransferSrc = 1u << 4,
    TransferDst = 1u << 5,
    Indirect = 1u << 6,
    ShaderDeviceAddress = 1u << 7,
};

[[nodiscard]] constexpr BufferUsage operator|(BufferUsage a, BufferUsage b) noexcept {
    return static_cast<BufferUsage>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}
[[nodiscard]] constexpr bool has_flag(BufferUsage mask, BufferUsage flag) noexcept {
    return (static_cast<std::uint32_t>(mask) & static_cast<std::uint32_t>(flag)) != 0U;
}

enum class ImageUsage : std::uint32_t {
    None = 0,
    Sampled = 1u << 0,
    Storage = 1u << 1,
    ColorAttachment = 1u << 2,
    DepthStencilAttachment = 1u << 3,
    TransferSrc = 1u << 4,
    TransferDst = 1u << 5,
};

[[nodiscard]] constexpr ImageUsage operator|(ImageUsage a, ImageUsage b) noexcept {
    return static_cast<ImageUsage>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}
[[nodiscard]] constexpr bool has_flag(ImageUsage mask, ImageUsage flag) noexcept {
    return (static_cast<std::uint32_t>(mask) & static_cast<std::uint32_t>(flag)) != 0U;
}

struct BufferDesc {
    std::uint64_t size_bytes{0};
    BufferUsage usage{BufferUsage::None};
    MemoryUsage memory{MemoryUsage::GpuOnly};
    std::string debug_name;
};

struct ImageDesc {
    std::uint32_t width{1};
    std::uint32_t height{1};
    std::uint32_t depth{1};
    std::uint32_t mip_levels{1};
    std::uint32_t array_layers{1};
    Format format{Format::R8G8B8A8_Unorm};
    ImageUsage usage{ImageUsage::Sampled};
    MemoryUsage memory{MemoryUsage::GpuOnly};
    std::string debug_name;
};

enum class FilterMode : std::uint8_t {
    Nearest = 0,
    Linear,
};

enum class AddressMode : std::uint8_t {
    Repeat = 0,
    ClampToEdge,
    MirroredRepeat,
};

struct SamplerDesc {
    FilterMode min_filter{FilterMode::Linear};
    FilterMode mag_filter{FilterMode::Linear};
    FilterMode mip_filter{FilterMode::Linear};
    AddressMode address_u{AddressMode::ClampToEdge};
    AddressMode address_v{AddressMode::ClampToEdge};
    AddressMode address_w{AddressMode::ClampToEdge};
    float max_anisotropy{1.0f};
    std::string debug_name;
};

struct MemoryStatistics {
    std::uint64_t allocated_gpu_bytes{0};      // Actual VMA device allocations
    std::uint64_t logical_buffer_bytes{0};     // Requested logical buffer sizes
    std::uint64_t logical_image_bytes{0};      // Estimated logical image sizes
    std::uint64_t allocation_count{0};
    std::uint64_t active_buffer_count{0};
    std::uint64_t active_image_count{0};
    std::uint64_t active_sampler_count{0};
    std::uint64_t pending_retirements{0};
    bool memory_budget_supported{false};
    std::uint64_t reported_budget_bytes{0};
    std::uint64_t reported_usage_bytes{0};
};

struct GpuCapabilities {
    std::string device_name;
    std::string driver_info;
    std::string vendor_name;
    std::uint32_t vendor_id{0};
    std::uint32_t device_id{0};
    std::uint32_t api_version_major{0};
    std::uint32_t api_version_minor{0};
    std::uint32_t api_version_patch{0};
    bool is_discrete_gpu{false};
    bool is_integrated_gpu{false};
    bool is_software_rasterizer{false};
    bool vulkan_1_4_supported{false};
    bool dynamic_rendering{false};
    bool synchronization2{false};
    bool timeline_semaphore{false};
    bool descriptor_indexing{false};
    bool buffer_device_address{false};
    bool shader_draw_parameters{false};
    bool multi_draw_indirect{false};
    bool draw_indirect_count{false};
    bool timestamp_queries{false};
    float timestamp_period_ns{0.0f};
    std::uint32_t graphics_timestamp_valid_bits{0};
    bool dedicated_compute_queue{false};
    bool dedicated_transfer_queue{false};
    bool memory_budget_extension{false};
    bool acceleration_structure{false};
    bool ray_tracing_pipeline{false};
    bool ray_query{false};
    bool mesh_shader{false};
    bool descriptor_buffer{false};
    bool fragment_shading_rate{false};
    std::uint64_t device_local_vram_bytes{0};
    std::vector<std::string> enabled_extensions;
    std::vector<std::string> enabled_features;
};

} // namespace aether::rhi
