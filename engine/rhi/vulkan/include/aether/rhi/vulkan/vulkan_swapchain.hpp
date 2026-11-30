#pragma once

#include "aether/core/result.hpp"
#include "aether/rhi/vulkan/vulkan_context.hpp"
#include "aether/rhi/vulkan/vulkan_resource_manager.hpp"

#include <cstdint>
#include <vector>

namespace aether::rhi::vulkan {

struct SwapchainConfig {
    std::uint32_t width{1280};
    std::uint32_t height{720};
    bool vsync{true};
    std::uint32_t frames_in_flight{2};
};

struct AcquiredFrame {
    std::uint32_t frame_index{0};
    std::uint32_t image_index{0};
    VkCommandBuffer cmd{VK_NULL_HANDLE};
    VkImage swapchain_image{VK_NULL_HANDLE};
    VkImageView swapchain_view{VK_NULL_HANDLE};
    VkExtent2D extent{};
    VkFormat format{VK_FORMAT_UNDEFINED};
    bool swapchain_recreated{false};
};

class VulkanSwapchain {
public:
    VulkanSwapchain() = default;
    ~VulkanSwapchain();

    VulkanSwapchain(const VulkanSwapchain&) = delete;
    VulkanSwapchain& operator=(const VulkanSwapchain&) = delete;

    [[nodiscard]] core::Result<void> initialize(const VulkanDevice& device,
                                                VkSurfaceKHR surface,
                                                const SwapchainConfig& config);
    void shutdown() noexcept;

    [[nodiscard]] core::Result<void> recreate(std::uint32_t width,
                                              std::uint32_t height,
                                              bool vsync);

    // Acquires next swapchain image and resets the current frame command buffer.
    // Returns Result<bool>: true if acquired and ready to record, false if minimized/skipped.
    [[nodiscard]] core::Result<bool> begin_frame(std::uint32_t target_width,
                                                 std::uint32_t target_height,
                                                 AcquiredFrame& out_frame);

    // Submits recorded command buffer with timeline retirement signal and presents.
    [[nodiscard]] core::Result<void> end_frame(const AcquiredFrame& frame,
                                               VulkanResourceManager& resources);

    void set_vsync(bool vsync);
    [[nodiscard]] bool vsync() const noexcept { return config_.vsync; }
    [[nodiscard]] VkExtent2D extent() const noexcept { return extent_; }
    [[nodiscard]] VkFormat format() const noexcept { return surface_format_.format; }
    [[nodiscard]] std::uint32_t image_count() const noexcept {
        return static_cast<std::uint32_t>(images_.size());
    }
    [[nodiscard]] std::uint32_t frames_in_flight() const noexcept {
        return config_.frames_in_flight;
    }

private:
    struct FrameSync {
        VkCommandPool cmd_pool{VK_NULL_HANDLE};
        VkCommandBuffer cmd{VK_NULL_HANDLE};
        VkSemaphore image_available{VK_NULL_HANDLE};
        VkFence in_flight{VK_NULL_HANDLE};
    };

    core::Result<void> create_swapchain_objects(std::uint32_t width, std::uint32_t height);
    void destroy_swapchain_objects() noexcept;

    const VulkanDevice* device_{nullptr};
    VkSurfaceKHR surface_{VK_NULL_HANDLE};
    SwapchainConfig config_{};

    VkSwapchainKHR swapchain_{VK_NULL_HANDLE};
    VkSurfaceFormatKHR surface_format_{};
    VkPresentModeKHR present_mode_{VK_PRESENT_MODE_FIFO_KHR};
    VkExtent2D extent_{};

    std::vector<VkImage> images_;
    std::vector<VkImageView> image_views_;
    // Indexed by swapchain image_index (not frame_index!) to ensure presentation semaphore reuse safety.
    std::vector<VkSemaphore> render_finished_per_image_;

    std::vector<FrameSync> frames_;
    std::uint32_t current_frame_{0};
    bool needs_recreate_{false};
};

} // namespace aether::rhi::vulkan
