#include "aether/rhi/vulkan/vulkan_pipeline.hpp"
#include "aether/diagnostics/logger.hpp"
#include "aether/platform/platform.hpp"

#include <cstring>

namespace aether::rhi::vulkan {

namespace {
struct PipelineCacheDiskHeader {
    std::uint32_t magic{0x41455448}; // "AETH"
    std::uint32_t format_version{1};
    std::uint32_t vendor_id{0};
    std::uint32_t device_id{0};
    std::uint8_t pipeline_cache_uuid[VK_UUID_SIZE]{};
    std::uint64_t payload_size{0};
};
} // namespace

VulkanPipelineCache::~VulkanPipelineCache() {
    shutdown();
}

core::Result<void> VulkanPipelineCache::initialize(const VulkanDevice& device,
                                                   const std::filesystem::path& cache_path) {
    device_ = &device;
    cache_path_ = cache_path;
    loaded_from_disk_ = false;

    std::vector<std::uint8_t> initial_data;
    std::error_code ec;
    if (!cache_path_.empty() && std::filesystem::exists(cache_path_, ec)) {
        if (auto file_res = platform::fs::read_binary_file(cache_path_); file_res) {
            const auto& bytes = file_res.value();
            if (bytes.size() >= sizeof(PipelineCacheDiskHeader)) {
                PipelineCacheDiskHeader hdr{};
                std::memcpy(&hdr, bytes.data(), sizeof(hdr));
                const auto& props = device.properties2().properties;
                const bool uuid_ok = std::memcmp(hdr.pipeline_cache_uuid, props.pipelineCacheUUID, VK_UUID_SIZE) == 0;
                const bool dev_ok = hdr.magic == 0x41455448 && hdr.format_version == 1 &&
                                    hdr.vendor_id == props.vendorID && hdr.device_id == props.deviceID &&
                                    uuid_ok &&
                                    (sizeof(PipelineCacheDiskHeader) + hdr.payload_size == bytes.size());
                if (dev_ok) {
                    initial_data.assign(bytes.begin() + sizeof(PipelineCacheDiskHeader), bytes.end());
                    loaded_from_disk_ = true;
                } else {
                    AETHER_LOG_WARN("PipelineCache",
                                    "Discarding incompatible pipeline cache at " + cache_path_.string());
                }
            }
        }
    }

    VkPipelineCacheCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    ci.initialDataSize = initial_data.size();
    ci.pInitialData = initial_data.empty() ? nullptr : initial_data.data();

    const VkResult res = vkCreatePipelineCache(device.handle(), &ci, nullptr, &cache_);
    if (res != VK_SUCCESS) {
        return core::Result<void>::fail(
            core::ErrorCode::VulkanError,
            "vkCreatePipelineCache failed: " + std::string(vk_result_to_string(res)));
    }
    return core::Result<void>::ok();
}

core::Result<void> VulkanPipelineCache::save() const {
    if (!device_ || cache_ == VK_NULL_HANDLE || cache_path_.empty()) {
        return core::Result<void>::ok();
    }

    std::size_t size = 0;
    vkGetPipelineCacheData(device_->handle(), cache_, &size, nullptr);
    std::vector<std::uint8_t> blob(sizeof(PipelineCacheDiskHeader) + size);

    if (size > 0) {
        const VkResult r = vkGetPipelineCacheData(
            device_->handle(), cache_, &size, blob.data() + sizeof(PipelineCacheDiskHeader));
        if (r != VK_SUCCESS) {
            return core::Result<void>::fail(core::ErrorCode::VulkanError, "vkGetPipelineCacheData failed");
        }
        blob.resize(sizeof(PipelineCacheDiskHeader) + size);
    }

    const auto& props = device_->properties2().properties;
    PipelineCacheDiskHeader hdr{};
    hdr.vendor_id = props.vendorID;
    hdr.device_id = props.deviceID;
    std::memcpy(hdr.pipeline_cache_uuid, props.pipelineCacheUUID, VK_UUID_SIZE);
    hdr.payload_size = size;
    std::memcpy(blob.data(), &hdr, sizeof(hdr));

    return platform::fs::write_binary_file(cache_path_, blob.data(), blob.size());
}

void VulkanPipelineCache::shutdown() noexcept {
    if (device_ && cache_ != VK_NULL_HANDLE) {
        vkDestroyPipelineCache(device_->handle(), cache_, nullptr);
        cache_ = VK_NULL_HANDLE;
    }
    device_ = nullptr;
}

VulkanShaderModule::~VulkanShaderModule() {
    shutdown();
}

VulkanShaderModule::VulkanShaderModule(VulkanShaderModule&& other) noexcept
    : device_(other.device_), module_(other.module_) {
    other.device_ = nullptr;
    other.module_ = VK_NULL_HANDLE;
}

VulkanShaderModule& VulkanShaderModule::operator=(VulkanShaderModule&& other) noexcept {
    if (this != &other) {
        shutdown();
        device_ = other.device_;
        module_ = other.module_;
        other.device_ = nullptr;
        other.module_ = VK_NULL_HANDLE;
    }
    return *this;
}

core::Result<void> VulkanShaderModule::initialize_from_spirv(const VulkanDevice& device,
                                                             std::span<const std::uint8_t> spirv_bytes,
                                                             const char* debug_name) {
    shutdown();
    if (spirv_bytes.empty() || (spirv_bytes.size() % 4) != 0) {
        return core::Result<void>::fail(
            core::ErrorCode::ShaderCompilationFailed,
            "Invalid SPIR-V bytecode size (must be non-empty and 4-byte aligned)");
    }
    device_ = &device;

    VkShaderModuleCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = spirv_bytes.size();
    ci.pCode = reinterpret_cast<const std::uint32_t*>(spirv_bytes.data());

    const VkResult res = vkCreateShaderModule(device.handle(), &ci, nullptr, &module_);
    if (res != VK_SUCCESS) {
        return core::Result<void>::fail(
            core::ErrorCode::ShaderCompilationFailed,
            "vkCreateShaderModule failed: " + std::string(vk_result_to_string(res)));
    }
    if (debug_name) {
        device.set_debug_name(VK_OBJECT_TYPE_SHADER_MODULE,
                              reinterpret_cast<std::uint64_t>(module_),
                              debug_name);
    }
    return core::Result<void>::ok();
}

core::Result<void> VulkanShaderModule::initialize_from_file(const VulkanDevice& device,
                                                            const std::filesystem::path& spv_path,
                                                            const char* debug_name) {
    auto bytes = platform::fs::read_binary_file(spv_path);
    if (!bytes) {
        return core::Result<void>::fail(
            core::ErrorCode::ShaderCompilationFailed,
            "Missing compiled SPIR-V shader '" + spv_path.string() + "': " + bytes.error().message);
    }
    return initialize_from_spirv(device, bytes.value(), debug_name);
}

void VulkanShaderModule::shutdown() noexcept {
    if (device_ && module_ != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_->handle(), module_, nullptr);
        module_ = VK_NULL_HANDLE;
    }
    device_ = nullptr;
}

