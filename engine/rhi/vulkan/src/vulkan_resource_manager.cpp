#define VMA_IMPLEMENTATION
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1

#include "aether/rhi/vulkan/vulkan_resource_manager.hpp"
#include "aether/diagnostics/logger.hpp"

#include <cstring>

namespace aether::rhi::vulkan {

namespace {

VkBufferUsageFlags to_vk_buffer_usage(BufferUsage usage) noexcept {
    VkBufferUsageFlags flags = 0;
    if (has_flag(usage, BufferUsage::Vertex)) flags |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (has_flag(usage, BufferUsage::Index)) flags |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    if (has_flag(usage, BufferUsage::Uniform)) flags |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    if (has_flag(usage, BufferUsage::Storage)) flags |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if (has_flag(usage, BufferUsage::TransferSrc)) flags |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (has_flag(usage, BufferUsage::TransferDst)) flags |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (has_flag(usage, BufferUsage::Indirect)) flags |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    if (has_flag(usage, BufferUsage::ShaderDeviceAddress)) flags |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    return flags;
}

VkImageUsageFlags to_vk_image_usage(ImageUsage usage) noexcept {
    VkImageUsageFlags flags = 0;
    if (has_flag(usage, ImageUsage::Sampled)) flags |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if (has_flag(usage, ImageUsage::Storage)) flags |= VK_IMAGE_USAGE_STORAGE_BIT;
    if (has_flag(usage, ImageUsage::ColorAttachment)) flags |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (has_flag(usage, ImageUsage::DepthStencilAttachment)) flags |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    if (has_flag(usage, ImageUsage::TransferSrc)) flags |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (has_flag(usage, ImageUsage::TransferDst)) flags |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    return flags;
}

VkFilter to_vk_filter(FilterMode mode) noexcept {
    return mode == FilterMode::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
}

VkSamplerMipmapMode to_vk_mip(FilterMode mode) noexcept {
    return mode == FilterMode::Nearest ? VK_SAMPLER_MIPMAP_MODE_NEAREST : VK_SAMPLER_MIPMAP_MODE_LINEAR;
}

VkSamplerAddressMode to_vk_address(AddressMode mode) noexcept {
    switch (mode) {
        case AddressMode::Repeat: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        case AddressMode::ClampToEdge: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case AddressMode::MirroredRepeat: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    }
    return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
}

void configure_vma_allocation(MemoryUsage mem, VmaAllocationCreateInfo& aci) noexcept {
    aci = {};
    switch (mem) {
        case MemoryUsage::GpuOnly:
            aci.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
            break;
        case MemoryUsage::CpuToGpu:
            aci.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
            aci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                        VMA_ALLOCATION_CREATE_MAPPED_BIT;
            break;
        case MemoryUsage::GpuToCpu:
            aci.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
            aci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT |
                        VMA_ALLOCATION_CREATE_MAPPED_BIT;
            break;
    }
}

} // namespace

VulkanResourceManager::~VulkanResourceManager() {
    shutdown();
}

core::Result<void> VulkanResourceManager::initialize(const VulkanDevice& device) {
    if (allocator_ != VK_NULL_HANDLE) {
        return core::Result<void>::ok();
    }
    device_ = &device;

    VmaVulkanFunctions vma_funcs{};
    vma_funcs.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    vma_funcs.vkGetDeviceProcAddr = vkGetDeviceProcAddr;

    VmaAllocatorCreateInfo ci{};
    ci.vulkanApiVersion = VK_API_VERSION_1_3;
    ci.instance = device.instance_handle();
    ci.physicalDevice = device.physical_device();
    ci.device = device.handle();
    ci.pVulkanFunctions = &vma_funcs;
    if (device.capabilities().buffer_device_address) {
        ci.flags |= VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
    }
    if (device.capabilities().memory_budget_extension) {
        ci.flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT;
    }

    const VkResult res = vmaCreateAllocator(&ci, &allocator_);
    if (res != VK_SUCCESS) {
        return core::Result<void>::fail(
            core::ErrorCode::VulkanError,
            "vmaCreateAllocator() failed: " + std::string(vk_result_to_string(res)));
    }

    VkSemaphoreTypeCreateInfo type_ci{};
    type_ci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
    type_ci.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    type_ci.initialValue = 0;

    VkSemaphoreCreateInfo sem_ci{};
    sem_ci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    sem_ci.pNext = &type_ci;

    if (const VkResult sr = vkCreateSemaphore(device.handle(), &sem_ci, nullptr, &retirement_timeline_);
        sr != VK_SUCCESS) {
        shutdown();
        return core::Result<void>::fail(
            core::ErrorCode::VulkanError,
            "Failed to create retirement timeline semaphore: " + std::string(vk_result_to_string(sr)));
    }
    current_submit_value_ = 0;
    device.set_debug_name(VK_OBJECT_TYPE_SEMAPHORE,
                          reinterpret_cast<std::uint64_t>(retirement_timeline_),
                          "AETHER_RetirementTimeline");

    return core::Result<void>::ok();
}

void VulkanResourceManager::shutdown() noexcept {
    if (!device_ || allocator_ == VK_NULL_HANDLE) {
        return;
    }
    flush_all_retirements();

    // Retire any remaining live resources owned directly by the manager
    for (auto& slot : buffers_) {
        if (slot.occupied) {
            vmaDestroyBuffer(allocator_, slot.resource.buffer, slot.resource.allocation);
            slot.occupied = false;
        }
    }
    buffers_.clear();
    free_buffers_.clear();

    for (auto& slot : images_) {
        if (slot.occupied) {
            if (slot.resource.default_view != VK_NULL_HANDLE) {
                vkDestroyImageView(device_->handle(), slot.resource.default_view, nullptr);
            }
            vmaDestroyImage(allocator_, slot.resource.image, slot.resource.allocation);
            slot.occupied = false;
        }
    }
    images_.clear();
    free_images_.clear();

    for (auto& slot : samplers_) {
        if (slot.occupied) {
            vkDestroySampler(device_->handle(), slot.resource.sampler, nullptr);
            slot.occupied = false;
        }
    }
    samplers_.clear();
    free_samplers_.clear();

    if (retirement_timeline_ != VK_NULL_HANDLE) {
        vkDestroySemaphore(device_->handle(), retirement_timeline_, nullptr);
        retirement_timeline_ = VK_NULL_HANDLE;
    }
    vmaDestroyAllocator(allocator_);
    allocator_ = VK_NULL_HANDLE;
    device_ = nullptr;
}

core::Result<BufferHandle> VulkanResourceManager::create_buffer(const BufferDesc& desc) {
    if (desc.size_bytes == 0 || desc.usage == BufferUsage::None) {
        return core::Result<BufferHandle>::fail(core::ErrorCode::InvalidArgument,
                                                "BufferDesc requires non-zero size and usage");
    }

    VkBufferCreateInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = desc.size_bytes;
    bci.usage = to_vk_buffer_usage(desc.usage);
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (has_flag(desc.usage, BufferUsage::ShaderDeviceAddress) &&
        !device_->capabilities().buffer_device_address) {
        return core::Result<BufferHandle>::fail(
            core::ErrorCode::UnsupportedHardware,
            "Buffer requested ShaderDeviceAddress, which is unsupported on this device");
    }

    VmaAllocationCreateInfo aci{};
    configure_vma_allocation(desc.memory, aci);

    GpuBuffer gpu_buf;
    gpu_buf.desc = desc;
    const VkResult res = vmaCreateBuffer(allocator_, &bci, &aci, &gpu_buf.buffer, &gpu_buf.allocation, &gpu_buf.alloc_info);
    if (res != VK_SUCCESS) {
        return core::Result<BufferHandle>::fail(
            core::ErrorCode::VulkanError,
            "vmaCreateBuffer() failed: " + std::string(vk_result_to_string(res)));
    }

    VkMemoryPropertyFlags mem_flags = 0;
    vmaGetAllocationMemoryProperties(allocator_, gpu_buf.allocation, &mem_flags);
    gpu_buf.host_visible = (mem_flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;
    gpu_buf.host_coherent = (mem_flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;

    if (has_flag(desc.usage, BufferUsage::ShaderDeviceAddress) && vkGetBufferDeviceAddress != nullptr) {
        VkBufferDeviceAddressInfo addr_info{};
        addr_info.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
        addr_info.buffer = gpu_buf.buffer;
        gpu_buf.device_address = vkGetBufferDeviceAddress(device_->handle(), &addr_info);
    }

    if (!desc.debug_name.empty()) {
        device_->set_debug_name(VK_OBJECT_TYPE_BUFFER,
                                reinterpret_cast<std::uint64_t>(gpu_buf.buffer),
                                desc.debug_name.c_str());
    }

    std::lock_guard<std::mutex> lock(mutex_);
    std::uint32_t idx = 0;
    if (!free_buffers_.empty()) {
        idx = free_buffers_.back();
        free_buffers_.pop_back();
    } else {
        idx = static_cast<std::uint32_t>(buffers_.size());
        buffers_.emplace_back();
    }
    auto& slot = buffers_[idx];
    slot.resource = std::move(gpu_buf);
    slot.occupied = true;
    return core::Result<BufferHandle>::ok(BufferHandle{idx, slot.generation});
}

core::Result<ImageHandle> VulkanResourceManager::create_image(const ImageDesc& desc) {
    if (desc.width == 0 || desc.height == 0 || desc.depth == 0 || desc.format == Format::Undefined) {
        return core::Result<ImageHandle>::fail(core::ErrorCode::InvalidArgument,
                                               "ImageDesc requires non-zero dimensions and valid format");
    }

    const VkFormat vk_fmt = to_vk_format(desc.format);
    VkImageCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = (desc.depth > 1) ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    ici.format = vk_fmt;
    ici.extent = {desc.width, desc.height, desc.depth};
    ici.mipLevels = std::max(1U, desc.mip_levels);
    ici.arrayLayers = std::max(1U, desc.array_layers);
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = to_vk_image_usage(desc.usage);
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo aci{};
    configure_vma_allocation(desc.memory, aci);

    GpuImage gpu_img;
    gpu_img.desc = desc;
    gpu_img.vk_format = vk_fmt;
    gpu_img.aspect_mask = is_depth_format(desc.format)
        ? VK_IMAGE_ASPECT_DEPTH_BIT
        : VK_IMAGE_ASPECT_COLOR_BIT;

    const VkResult res = vmaCreateImage(allocator_, &ici, &aci, &gpu_img.image, &gpu_img.allocation, &gpu_img.alloc_info);
    if (res != VK_SUCCESS) {
        return core::Result<ImageHandle>::fail(
            core::ErrorCode::VulkanError,
            "vmaCreateImage() failed: " + std::string(vk_result_to_string(res)));
    }

    VkImageViewCreateInfo vci{};
    vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vci.image = gpu_img.image;
    vci.viewType = (desc.depth > 1) ? VK_IMAGE_VIEW_TYPE_3D
                 : (desc.array_layers > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D);
    vci.format = vk_fmt;
    vci.subresourceRange.aspectMask = gpu_img.aspect_mask;
    vci.subresourceRange.baseMipLevel = 0;
    vci.subresourceRange.levelCount = ici.mipLevels;
    vci.subresourceRange.baseArrayLayer = 0;
    vci.subresourceRange.layerCount = ici.arrayLayers;

    if (const VkResult vr = vkCreateImageView(device_->handle(), &vci, nullptr, &gpu_img.default_view);
        vr != VK_SUCCESS) {
        vmaDestroyImage(allocator_, gpu_img.image, gpu_img.allocation);
        return core::Result<ImageHandle>::fail(
            core::ErrorCode::VulkanError,
            "vkCreateImageView() failed: " + std::string(vk_result_to_string(vr)));
    }

    if (!desc.debug_name.empty()) {
        device_->set_debug_name(VK_OBJECT_TYPE_IMAGE,
                                reinterpret_cast<std::uint64_t>(gpu_img.image),
                                desc.debug_name.c_str());
        const std::string view_name = desc.debug_name + "_View";
        device_->set_debug_name(VK_OBJECT_TYPE_IMAGE_VIEW,
                                reinterpret_cast<std::uint64_t>(gpu_img.default_view),
                                view_name.c_str());
    }

    std::lock_guard<std::mutex> lock(mutex_);
    std::uint32_t idx = 0;
    if (!free_images_.empty()) {
        idx = free_images_.back();
        free_images_.pop_back();
    } else {
        idx = static_cast<std::uint32_t>(images_.size());
        images_.emplace_back();
    }
    auto& slot = images_[idx];
    slot.resource = std::move(gpu_img);
    slot.occupied = true;
    return core::Result<ImageHandle>::ok(ImageHandle{idx, slot.generation});
}

core::Result<SamplerHandle> VulkanResourceManager::create_sampler(const SamplerDesc& desc) {
    VkSamplerCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = to_vk_filter(desc.mag_filter);
    sci.minFilter = to_vk_filter(desc.min_filter);
    sci.mipmapMode = to_vk_mip(desc.mip_filter);
    sci.addressModeU = to_vk_address(desc.address_u);
    sci.addressModeV = to_vk_address(desc.address_v);
    sci.addressModeW = to_vk_address(desc.address_w);
    sci.maxLod = VK_LOD_CLAMP_NONE;

    if (desc.max_anisotropy > 1.0f) {
        sci.anisotropyEnable = VK_FALSE; // only enable if samplerAnisotropy feature explicitly enabled
    }

    GpuSampler gpu_samp;
    gpu_samp.desc = desc;
    if (const VkResult res = vkCreateSampler(device_->handle(), &sci, nullptr, &gpu_samp.sampler);
        res != VK_SUCCESS) {
        return core::Result<SamplerHandle>::fail(
            core::ErrorCode::VulkanError,
            "vkCreateSampler() failed: " + std::string(vk_result_to_string(res)));
    }

    if (!desc.debug_name.empty()) {
        device_->set_debug_name(VK_OBJECT_TYPE_SAMPLER,
                                reinterpret_cast<std::uint64_t>(gpu_samp.sampler),
                                desc.debug_name.c_str());
    }

    std::lock_guard<std::mutex> lock(mutex_);
    std::uint32_t idx = 0;
    if (!free_samplers_.empty()) {
        idx = free_samplers_.back();
        free_samplers_.pop_back();
    } else {
        idx = static_cast<std::uint32_t>(samplers_.size());
        samplers_.emplace_back();
    }
    auto& slot = samplers_[idx];
    slot.resource = std::move(gpu_samp);
    slot.occupied = true;
    return core::Result<SamplerHandle>::ok(SamplerHandle{idx, slot.generation});
}

void VulkanResourceManager::destroy_buffer(BufferHandle handle) {
    if (!handle.valid()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (handle.index >= buffers_.size()) return;
    auto& slot = buffers_[handle.index];
    if (!slot.occupied || slot.generation != handle.generation) return;

    pending_retirements_.push_back(PendingRetirement{
        .kind = PendingRetirement::Kind::Buffer,
        .retire_value = current_submit_value_,
        .buffer = slot.resource.buffer,
        .allocation = slot.resource.allocation,
    });
    slot.resource = GpuBuffer{};
    slot.occupied = false;
    ++slot.generation;
    free_buffers_.push_back(handle.index);
}

void VulkanResourceManager::destroy_image(ImageHandle handle) {
    if (!handle.valid()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (handle.index >= images_.size()) return;
    auto& slot = images_[handle.index];
    if (!slot.occupied || slot.generation != handle.generation) return;

    pending_retirements_.push_back(PendingRetirement{
        .kind = PendingRetirement::Kind::Image,
        .retire_value = current_submit_value_,
        .image = slot.resource.image,
        .image_view = slot.resource.default_view,
        .allocation = slot.resource.allocation,
    });
    slot.resource = GpuImage{};
    slot.occupied = false;
    ++slot.generation;
    free_images_.push_back(handle.index);
}

void VulkanResourceManager::destroy_sampler(SamplerHandle handle) {
    if (!handle.valid()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (handle.index >= samplers_.size()) return;
    auto& slot = samplers_[handle.index];
    if (!slot.occupied || slot.generation != handle.generation) return;

    pending_retirements_.push_back(PendingRetirement{
        .kind = PendingRetirement::Kind::Sampler,
        .retire_value = current_submit_value_,
        .sampler = slot.resource.sampler,
    });
    slot.resource = GpuSampler{};
    slot.occupied = false;
    ++slot.generation;
    free_samplers_.push_back(handle.index);
}

GpuBuffer* VulkanResourceManager::get_buffer(BufferHandle handle) noexcept {
    if (!handle.valid() || handle.index >= buffers_.size()) return nullptr;
    auto& slot = buffers_[handle.index];
    return (slot.occupied && slot.generation == handle.generation) ? &slot.resource : nullptr;
}

const GpuBuffer* VulkanResourceManager::get_buffer(BufferHandle handle) const noexcept {
    if (!handle.valid() || handle.index >= buffers_.size()) return nullptr;
    const auto& slot = buffers_[handle.index];
    return (slot.occupied && slot.generation == handle.generation) ? &slot.resource : nullptr;
}

GpuImage* VulkanResourceManager::get_image(ImageHandle handle) noexcept {
    if (!handle.valid() || handle.index >= images_.size()) return nullptr;
    auto& slot = images_[handle.index];
    return (slot.occupied && slot.generation == handle.generation) ? &slot.resource : nullptr;
}

const GpuImage* VulkanResourceManager::get_image(ImageHandle handle) const noexcept {
    if (!handle.valid() || handle.index >= images_.size()) return nullptr;
    const auto& slot = images_[handle.index];
    return (slot.occupied && slot.generation == handle.generation) ? &slot.resource : nullptr;
}

GpuSampler* VulkanResourceManager::get_sampler(SamplerHandle handle) noexcept {
    if (!handle.valid() || handle.index >= samplers_.size()) return nullptr;
    auto& slot = samplers_[handle.index];
    return (slot.occupied && slot.generation == handle.generation) ? &slot.resource : nullptr;
}

const GpuSampler* VulkanResourceManager::get_sampler(SamplerHandle handle) const noexcept {
    if (!handle.valid() || handle.index >= samplers_.size()) return nullptr;
    const auto& slot = samplers_[handle.index];
    return (slot.occupied && slot.generation == handle.generation) ? &slot.resource : nullptr;
}

core::Result<void> VulkanResourceManager::write_mapped_buffer(BufferHandle handle,
                                                                const void* data,
                                                                std::size_t size_bytes,
                                                                std::size_t dst_offset) {
    auto* buf = get_buffer(handle);
    if (!buf) {
        return core::Result<void>::fail(core::ErrorCode::ResourceInvalid, "Invalid BufferHandle");
    }
    if (!buf->host_visible || buf->alloc_info.pMappedData == nullptr) {
        return core::Result<void>::fail(core::ErrorCode::InvalidArgument,
                                        "Target buffer is not host-visible mapped");
    }
    if (dst_offset + size_bytes > buf->desc.size_bytes) {
        return core::Result<void>::fail(core::ErrorCode::InvalidArgument,
                                        "write_mapped_buffer exceeds buffer bounds");
    }
    if (size_bytes > 0 && data != nullptr) {
        std::memcpy(static_cast<std::uint8_t*>(buf->alloc_info.pMappedData) + dst_offset, data, size_bytes);
        if (!buf->host_coherent) {
            vmaFlushAllocation(allocator_, buf->allocation, dst_offset, size_bytes);
        }
    }
    return core::Result<void>::ok();
}

core::Result<void> VulkanResourceManager::upload_buffer_staged(BufferHandle dst,
                                                                 const void* data,
                                                                 std::size_t size_bytes,
                                                                 std::size_t dst_offset) {
    auto* dst_buf = get_buffer(dst);
    if (!dst_buf) {
        return core::Result<void>::fail(core::ErrorCode::ResourceInvalid, "Invalid destination BufferHandle");
    }
    if (dst_offset + size_bytes > dst_buf->desc.size_bytes) {
        return core::Result<void>::fail(core::ErrorCode::InvalidArgument, "Staged upload exceeds buffer bounds");
    }
    const VkBuffer dst_vk = dst_buf->buffer;
    if (size_bytes == 0) {
        return core::Result<void>::ok();
    }

    auto staging_res = create_buffer(BufferDesc{
        .size_bytes = size_bytes,
        .usage = BufferUsage::TransferSrc,
        .memory = MemoryUsage::CpuToGpu,
        .debug_name = "AETHER_StagingUpload",
    });
    if (!staging_res) return staging_res.error();
    const BufferHandle staging = staging_res.value();

    if (auto wr = write_mapped_buffer(staging, data, size_bytes, 0); !wr) {
        destroy_buffer(staging);
        collect_garbage();
        return wr.error();
    }

    const VkBuffer src_vk = get_buffer(staging)->buffer;
    const auto submit_res = device_->submit_immediate([&](VkCommandBuffer cmd) {
        VkBufferCopy region{};
        region.srcOffset = 0;
        region.dstOffset = dst_offset;
        region.size = size_bytes;
        vkCmdCopyBuffer(cmd, src_vk, dst_vk, 1, &region);
    });

    destroy_buffer(staging);
    collect_garbage();
    return submit_res;
}

core::Result<void> VulkanResourceManager::readback_buffer(BufferHandle src,
                                                            void* dst_host,
                                                            std::size_t size_bytes,
                                                            std::size_t src_offset) {
    auto* src_buf = get_buffer(src);
    if (!src_buf) {
        return core::Result<void>::fail(core::ErrorCode::ResourceInvalid, "Invalid source BufferHandle");
    }
    if (src_offset + size_bytes > src_buf->desc.size_bytes) {
        return core::Result<void>::fail(core::ErrorCode::InvalidArgument, "Readback exceeds buffer bounds");
    }
    if (size_bytes == 0) {
        return core::Result<void>::ok();
    }

    if (src_buf->host_visible && src_buf->alloc_info.pMappedData != nullptr) {
        if (!src_buf->host_coherent) {
            vmaInvalidateAllocation(allocator_, src_buf->allocation, src_offset, size_bytes);
        }
        std::memcpy(dst_host, static_cast<const std::uint8_t*>(src_buf->alloc_info.pMappedData) + src_offset, size_bytes);
        return core::Result<void>::ok();
    }

    const VkBuffer src_vk = src_buf->buffer;
    auto staging_res = create_buffer(BufferDesc{
        .size_bytes = size_bytes,
        .usage = BufferUsage::TransferDst,
        .memory = MemoryUsage::GpuToCpu,
        .debug_name = "AETHER_StagingReadback",
    });
    if (!staging_res) return staging_res.error();
    const BufferHandle staging = staging_res.value();

    const VkBuffer dst_vk = get_buffer(staging)->buffer;
    const auto submit_res = device_->submit_immediate([&](VkCommandBuffer cmd) {
        VkBufferCopy region{};
        region.srcOffset = src_offset;
        region.dstOffset = 0;
        region.size = size_bytes;
        vkCmdCopyBuffer(cmd, src_vk, dst_vk, 1, &region);
    });

    if (submit_res) {
        auto* stg_buf = get_buffer(staging);
        if (!stg_buf->host_coherent) {
            vmaInvalidateAllocation(allocator_, stg_buf->allocation, 0, size_bytes);
        }
        std::memcpy(dst_host, stg_buf->alloc_info.pMappedData, size_bytes);
    }

    destroy_buffer(staging);
    collect_garbage();
    return submit_res;
}

core::Result<std::uint64_t> VulkanResourceManager::query_completed_timeline_value() const {
    if (!device_ || retirement_timeline_ == VK_NULL_HANDLE) {
        return core::Result<std::uint64_t>::ok(0ULL);
    }
    std::uint64_t completed = 0;
    const VkResult res = vkGetSemaphoreCounterValue(device_->handle(), retirement_timeline_, &completed);
    if (res != VK_SUCCESS) {
        return core::Result<std::uint64_t>::fail(
            core::ErrorCode::VulkanError,
            "vkGetSemaphoreCounterValue() failed: " + std::string(vk_result_to_string(res)));
    }
    return core::Result<std::uint64_t>::ok(completed);
}

void VulkanResourceManager::destroy_retired_entry(const PendingRetirement& entry) noexcept {
    switch (entry.kind) {
        case PendingRetirement::Kind::Buffer:
            if (entry.buffer != VK_NULL_HANDLE) {
                vmaDestroyBuffer(allocator_, entry.buffer, entry.allocation);
            }
            break;
        case PendingRetirement::Kind::Image:
            if (entry.image_view != VK_NULL_HANDLE) {
                vkDestroyImageView(device_->handle(), entry.image_view, nullptr);
            }
            if (entry.image != VK_NULL_HANDLE) {
                vmaDestroyImage(allocator_, entry.image, entry.allocation);
            }
            break;
        case PendingRetirement::Kind::Sampler:
            if (entry.sampler != VK_NULL_HANDLE) {
                vkDestroySampler(device_->handle(), entry.sampler, nullptr);
            }
            break;
    }
}

std::size_t VulkanResourceManager::collect_garbage() {
    if (!device_ || allocator_ == VK_NULL_HANDLE) return 0;

    auto completed_res = query_completed_timeline_value();
    if (!completed_res) return 0;
    const std::uint64_t completed = completed_res.value();

    std::vector<PendingRetirement> ready;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        while (!pending_retirements_.empty() && pending_retirements_.front().retire_value <= completed) {
            ready.push_back(pending_retirements_.front());
            pending_retirements_.pop_front();
        }
    }

    for (const auto& entry : ready) {
        destroy_retired_entry(entry);
    }
    return ready.size();
}

void VulkanResourceManager::flush_all_retirements() {
    if (!device_ || allocator_ == VK_NULL_HANDLE) return;
    device_->wait_idle();
    std::deque<PendingRetirement> all;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        all.swap(pending_retirements_);
    }
    for (const auto& entry : all) {
        destroy_retired_entry(entry);
    }
}

MemoryStatistics VulkanResourceManager::memory_statistics() const {
    MemoryStatistics stats;
    if (!allocator_) return stats;

    VmaBudget budgets[VK_MAX_MEMORY_HEAPS]{};
    vmaGetHeapBudgets(allocator_, budgets);

    const VkPhysicalDeviceMemoryProperties* mem_props = nullptr;
    vmaGetMemoryProperties(allocator_, &mem_props);

    for (std::uint32_t i = 0; i < mem_props->memoryHeapCount; ++i) {
        stats.allocated_gpu_bytes += budgets[i].statistics.blockBytes;
        stats.allocation_count += budgets[i].statistics.allocationCount;
        if (device_->capabilities().memory_budget_extension) {
            stats.reported_budget_bytes += budgets[i].budget;
            stats.reported_usage_bytes += budgets[i].usage;
        }
    }
    stats.memory_budget_supported = device_->capabilities().memory_budget_extension;

    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& s : buffers_) {
        if (s.occupied) {
            ++stats.active_buffer_count;
            stats.logical_buffer_bytes += s.resource.desc.size_bytes;
        }
    }
    for (const auto& s : images_) {
        if (s.occupied) {
            ++stats.active_image_count;
            const auto& d = s.resource.desc;
            stats.logical_image_bytes +=
                static_cast<std::uint64_t>(d.width) * d.height * d.depth *
                d.array_layers * bytes_per_pixel(d.format);
        }
    }
    for (const auto& s : samplers_) {
        if (s.occupied) {
            ++stats.active_sampler_count;
        }
    }
    stats.pending_retirements = pending_retirements_.size();
    return stats;
}

} // namespace aether::rhi::vulkan
