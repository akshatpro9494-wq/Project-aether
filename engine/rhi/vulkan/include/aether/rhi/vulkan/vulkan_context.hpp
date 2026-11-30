#pragma once

#include "aether/core/result.hpp"
#include "aether/rhi/types.hpp"
#include "aether/rhi/vulkan/vk_common.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace aether::platform {
class Window;
}

namespace aether::rhi::vulkan {

struct InstanceConfig {
    std::string application_name{"AETHER"};
    bool enable_validation{true};
    bool headless{false};
    std::vector<const char*> extra_extensions;
};

class VulkanInstance {
public:
    VulkanInstance() = default;
    ~VulkanInstance();

    VulkanInstance(const VulkanInstance&) = delete;
    VulkanInstance& operator=(const VulkanInstance&) = delete;

    [[nodiscard]] core::Result<void> initialize(const InstanceConfig& config,
                                                const platform::Window* window = nullptr);
    void shutdown() noexcept;

    [[nodiscard]] core::Result<VkSurfaceKHR> create_surface(const platform::Window& window) const;
    void destroy_surface(VkSurfaceKHR surface) const noexcept;

    [[nodiscard]] VkInstance handle() const noexcept { return instance_; }
    [[nodiscard]] bool validation_enabled() const noexcept { return validation_active_; }
    [[nodiscard]] std::uint32_t loader_api_version() const noexcept { return loader_api_version_; }

    [[nodiscard]] std::uint64_t validation_error_count() const noexcept {
        return validation_errors_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::uint64_t validation_warning_count() const noexcept {
        return validation_warnings_.load(std::memory_order_relaxed);
    }
    void reset_validation_counters() noexcept {
        validation_errors_.store(0, std::memory_order_relaxed);
        validation_warnings_.store(0, std::memory_order_relaxed);
    }

private:
    static VKAPI_ATTR VkBool32 VKAPI_CALL debug_callback(
        VkDebugUtilsMessageSeverityFlagBitsEXT severity,
        VkDebugUtilsMessageTypeFlagsEXT type,
        const VkDebugUtilsMessengerCallbackDataEXT* data,
        void* user_data);

    VkInstance instance_{VK_NULL_HANDLE};
    VkDebugUtilsMessengerEXT debug_messenger_{VK_NULL_HANDLE};
    bool validation_active_{false};
    std::uint32_t loader_api_version_{0};
    std::atomic<std::uint64_t> validation_errors_{0};
    std::atomic<std::uint64_t> validation_warnings_{0};
};

struct QueueSelection {
    std::uint32_t graphics_family{UINT32_MAX};
    std::uint32_t present_family{UINT32_MAX};
    std::optional<std::uint32_t> dedicated_compute_family;
    std::optional<std::uint32_t> dedicated_transfer_family;
};

struct PhysicalDeviceReport {
    VkPhysicalDevice device{VK_NULL_HANDLE};
    GpuCapabilities capabilities;
    QueueSelection queues;
    std::int64_t score{0};
    bool meets_baseline{false};
    std::string rejection_reason;
};

class VulkanDevice {
public:
    VulkanDevice() = default;
    ~VulkanDevice();

    VulkanDevice(const VulkanDevice&) = delete;
    VulkanDevice& operator=(const VulkanDevice&) = delete;

    [[nodiscard]] core::Result<void> initialize(const VulkanInstance& instance,
                                                VkSurfaceKHR surface = VK_NULL_HANDLE,
                                                std::string_view preferred_gpu = "auto");
    void shutdown() noexcept;

    void wait_idle() const noexcept;

    [[nodiscard]] VkInstance instance_handle() const noexcept { return instance_; }
    [[nodiscard]] VkPhysicalDevice physical_device() const noexcept { return physical_device_; }
    [[nodiscard]] VkDevice handle() const noexcept { return device_; }
    [[nodiscard]] VkQueue graphics_queue() const noexcept { return graphics_queue_; }
    [[nodiscard]] VkQueue present_queue() const noexcept { return present_queue_; }
    [[nodiscard]] VkQueue compute_queue() const noexcept { return compute_queue_; }
    [[nodiscard]] VkQueue transfer_queue() const noexcept { return transfer_queue_; }
    [[nodiscard]] const QueueSelection& queue_indices() const noexcept { return queues_; }
    [[nodiscard]] const GpuCapabilities& capabilities() const noexcept { return capabilities_; }
    [[nodiscard]] const VkPhysicalDeviceProperties2& properties2() const noexcept { return props2_; }
    [[nodiscard]] const std::vector<PhysicalDeviceReport>& enumerated_devices() const noexcept {
        return enumerated_reports_;
    }

    // Immediate one-shot command buffer helper for uploads/readbacks/init.
    [[nodiscard]] core::Result<void> submit_immediate(
        const std::function<void(VkCommandBuffer cmd)>& record_fn) const;

    // Debug naming & command labels (no-op if VK_EXT_debug_utils is unavailable).
    void set_debug_name(VkObjectType type, std::uint64_t handle, const char* name) const noexcept;
    void begin_cmd_label(VkCommandBuffer cmd, const char* label, const float color[4] = nullptr) const noexcept;
    void end_cmd_label(VkCommandBuffer cmd) const noexcept;

private:
    VkInstance instance_{VK_NULL_HANDLE};
    VkPhysicalDevice physical_device_{VK_NULL_HANDLE};
    VkDevice device_{VK_NULL_HANDLE};
    VkQueue graphics_queue_{VK_NULL_HANDLE};
    VkQueue present_queue_{VK_NULL_HANDLE};
    VkQueue compute_queue_{VK_NULL_HANDLE};
    VkQueue transfer_queue_{VK_NULL_HANDLE};
    VkCommandPool immediate_pool_{VK_NULL_HANDLE};
    QueueSelection queues_{};
    GpuCapabilities capabilities_{};
    VkPhysicalDeviceProperties2 props2_{};
    std::vector<PhysicalDeviceReport> enumerated_reports_;
    bool debug_utils_enabled_{false};
};

} // namespace aether::rhi::vulkan
