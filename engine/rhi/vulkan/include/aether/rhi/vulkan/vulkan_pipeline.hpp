#pragma once

#include "aether/core/result.hpp"
#include "aether/rhi/vulkan/vulkan_context.hpp"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace aether::rhi::vulkan {

class VulkanPipelineCache {
public:
    VulkanPipelineCache() = default;
    ~VulkanPipelineCache();

    VulkanPipelineCache(const VulkanPipelineCache&) = delete;
    VulkanPipelineCache& operator=(const VulkanPipelineCache&) = delete;

    [[nodiscard]] core::Result<void> initialize(const VulkanDevice& device,
                                                const std::filesystem::path& cache_path);
    [[nodiscard]] core::Result<void> save() const;
    void shutdown() noexcept;

    [[nodiscard]] VkPipelineCache handle() const noexcept { return cache_; }
    [[nodiscard]] bool loaded_from_disk() const noexcept { return loaded_from_disk_; }

private:
    const VulkanDevice* device_{nullptr};
    VkPipelineCache cache_{VK_NULL_HANDLE};
    std::filesystem::path cache_path_;
    bool loaded_from_disk_{false};
};

class VulkanShaderModule {
public:
    VulkanShaderModule() = default;
    ~VulkanShaderModule();

    VulkanShaderModule(const VulkanShaderModule&) = delete;
    VulkanShaderModule& operator=(const VulkanShaderModule&) = delete;
    VulkanShaderModule(VulkanShaderModule&& other) noexcept;
    VulkanShaderModule& operator=(VulkanShaderModule&& other) noexcept;

    [[nodiscard]] core::Result<void> initialize_from_spirv(const VulkanDevice& device,
                                                           std::span<const std::uint8_t> spirv_bytes,
                                                           const char* debug_name = nullptr);
    [[nodiscard]] core::Result<void> initialize_from_file(const VulkanDevice& device,
                                                          const std::filesystem::path& spv_path,
                                                          const char* debug_name = nullptr);
    void shutdown() noexcept;

    [[nodiscard]] VkShaderModule handle() const noexcept { return module_; }

private:
    const VulkanDevice* device_{nullptr};
    VkShaderModule module_{VK_NULL_HANDLE};
};

struct DescriptorBindingDesc {
    std::uint32_t binding{0};
    VkDescriptorType type{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER};
    std::uint32_t count{1};
    VkShaderStageFlags stage_flags{VK_SHADER_STAGE_ALL};
};

struct GraphicsPipelineDesc {
    VkShaderModule vertex_shader{VK_NULL_HANDLE};
    VkShaderModule fragment_shader{VK_NULL_HANDLE};
    const char* vertex_entry{"vs_main"};
    const char* fragment_entry{"fs_main"};
    VkPipelineLayout layout{VK_NULL_HANDLE};
    VkFormat color_format{VK_FORMAT_B8G8R8A8_SRGB};
    VkFormat depth_format{VK_FORMAT_UNDEFINED};
    VkPrimitiveTopology topology{VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkCullModeFlags cull_mode{VK_CULL_MODE_BACK_BIT};
    VkFrontFace front_face{VK_FRONT_FACE_COUNTER_CLOCKWISE};
    bool depth_test{false};
    bool depth_write{false};
    VkCompareOp depth_compare{VK_COMPARE_OP_GREATER_OR_EQUAL}; // Reverse-Z default
    bool blend_enable{false};
    std::vector<VkVertexInputBindingDescription> vertex_bindings;
    std::vector<VkVertexInputAttributeDescription> vertex_attributes;
    std::string debug_name;
};

struct ComputePipelineDesc {
    VkShaderModule compute_shader{VK_NULL_HANDLE};
    const char* entry{"cs_main"};
    VkPipelineLayout layout{VK_NULL_HANDLE};
    std::string debug_name;
};

class VulkanPipeline {
public:
    VulkanPipeline() = default;
    ~VulkanPipeline();

    VulkanPipeline(const VulkanPipeline&) = delete;
    VulkanPipeline& operator=(const VulkanPipeline&) = delete;
    VulkanPipeline(VulkanPipeline&& other) noexcept;
    VulkanPipeline& operator=(VulkanPipeline&& other) noexcept;

    [[nodiscard]] core::Result<void> create_graphics(const VulkanDevice& device,
                                                     const GraphicsPipelineDesc& desc,
                                                     VkPipelineCache cache = VK_NULL_HANDLE);
    [[nodiscard]] core::Result<void> create_compute(const VulkanDevice& device,
                                                    const ComputePipelineDesc& desc,
                                                    VkPipelineCache cache = VK_NULL_HANDLE);
    void shutdown() noexcept;

    [[nodiscard]] VkPipeline handle() const noexcept { return pipeline_; }

private:
    const VulkanDevice* device_{nullptr};
    VkPipeline pipeline_{VK_NULL_HANDLE};
};

class VulkanDescriptorAllocator {
public:
    VulkanDescriptorAllocator() = default;
    ~VulkanDescriptorAllocator();

    VulkanDescriptorAllocator(const VulkanDescriptorAllocator&) = delete;
    VulkanDescriptorAllocator& operator=(const VulkanDescriptorAllocator&) = delete;

    [[nodiscard]] core::Result<void> initialize(const VulkanDevice& device,
                                                std::uint32_t max_sets = 128);
    void shutdown() noexcept;

    [[nodiscard]] core::Result<VkDescriptorSetLayout> create_layout(
        std::span<const DescriptorBindingDesc> bindings);
    [[nodiscard]] core::Result<VkPipelineLayout> create_pipeline_layout(
        std::span<const VkDescriptorSetLayout> set_layouts,
        std::span<const VkPushConstantRange> push_constants);
    [[nodiscard]] core::Result<VkDescriptorSet> allocate_set(VkDescriptorSetLayout layout);
    void reset_pool();

private:
    const VulkanDevice* device_{nullptr};
    VkDescriptorPool pool_{VK_NULL_HANDLE};
    std::vector<VkDescriptorSetLayout> layouts_;
    std::vector<VkPipelineLayout> pipeline_layouts_;
};

} // namespace aether::rhi::vulkan
