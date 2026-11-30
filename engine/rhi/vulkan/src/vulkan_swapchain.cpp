#include "aether/rhi/vulkan/vulkan_swapchain.hpp"
#include "aether/diagnostics/logger.hpp"

#include <algorithm>
#include <array>

namespace aether::rhi::vulkan {

VulkanSwapchain::~VulkanSwapchain() {
    shutdown();
}

core::Result<void> VulkanSwapchain::initialize(const VulkanDevice& device,
                                               VkSurfaceKHR surface,
                                               const SwapchainConfig& config) {
    if (surface == VK_NULL_HANDLE) {
        return core::Result<void>::fail(core::ErrorCode::InvalidArgument,
                                        "VulkanSwapchain::initialize requires valid VkSurfaceKHR");
    }

    device_ = &device;
    surface_ = surface;
    config_ = config;
    config_.frames_in_flight = std::clamp(config_.frames_in_flight, 1U, 4U);

    frames_.resize(config_.frames_in_flight);
    for (std::uint32_t i = 0; i < config_.frames_in_flight; ++i) {
        auto& f = frames_[i];

        VkCommandPoolCreateInfo pool_ci{};
        pool_ci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool_ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool_ci.queueFamilyIndex = device.queue_indices().graphics_family;
        if (const VkResult r = vkCreateCommandPool(device.handle(), &pool_ci, nullptr, &f.cmd_pool);
            r != VK_SUCCESS) {
            shutdown();
            return core::Result<void>::fail(core::ErrorCode::VulkanError,
                                            "Failed creating frame command pool: " + std::string(vk_result_to_string(r)));
        }

        VkCommandBufferAllocateInfo cb_ai{};
        cb_ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cb_ai.commandPool = f.cmd_pool;
        cb_ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cb_ai.commandBufferCount = 1;
        if (const VkResult r = vkAllocateCommandBuffers(device.handle(), &cb_ai, &f.cmd);
            r != VK_SUCCESS) {
            shutdown();
            return core::Result<void>::fail(core::ErrorCode::VulkanError,
                                            "Failed allocating frame command buffer: " + std::string(vk_result_to_string(r)));
        }

        VkSemaphoreCreateInfo sem_ci{};
        sem_ci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        if (const VkResult r = vkCreateSemaphore(device.handle(), &sem_ci, nullptr, &f.image_available);
            r != VK_SUCCESS) {
            shutdown();
            return core::Result<void>::fail(core::ErrorCode::VulkanError,
                                            "Failed creating acquire semaphore: " + std::string(vk_result_to_string(r)));
        }

        VkFenceCreateInfo fence_ci{};
        fence_ci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fence_ci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (const VkResult r = vkCreateFence(device.handle(), &fence_ci, nullptr, &f.in_flight);
            r != VK_SUCCESS) {
            shutdown();
            return core::Result<void>::fail(core::ErrorCode::VulkanError,
                                            "Failed creating frame fence: " + std::string(vk_result_to_string(r)));
        }
    }

    return create_swapchain_objects(config_.width, config_.height);
}

void VulkanSwapchain::shutdown() noexcept {
    if (!device_ || device_->handle() == VK_NULL_HANDLE) {
        return;
    }
    device_->wait_idle();
    destroy_swapchain_objects();

    for (auto& f : frames_) {
        if (f.in_flight != VK_NULL_HANDLE) vkDestroyFence(device_->handle(), f.in_flight, nullptr);
        if (f.image_available != VK_NULL_HANDLE) vkDestroySemaphore(device_->handle(), f.image_available, nullptr);
        if (f.cmd_pool != VK_NULL_HANDLE) vkDestroyCommandPool(device_->handle(), f.cmd_pool, nullptr);
    }
    frames_.clear();
    device_ = nullptr;
    surface_ = VK_NULL_HANDLE;
}

core::Result<void> VulkanSwapchain::create_swapchain_objects(std::uint32_t width, std::uint32_t height) {
    VkSurfaceCapabilitiesKHR caps{};
    const VkResult cap_res = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device_->physical_device(), surface_, &caps);
    if (cap_res != VK_SUCCESS) {
        return core::Result<void>::fail(
            core::ErrorCode::VulkanError,
            "vkGetPhysicalDeviceSurfaceCapabilitiesKHR failed: " + std::string(vk_result_to_string(cap_res)));
    }