VulkanPipeline::~VulkanPipeline() {
    shutdown();
}

VulkanPipeline::VulkanPipeline(VulkanPipeline&& other) noexcept
    : device_(other.device_), pipeline_(other.pipeline_) {
    other.device_ = nullptr;
    other.pipeline_ = VK_NULL_HANDLE;
}

VulkanPipeline& VulkanPipeline::operator=(VulkanPipeline&& other) noexcept {
    if (this != &other) {
        shutdown();
        device_ = other.device_;
        pipeline_ = other.pipeline_;
        other.device_ = nullptr;
        other.pipeline_ = VK_NULL_HANDLE;
    }
    return *this;
}

core::Result<void> VulkanPipeline::create_graphics(const VulkanDevice& device,
                                                   const GraphicsPipelineDesc& desc,
                                                   VkPipelineCache cache) {
    shutdown();
    if (desc.vertex_shader == VK_NULL_HANDLE || desc.fragment_shader == VK_NULL_HANDLE ||
        desc.layout == VK_NULL_HANDLE) {
        return core::Result<void>::fail(core::ErrorCode::InvalidArgument,
                                        "GraphicsPipelineDesc missing shaders or layout");
    }
    device_ = &device;

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = desc.vertex_shader;
    stages[0].pName = desc.vertex_entry;

    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = desc.fragment_shader;
    stages[1].pName = desc.fragment_entry;

    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex_input.vertexBindingDescriptionCount = static_cast<std::uint32_t>(desc.vertex_bindings.size());
    vertex_input.pVertexBindingDescriptions = desc.vertex_bindings.empty() ? nullptr : desc.vertex_bindings.data();
    vertex_input.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(desc.vertex_attributes.size());
    vertex_input.pVertexAttributeDescriptions = desc.vertex_attributes.empty() ? nullptr : desc.vertex_attributes.data();

    VkPipelineInputAssemblyStateCreateInfo input_assembly{};
    input_assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    input_assembly.topology = desc.topology;

    VkPipelineViewportStateCreateInfo viewport_state{};
    viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport_state.viewportCount = 1;
    viewport_state.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.cullMode = desc.cull_mode;
    rasterizer.frontFace = desc.front_face;
    rasterizer.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depth_stencil{};
    depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth_stencil.depthTestEnable = desc.depth_test ? VK_TRUE : VK_FALSE;
    depth_stencil.depthWriteEnable = desc.depth_write ? VK_TRUE : VK_FALSE;
    depth_stencil.depthCompareOp = desc.depth_compare;

    VkPipelineColorBlendAttachmentState blend_att{};
    blend_att.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    blend_att.blendEnable = desc.blend_enable ? VK_TRUE : VK_FALSE;
    if (desc.blend_enable) {
        blend_att.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blend_att.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend_att.colorBlendOp = VK_BLEND_OP_ADD;
        blend_att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend_att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        blend_att.alphaBlendOp = VK_BLEND_OP_ADD;
    }

    VkPipelineColorBlendStateCreateInfo color_blend{};
    color_blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    color_blend.attachmentCount = 1;
    color_blend.pAttachments = &blend_att;

    const VkDynamicState dyn_states[2]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic_state{};
    dynamic_state.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic_state.dynamicStateCount = 2;
    dynamic_state.pDynamicStates = dyn_states;

    VkPipelineRenderingCreateInfo rendering_ci{};
    rendering_ci.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering_ci.colorAttachmentCount = 1;
    rendering_ci.pColorAttachmentFormats = &desc.color_format;
    rendering_ci.depthAttachmentFormat = desc.depth_format;

    VkGraphicsPipelineCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pci.pNext = &rendering_ci;
    pci.stageCount = 2;
    pci.pStages = stages;
    pci.pVertexInputState = &vertex_input;
    pci.pInputAssemblyState = &input_assembly;
    pci.pViewportState = &viewport_state;
    pci.pRasterizationState = &rasterizer;
    pci.pMultisampleState = &multisampling;
    pci.pDepthStencilState = &depth_stencil;
    pci.pColorBlendState = &color_blend;
    pci.pDynamicState = &dynamic_state;
    pci.layout = desc.layout;

    const VkResult res = vkCreateGraphicsPipelines(device.handle(), cache, 1, &pci, nullptr, &pipeline_);
    if (res != VK_SUCCESS) {
        return core::Result<void>::fail(
            core::ErrorCode::VulkanError,
            "vkCreateGraphicsPipelines failed: " + std::string(vk_result_to_string(res)));
    }
    if (!desc.debug_name.empty()) {
        device.set_debug_name(VK_OBJECT_TYPE_PIPELINE,
                              reinterpret_cast<std::uint64_t>(pipeline_),
                              desc.debug_name.c_str());
    }
    return core::Result<void>::ok();
}