    VkExtent2D chosen_extent{};
    if (caps.currentExtent.width != UINT32_MAX) {
        chosen_extent = caps.currentExtent;
    } else {
        chosen_extent.width = std::clamp(width, caps.minImageExtent.width, caps.maxImageExtent.width);
        chosen_extent.height = std::clamp(height, caps.minImageExtent.height, caps.maxImageExtent.height);
    }

    if (chosen_extent.width == 0 || chosen_extent.height == 0) {
        return core::Result<void>::ok(); // Minimized; defer creation until non-zero extent
    }

    std::uint32_t fmt_count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(device_->physical_device(), surface_, &fmt_count, nullptr);
    if (fmt_count == 0) {
        return core::Result<void>::fail(core::ErrorCode::VulkanError, "No Vulkan surface formats available");
    }
    std::vector<VkSurfaceFormatKHR> formats(fmt_count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(device_->physical_device(), surface_, &fmt_count, formats.data());

    surface_format_ = formats.front();
    for (const auto& f : formats) {
        if ((f.format == VK_FORMAT_B8G8R8A8_SRGB || f.format == VK_FORMAT_R8G8B8A8_SRGB) &&
            f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            surface_format_ = f;
            break;
        }
    }

    std::uint32_t mode_count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(device_->physical_device(), surface_, &mode_count, nullptr);
    std::vector<VkPresentModeKHR> modes(mode_count);
    if (mode_count > 0) {
        vkGetPhysicalDeviceSurfacePresentModesKHR(device_->physical_device(), surface_, &mode_count, modes.data());
    }

    present_mode_ = VK_PRESENT_MODE_FIFO_KHR; // Guaranteed fallback
    if (!config_.vsync) {
        if (std::find(modes.begin(), modes.end(), VK_PRESENT_MODE_MAILBOX_KHR) != modes.end()) {
            present_mode_ = VK_PRESENT_MODE_MAILBOX_KHR;
        } else if (std::find(modes.begin(), modes.end(), VK_PRESENT_MODE_IMMEDIATE_KHR) != modes.end()) {
            present_mode_ = VK_PRESENT_MODE_IMMEDIATE_KHR;
        }
    }

    std::uint32_t desired_images = std::max(caps.minImageCount + 1, config_.frames_in_flight + 1);
    if (caps.maxImageCount > 0 && desired_images > caps.maxImageCount) {
        desired_images = caps.maxImageCount;
    }

    VkSwapchainCreateInfoKHR sci{};
    sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    sci.surface = surface_;
    sci.minImageCount = desired_images;
    sci.imageFormat = surface_format_.format;
    sci.imageColorSpace = surface_format_.colorSpace;
    sci.imageExtent = chosen_extent;
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    const auto& q = device_->queue_indices();
    const std::array<std::uint32_t, 2> queue_families{q.graphics_family, q.present_family};
    if (q.graphics_family != q.present_family) {
        sci.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        sci.queueFamilyIndexCount = 2;
        sci.pQueueFamilyIndices = queue_families.data();
    } else {
        sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }

    sci.preTransform = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
        ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
        : caps.currentTransform;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if ((caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) == 0) {
        if (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR) {
            sci.compositeAlpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
        } else if (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR) {
            sci.compositeAlpha = VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
        }
    }
    sci.presentMode = present_mode_;
    sci.clipped = VK_TRUE;
    sci.oldSwapchain = swapchain_;

    VkSwapchainKHR new_swapchain = VK_NULL_HANDLE;
    const VkResult res = vkCreateSwapchainKHR(device_->handle(), &sci, nullptr, &new_swapchain);
    if (res != VK_SUCCESS) {
        return core::Result<void>::fail(
            core::ErrorCode::VulkanError,
            "vkCreateSwapchainKHR() failed: " + std::string(vk_result_to_string(res)));
    }

    // Destroy old swapchain views/semaphores/handle AFTER creating new one with oldSwapchain
    destroy_swapchain_objects();
    swapchain_ = new_swapchain;
    extent_ = chosen_extent;
    config_.width = chosen_extent.width;
    config_.height = chosen_extent.height;

    std::uint32_t img_count = 0;
    vkGetSwapchainImagesKHR(device_->handle(), swapchain_, &img_count, nullptr);
    images_.resize(img_count);
    vkGetSwapchainImagesKHR(device_->handle(), swapchain_, &img_count, images_.data());

    image_views_.resize(img_count, VK_NULL_HANDLE);
    render_finished_per_image_.resize(img_count, VK_NULL_HANDLE);

    for (std::uint32_t i = 0; i < img_count; ++i) {
        VkImageViewCreateInfo vci{};
        vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vci.image = images_[i];
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = surface_format_.format;
        vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vci.subresourceRange.levelCount = 1;
        vci.subresourceRange.layerCount = 1;

        if (const VkResult vr = vkCreateImageView(device_->handle(), &vci, nullptr, &image_views_[i]);
            vr != VK_SUCCESS) {
            destroy_swapchain_objects();
            return core::Result<void>::fail(core::ErrorCode::VulkanError,
                                            "Failed creating swapchain image view");
        }

        VkSemaphoreCreateInfo sem_ci{};
        sem_ci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        if (const VkResult sr = vkCreateSemaphore(device_->handle(), &sem_ci, nullptr, &render_finished_per_image_[i]);
            sr != VK_SUCCESS) {
            destroy_swapchain_objects();
            return core::Result<void>::fail(core::ErrorCode::VulkanError,
                                            "Failed creating per-image presentation semaphore");
        }
    }

    needs_recreate_ = false;
    AETHER_LOG_INFO("Swapchain",
                    "Created swapchain " + std::to_string(extent_.width) + "x" +
                        std::to_string(extent_.height) + " (" + std::to_string(img_count) +
                        " images, vsync=" + (config_.vsync ? "on" : "off") + ")");
    return core::Result<void>::ok();
}

void VulkanSwapchain::destroy_swapchain_objects() noexcept {
    if (!device_ || device_->handle() == VK_NULL_HANDLE) return;
    for (VkSemaphore sem : render_finished_per_image_) {
        if (sem != VK_NULL_HANDLE) vkDestroySemaphore(device_->handle(), sem, nullptr);
    }
    render_finished_per_image_.clear();

    for (VkImageView view : image_views_) {
        if (view != VK_NULL_HANDLE) vkDestroyImageView(device_->handle(), view, nullptr);
    }
    image_views_.clear();
    images_.clear();

    if (swapchain_ != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(device_->handle(), swapchain_, nullptr);
        swapchain_ = VK_NULL_HANDLE;
    }
}

core::Result<void> VulkanSwapchain::recreate(std::uint32_t width, std::uint32_t height, bool vsync) {
    if (width == 0 || height == 0) {
        return core::Result<void>::ok();
    }
    device_->wait_idle();
    config_.width = width;
    config_.height = height;
    config_.vsync = vsync;
    return create_swapchain_objects(width, height);
}

void VulkanSwapchain::set_vsync(bool vsync) {
    if (config_.vsync != vsync) {
        config_.vsync = vsync;
        needs_recreate_ = true;
    }
}

core::Result<bool> VulkanSwapchain::begin_frame(std::uint32_t target_width,
                                                std::uint32_t target_height,
                                                AcquiredFrame& out_frame) {
    if (target_width == 0 || target_height == 0) {
        return core::Result<bool>::ok(false);
    }

    bool recreated = false;
    if (swapchain_ == VK_NULL_HANDLE || needs_recreate_ ||
        target_width != extent_.width || target_height != extent_.height) {
        auto r = recreate(target_width, target_height, config_.vsync);
        if (!r) return r.error();
        if (swapchain_ == VK_NULL_HANDLE) {
            return core::Result<bool>::ok(false);
        }
        recreated = true;
    }

    auto& frame = frames_[current_frame_];
    const VkResult wr = vkWaitForFences(device_->handle(), 1, &frame.in_flight, VK_TRUE, UINT64_MAX);
    if (wr != VK_SUCCESS) {
        return core::Result<bool>::fail(
            core::ErrorCode::VulkanError,
            "vkWaitForFences failed: " + std::string(vk_result_to_string(wr)));
    }

    std::uint32_t image_index = 0;
    const VkResult ar = vkAcquireNextImageKHR(
        device_->handle(), swapchain_, UINT64_MAX, frame.image_available, VK_NULL_HANDLE, &image_index);

    if (ar == VK_ERROR_OUT_OF_DATE_KHR) {
        auto r = recreate(target_width, target_height, config_.vsync);
        if (!r) return r.error();
        return core::Result<bool>::ok(false);
    }
    if (ar == VK_SUBOPTIMAL_KHR) {
        needs_recreate_ = true;
    } else if (ar != VK_SUCCESS) {
        return core::Result<bool>::fail(
            core::ErrorCode::VulkanError,
            "vkAcquireNextImageKHR failed: " + std::string(vk_result_to_string(ar)));
    }

    vkResetFences(device_->handle(), 1, &frame.in_flight);
    vkResetCommandPool(device_->handle(), frame.cmd_pool, 0);

    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (const VkResult br = vkBeginCommandBuffer(frame.cmd, &bi); br != VK_SUCCESS) {
        return core::Result<bool>::fail(
            core::ErrorCode::VulkanError,
            "vkBeginCommandBuffer failed: " + std::string(vk_result_to_string(br)));
    }

    out_frame = AcquiredFrame{
        .frame_index = current_frame_,
        .image_index = image_index,
        .cmd = frame.cmd,
        .swapchain_image = images_[image_index],
        .swapchain_view = image_views_[image_index],
        .extent = extent_,
        .format = surface_format_.format,
        .swapchain_recreated = recreated,
    };
    return core::Result<bool>::ok(true);
}

core::Result<void> VulkanSwapchain::end_frame(const AcquiredFrame& acquired,
                                              VulkanResourceManager& resources) {
    auto& frame = frames_[acquired.frame_index];
    if (const VkResult er = vkEndCommandBuffer(frame.cmd); er != VK_SUCCESS) {
        return core::Result<void>::fail(
            core::ErrorCode::VulkanError,
            "vkEndCommandBuffer failed: " + std::string(vk_result_to_string(er)));
    }

    const VkSemaphore render_finished = render_finished_per_image_[acquired.image_index];
    const std::uint64_t retire_val = resources.next_submit_timeline_value();

    VkSemaphoreSubmitInfo wait_sem{};
    wait_sem.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    wait_sem.semaphore = frame.image_available;
    wait_sem.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

    VkCommandBufferSubmitInfo cmd_info{};
    cmd_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    cmd_info.commandBuffer = frame.cmd;

    std::array<VkSemaphoreSubmitInfo, 2> signal_sems{};
    signal_sems[0].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    signal_sems[0].semaphore = render_finished;
    signal_sems[0].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

    signal_sems[1].sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    signal_sems[1].semaphore = resources.retirement_semaphore();
    signal_sems[1].value = retire_val;
    signal_sems[1].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

    VkSubmitInfo2 submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit.waitSemaphoreInfoCount = 1;
    submit.pWaitSemaphoreInfos = &wait_sem;
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &cmd_info;
    submit.signalSemaphoreInfoCount = static_cast<std::uint32_t>(signal_sems.size());
    submit.pSignalSemaphoreInfos = signal_sems.data();

    const VkResult sr = vkQueueSubmit2(device_->graphics_queue(), 1, &submit, frame.in_flight);
    if (sr != VK_SUCCESS) {
        return core::Result<void>::fail(
            core::ErrorCode::VulkanError,
            "vkQueueSubmit2 failed: " + std::string(vk_result_to_string(sr)));
    }

    VkPresentInfoKHR present{};
    present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &render_finished;
    present.swapchainCount = 1;
    present.pSwapchains = &swapchain_;
    present.pImageIndices = &acquired.image_index;

    const VkResult pr = vkQueuePresentKHR(device_->present_queue(), &present);
    if (pr == VK_ERROR_OUT_OF_DATE_KHR || pr == VK_SUBOPTIMAL_KHR) {
        needs_recreate_ = true;
    } else if (pr != VK_SUCCESS) {
        return core::Result<void>::fail(
            core::ErrorCode::VulkanError,
            "vkQueuePresentKHR failed: " + std::string(vk_result_to_string(pr)));
    }

    current_frame_ = (current_frame_ + 1) % config_.frames_in_flight;
    return core::Result<void>::ok();
}

} // namespace aether::rhi::vulkan