core::Result<void> VulkanPipeline::create_compute(const VulkanDevice& device,
                                                  const ComputePipelineDesc& desc,
                                                  VkPipelineCache cache) {
    shutdown();
    if (desc.compute_shader == VK_NULL_HANDLE || desc.layout == VK_NULL_HANDLE) {
        return core::Result<void>::fail(core::ErrorCode::InvalidArgument,
                                        "ComputePipelineDesc missing shader or layout");
    }
    device_ = &device;

    VkComputePipelineCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pci.stage.module = desc.compute_shader;
    pci.stage.pName = desc.entry;
    pci.layout = desc.layout;

    const VkResult res = vkCreateComputePipelines(device.handle(), cache, 1, &pci, nullptr, &pipeline_);
    if (res != VK_SUCCESS) {
        return core::Result<void>::fail(
            core::ErrorCode::VulkanError,
            "vkCreateComputePipelines failed: " + std::string(vk_result_to_string(res)));
    }
    if (!desc.debug_name.empty()) {
        device.set_debug_name(VK_OBJECT_TYPE_PIPELINE,
                              reinterpret_cast<std::uint64_t>(pipeline_),
                              desc.debug_name.c_str());
    }
    return core::Result<void>::ok();
}

void VulkanPipeline::shutdown() noexcept {
    if (device_ && pipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_->handle(), pipeline_, nullptr);
        pipeline_ = VK_NULL_HANDLE;
    }
    device_ = nullptr;
}

VulkanDescriptorAllocator::~VulkanDescriptorAllocator() {
    shutdown();
}

core::Result<void> VulkanDescriptorAllocator::initialize(const VulkanDevice& device,
                                                         std::uint32_t max_sets) {
    device_ = &device;
    const VkDescriptorPoolSize pool_sizes[] = {
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, max_sets * 4},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, max_sets * 2},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, max_sets * 4},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, max_sets * 2},
    };

    VkDescriptorPoolCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    ci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    ci.maxSets = max_sets;
    ci.poolSizeCount = static_cast<std::uint32_t>(std::size(pool_sizes));
    ci.pPoolSizes = pool_sizes;

    const VkResult res = vkCreateDescriptorPool(device.handle(), &ci, nullptr, &pool_);
    if (res != VK_SUCCESS) {
        return core::Result<void>::fail(core::ErrorCode::VulkanError,
                                        "vkCreateDescriptorPool failed");
    }
    return core::Result<void>::ok();
}

void VulkanDescriptorAllocator::shutdown() noexcept {
    if (!device_ || device_->handle() == VK_NULL_HANDLE) return;
    for (VkPipelineLayout pl : pipeline_layouts_) {
        vkDestroyPipelineLayout(device_->handle(), pl, nullptr);
    }
    pipeline_layouts_.clear();
    for (VkDescriptorSetLayout dsl : layouts_) {
        vkDestroyDescriptorSetLayout(device_->handle(), dsl, nullptr);
    }
    layouts_.clear();
    if (pool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_->handle(), pool_, nullptr);
        pool_ = VK_NULL_HANDLE;
    }
    device_ = nullptr;
}

core::Result<VkDescriptorSetLayout> VulkanDescriptorAllocator::create_layout(
    std::span<const DescriptorBindingDesc> bindings) {
    std::vector<VkDescriptorSetLayoutBinding> vk_bindings;
    vk_bindings.reserve(bindings.size());
    for (const auto& b : bindings) {
        VkDescriptorSetLayoutBinding vb{};
        vb.binding = b.binding;
        vb.descriptorType = b.type;
        vb.descriptorCount = b.count;
        vb.stageFlags = b.stage_flags;
        vk_bindings.push_back(vb);
    }

    VkDescriptorSetLayoutCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    ci.bindingCount = static_cast<std::uint32_t>(vk_bindings.size());
    ci.pBindings = vk_bindings.empty() ? nullptr : vk_bindings.data();

    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    const VkResult res = vkCreateDescriptorSetLayout(device_->handle(), &ci, nullptr, &layout);
    if (res != VK_SUCCESS) {
        return core::Result<VkDescriptorSetLayout>::fail(core::ErrorCode::VulkanError,
                                                         "vkCreateDescriptorSetLayout failed");
    }
    layouts_.push_back(layout);
    return core::Result<VkDescriptorSetLayout>::ok(layout);
}

core::Result<VkPipelineLayout> VulkanDescriptorAllocator::create_pipeline_layout(
    std::span<const VkDescriptorSetLayout> set_layouts,
    std::span<const VkPushConstantRange> push_constants) {
    VkPipelineLayoutCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    ci.setLayoutCount = static_cast<std::uint32_t>(set_layouts.size());
    ci.pSetLayouts = set_layouts.empty() ? nullptr : set_layouts.data();
    ci.pushConstantRangeCount = static_cast<std::uint32_t>(push_constants.size());
    ci.pPushConstantRanges = push_constants.empty() ? nullptr : push_constants.data();

    VkPipelineLayout pl = VK_NULL_HANDLE;
    const VkResult res = vkCreatePipelineLayout(device_->handle(), &ci, nullptr, &pl);
    if (res != VK_SUCCESS) {
        return core::Result<VkPipelineLayout>::fail(core::ErrorCode::VulkanError,
                                                    "vkCreatePipelineLayout failed");
    }
    pipeline_layouts_.push_back(pl);
    return core::Result<VkPipelineLayout>::ok(pl);
}

core::Result<VkDescriptorSet> VulkanDescriptorAllocator::allocate_set(VkDescriptorSetLayout layout) {
    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = pool_;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &layout;

    VkDescriptorSet set = VK_NULL_HANDLE;
    const VkResult res = vkAllocateDescriptorSets(device_->handle(), &ai, &set);
    if (res != VK_SUCCESS) {
        return core::Result<VkDescriptorSet>::fail(core::ErrorCode::VulkanError,
                                                   "vkAllocateDescriptorSets failed");
    }
    return core::Result<VkDescriptorSet>::ok(set);
}

void VulkanDescriptorAllocator::reset_pool() {
    if (device_ && pool_ != VK_NULL_HANDLE) {
        vkResetDescriptorPool(device_->handle(), pool_, 0);
    }
}

} // namespace aether::rhi::vulkan
