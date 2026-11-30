#include "aether/rhi/vulkan/vulkan_context.hpp"
#include "aether/diagnostics/logger.hpp"
#include "aether/platform/platform.hpp"

#if AETHER_HAS_GLFW
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#endif

#include <algorithm>
#include <cstring>
#include <set>
#include <sstream>

#ifndef VK_API_VERSION_1_4
#define VK_API_VERSION_1_4 VK_MAKE_API_VERSION(0, 1, 4, 0)
#endif

namespace aether::rhi::vulkan {

namespace {

std::string vendor_name_from_id(std::uint32_t vendor_id) {
    switch (vendor_id) {
        case 0x10DE: return "NVIDIA";
        case 0x1002: return "AMD";
        case 0x8086: return "Intel";
        case 0x13B5: return "ARM";
        case 0x5143: return "Qualcomm";
        case 0x10005: return "Mesa (Software/Lavapipe)";
        default: {
            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "0x%04X", vendor_id);
            return std::string(buf);
        }
    }
}

std::string lower_ascii(std::string_view sv) {
    std::string out(sv);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

bool has_extension(const std::vector<VkExtensionProperties>& exts, const char* name) {
    return std::any_of(exts.begin(), exts.end(), [name](const VkExtensionProperties& p) {
        return std::strcmp(p.extensionName, name) == 0;
    });
}

bool has_layer(const std::vector<VkLayerProperties>& layers, const char* name) {
    return std::any_of(layers.begin(), layers.end(), [name](const VkLayerProperties& p) {
        return std::strcmp(p.layerName, name) == 0;
    });
}

} // namespace

VulkanInstance::~VulkanInstance() {
    shutdown();
}

VKAPI_ATTR VkBool32 VKAPI_CALL VulkanInstance::debug_callback(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT /*type*/,
    const VkDebugUtilsMessengerCallbackDataEXT* data,
    void* user_data) {
    auto* self = static_cast<VulkanInstance*>(user_data);
    const std::string msg = (data && data->pMessage) ? std::string(data->pMessage) : "Vulkan validation message";

    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        if (self) self->validation_errors_.fetch_add(1, std::memory_order_relaxed);
        AETHER_LOG_ERROR("VulkanValidation", msg);
    } else if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        if (self) self->validation_warnings_.fetch_add(1, std::memory_order_relaxed);
        AETHER_LOG_WARN("VulkanValidation", msg);
    } else if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT) {
        AETHER_LOG_DEBUG("VulkanValidation", msg);
    } else {
        AETHER_LOG_TRACE("VulkanValidation", msg);
    }
    return VK_FALSE;
}

core::Result<void> VulkanInstance::initialize(const InstanceConfig& config,
                                              const platform::Window* window) {
    if (instance_ != VK_NULL_HANDLE) {
        return core::Result<void>::ok();
    }

    const VkResult volk_res = volkInitialize();
    if (volk_res != VK_SUCCESS) {
        return core::Result<void>::fail(
            core::ErrorCode::VulkanError,
            "volkInitialize() failed (Vulkan loader unavailable): " + std::string(vk_result_to_string(volk_res)));
    }

    loader_api_version_ = volkGetInstanceVersion();
    if (loader_api_version_ < VK_API_VERSION_1_3) {
        return core::Result<void>::fail(
            core::ErrorCode::UnsupportedHardware,
            "Vulkan loader API version < 1.3 (found " +
                std::to_string(VK_API_VERSION_MAJOR(loader_api_version_)) + "." +
                std::to_string(VK_API_VERSION_MINOR(loader_api_version_)) + ")");
    }

    std::uint32_t ext_count = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &ext_count, nullptr);
    std::vector<VkExtensionProperties> available_exts(ext_count);
    if (ext_count > 0) {
        vkEnumerateInstanceExtensionProperties(nullptr, &ext_count, available_exts.data());
    }

    std::uint32_t layer_count = 0;
    vkEnumerateInstanceLayerProperties(&layer_count, nullptr);
    std::vector<VkLayerProperties> available_layers(layer_count);
    if (layer_count > 0) {
        vkEnumerateInstanceLayerProperties(&layer_count, available_layers.data());
    }

    std::vector<const char*> requested_exts;
    if (!config.headless && window != nullptr) {
        auto win_exts = window->required_vulkan_instance_extensions();
        for (const char* e : win_exts) {
            if (!has_extension(available_exts, e)) {
                return core::Result<void>::fail(
                    core::ErrorCode::VulkanError,
                    std::string("Missing required window surface Vulkan extension: ") + e);
            }
            requested_exts.push_back(e);
        }
    }

    for (const char* extra : config.extra_extensions) {
        if (has_extension(available_exts, extra)) {
            requested_exts.push_back(extra);
        }
    }

    const bool has_debug_utils = has_extension(available_exts, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    std::vector<const char*> requested_layers;
    validation_active_ = false;
    if (config.enable_validation) {
        constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";
        if (has_layer(available_layers, kValidationLayer)) {
            requested_layers.push_back(kValidationLayer);
            validation_active_ = true;
            if (has_debug_utils) {
                requested_exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            }
        } else {
            AETHER_LOG_WARN("Vulkan", "Validation requested, but VK_LAYER_KHRONOS_validation is not installed");
        }
    } else if (has_debug_utils) {
        // Still enable debug utils for object naming & command labels when available
        requested_exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }

    // Deduplicate requested extensions
    std::vector<const char*> unique_exts;
    for (const char* e : requested_exts) {
        if (std::none_of(unique_exts.begin(), unique_exts.end(), [e](const char* existing) {
                return std::strcmp(existing, e) == 0;
            })) {
            unique_exts.push_back(e);
        }
    }

    VkApplicationInfo app_info{};
    app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app_info.pApplicationName = config.application_name.c_str();
    app_info.applicationVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    app_info.pEngineName = "AETHER";
    app_info.engineVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    app_info.apiVersion = (loader_api_version_ >= VK_API_VERSION_1_4) ? VK_API_VERSION_1_4 : VK_API_VERSION_1_3;

    VkDebugUtilsMessengerCreateInfoEXT debug_ci{};
    debug_ci.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    debug_ci.messageSeverity =
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    debug_ci.messageType =
        VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    debug_ci.pfnUserCallback = &VulkanInstance::debug_callback;
    debug_ci.pUserData = this;

    VkInstanceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app_info;
    ci.enabledLayerCount = static_cast<std::uint32_t>(requested_layers.size());
    ci.ppEnabledLayerNames = requested_layers.empty() ? nullptr : requested_layers.data();
    ci.enabledExtensionCount = static_cast<std::uint32_t>(unique_exts.size());
    ci.ppEnabledExtensionNames = unique_exts.empty() ? nullptr : unique_exts.data();
    if (validation_active_ && has_debug_utils) {
        ci.pNext = &debug_ci;
    }

    const VkResult res = vkCreateInstance(&ci, nullptr, &instance_);
    if (res != VK_SUCCESS) {
        return core::Result<void>::fail(
            core::ErrorCode::VulkanError,
            "vkCreateInstance() failed: " + std::string(vk_result_to_string(res)));
    }

    volkLoadInstance(instance_);

    if (validation_active_ && has_debug_utils && vkCreateDebugUtilsMessengerEXT != nullptr) {
        const VkResult dbg_res = vkCreateDebugUtilsMessengerEXT(instance_, &debug_ci, nullptr, &debug_messenger_);
        if (dbg_res != VK_SUCCESS) {
            AETHER_LOG_WARN("Vulkan", "Failed to create debug utils messenger");
        }
    }

    AETHER_LOG_INFO("Vulkan",
                    "Created VkInstance (loader API " +
                        std::to_string(VK_API_VERSION_MAJOR(loader_api_version_)) + "." +
                        std::to_string(VK_API_VERSION_MINOR(loader_api_version_)) + "." +
                        std::to_string(VK_API_VERSION_PATCH(loader_api_version_)) +
                        ", validation=" + (validation_active_ ? "on" : "off") + ")");
    return core::Result<void>::ok();
}

void VulkanInstance::shutdown() noexcept {
    if (instance_ != VK_NULL_HANDLE) {
        if (debug_messenger_ != VK_NULL_HANDLE && vkDestroyDebugUtilsMessengerEXT != nullptr) {
            vkDestroyDebugUtilsMessengerEXT(instance_, debug_messenger_, nullptr);
            debug_messenger_ = VK_NULL_HANDLE;
        }
        vkDestroyInstance(instance_, nullptr);
        instance_ = VK_NULL_HANDLE;
    }
    validation_active_ = false;
}

core::Result<VkSurfaceKHR> VulkanInstance::create_surface(const platform::Window& window) const {
#if !AETHER_HAS_GLFW
    (void)window;
    return core::Result<VkSurfaceKHR>::fail(core::ErrorCode::PlatformError,
                                            "Cannot create VkSurfaceKHR without GLFW");
#else
    if (instance_ == VK_NULL_HANDLE || window.native_handle() == nullptr) {
        return core::Result<VkSurfaceKHR>::fail(core::ErrorCode::InvalidArgument,
                                                "Invalid instance or window handle for surface creation");
    }
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    const VkResult res = glfwCreateWindowSurface(instance_, window.native_handle(), nullptr, &surface);
    if (res != VK_SUCCESS) {
        return core::Result<VkSurfaceKHR>::fail(
            core::ErrorCode::VulkanError,
            "glfwCreateWindowSurface() failed: " + std::string(vk_result_to_string(res)));
    }
    return core::Result<VkSurfaceKHR>::ok(surface);
#endif
}

void VulkanInstance::destroy_surface(VkSurfaceKHR surface) const noexcept {
    if (instance_ != VK_NULL_HANDLE && surface != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(instance_, surface, nullptr);
    }
}

VulkanDevice::~VulkanDevice() {
    shutdown();
}

core::Result<void> VulkanDevice::initialize(const VulkanInstance& instance,
                                            VkSurfaceKHR surface,
                                            std::string_view preferred_gpu) {
    if (device_ != VK_NULL_HANDLE) {
        return core::Result<void>::ok();
    }
    instance_ = instance.handle();
    if (instance_ == VK_NULL_HANDLE) {
        return core::Result<void>::fail(core::ErrorCode::InvalidArgument,
                                        "VulkanDevice::initialize called with null VkInstance");
    }

    std::uint32_t gpu_count = 0;
    vkEnumeratePhysicalDevices(instance_, &gpu_count, nullptr);
    if (gpu_count == 0) {
        return core::Result<void>::fail(core::ErrorCode::UnsupportedHardware,
                                        "No Vulkan-capable physical devices found");
    }
    std::vector<VkPhysicalDevice> gpus(gpu_count);
    vkEnumeratePhysicalDevices(instance_, &gpu_count, gpus.data());

    enumerated_reports_.clear();
    enumerated_reports_.reserve(gpu_count);

    for (std::uint32_t dev_idx = 0; dev_idx < gpu_count; ++dev_idx) {
        VkPhysicalDevice pd = gpus[dev_idx];
        PhysicalDeviceReport report;
        report.device = pd;

        VkPhysicalDeviceVulkan13Features f13{};
        f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        VkPhysicalDeviceVulkan12Features f12{};
        f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
        f12.pNext = &f13;
        VkPhysicalDeviceVulkan11Features f11{};
        f11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
        f11.pNext = &f12;
        VkPhysicalDeviceFeatures2 f2{};
        f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        f2.pNext = &f11;
        vkGetPhysicalDeviceFeatures2(pd, &f2);

        VkPhysicalDeviceDriverProperties driver_props{};
        driver_props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
        VkPhysicalDeviceProperties2 p2{};
        p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        p2.pNext = &driver_props;
        vkGetPhysicalDeviceProperties2(pd, &p2);

        VkPhysicalDeviceMemoryProperties mem_props{};
        vkGetPhysicalDeviceMemoryProperties(pd, &mem_props);

        std::uint64_t vram_bytes = 0;
        for (std::uint32_t h = 0; h < mem_props.memoryHeapCount; ++h) {
            if ((mem_props.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
                vram_bytes += mem_props.memoryHeaps[h].size;
            }
        }

        std::uint32_t ext_count = 0;
        vkEnumerateDeviceExtensionProperties(pd, nullptr, &ext_count, nullptr);
        std::vector<VkExtensionProperties> dev_exts(ext_count);
        if (ext_count > 0) {
            vkEnumerateDeviceExtensionProperties(pd, nullptr, &ext_count, dev_exts.data());
        }

        std::uint32_t qf_count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qf_count, nullptr);
        std::vector<VkQueueFamilyProperties> qfs(qf_count);
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qf_count, qfs.data());

        QueueSelection qs;
        for (std::uint32_t q = 0; q < qf_count; ++q) {
            const auto flags = qfs[q].queueFlags;
            if ((flags & VK_QUEUE_GRAPHICS_BIT) && (flags & VK_QUEUE_COMPUTE_BIT)) {
                if (qs.graphics_family == UINT32_MAX) {
                    qs.graphics_family = q;
                }
                if (surface != VK_NULL_HANDLE) {
                    VkBool32 present_ok = VK_FALSE;
                    vkGetPhysicalDeviceSurfaceSupportKHR(pd, q, surface, &present_ok);
                    if (present_ok == VK_TRUE && qs.present_family == UINT32_MAX) {
                        qs.graphics_family = q;
                        qs.present_family = q;
                    }
                }
            }
            if (surface != VK_NULL_HANDLE && qs.present_family == UINT32_MAX) {
                VkBool32 present_ok = VK_FALSE;
                vkGetPhysicalDeviceSurfaceSupportKHR(pd, q, surface, &present_ok);
                if (present_ok == VK_TRUE) {
                    qs.present_family = q;
                }
            }
            if ((flags & VK_QUEUE_COMPUTE_BIT) && !(flags & VK_QUEUE_GRAPHICS_BIT) &&
                !qs.dedicated_compute_family.has_value()) {
                qs.dedicated_compute_family = q;
            }
            if ((flags & VK_QUEUE_TRANSFER_BIT) && !(flags & VK_QUEUE_GRAPHICS_BIT) &&
                !(flags & VK_QUEUE_COMPUTE_BIT) && !qs.dedicated_transfer_family.has_value()) {
                qs.dedicated_transfer_family = q;
            }
        }

        auto& caps = report.capabilities;
        caps.device_name = p2.properties.deviceName;
        caps.vendor_id = p2.properties.vendorID;
        caps.device_id = p2.properties.deviceID;
        caps.vendor_name = vendor_name_from_id(caps.vendor_id);
        caps.driver_info = std::string(driver_props.driverName) + " " + driver_props.driverInfo;
        caps.api_version_major = VK_API_VERSION_MAJOR(p2.properties.apiVersion);
        caps.api_version_minor = VK_API_VERSION_MINOR(p2.properties.apiVersion);
        caps.api_version_patch = VK_API_VERSION_PATCH(p2.properties.apiVersion);
        caps.vulkan_1_4_supported = (p2.properties.apiVersion >= VK_API_VERSION_1_4);
        caps.is_discrete_gpu = (p2.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU);
        caps.is_integrated_gpu = (p2.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU);
        caps.is_software_rasterizer = (p2.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU);
        caps.dynamic_rendering = (f13.dynamicRendering == VK_TRUE);
        caps.synchronization2 = (f13.synchronization2 == VK_TRUE);
        caps.timeline_semaphore = (f12.timelineSemaphore == VK_TRUE);
        caps.descriptor_indexing = (f12.descriptorIndexing == VK_TRUE);
        caps.buffer_device_address = (f12.bufferDeviceAddress == VK_TRUE);
        caps.shader_draw_parameters = (f11.shaderDrawParameters == VK_TRUE);
        caps.multi_draw_indirect = (f2.features.multiDrawIndirect == VK_TRUE);
        caps.draw_indirect_count = (f12.drawIndirectCount == VK_TRUE);
        caps.timestamp_queries = (p2.properties.limits.timestampComputeAndGraphics == VK_TRUE) &&
                                 (qs.graphics_family != UINT32_MAX) &&
                                 (qfs[qs.graphics_family].timestampValidBits > 0);
        caps.timestamp_period_ns = p2.properties.limits.timestampPeriod;
        caps.graphics_timestamp_valid_bits =
            (qs.graphics_family != UINT32_MAX) ? qfs[qs.graphics_family].timestampValidBits : 0;
        caps.dedicated_compute_queue = qs.dedicated_compute_family.has_value();
        caps.dedicated_transfer_queue = qs.dedicated_transfer_family.has_value();
        caps.memory_budget_extension = has_extension(dev_exts, "VK_EXT_memory_budget");
        caps.acceleration_structure = has_extension(dev_exts, "VK_KHR_acceleration_structure") &&
                                      has_extension(dev_exts, "VK_KHR_deferred_host_operations");
        caps.ray_tracing_pipeline = caps.acceleration_structure &&
                                    has_extension(dev_exts, "VK_KHR_ray_tracing_pipeline");
        caps.ray_query = caps.acceleration_structure && has_extension(dev_exts, "VK_KHR_ray_query");
        caps.mesh_shader = has_extension(dev_exts, "VK_EXT_mesh_shader");
        caps.descriptor_buffer = has_extension(dev_exts, "VK_EXT_descriptor_buffer");
        caps.fragment_shading_rate = has_extension(dev_exts, "VK_KHR_fragment_shading_rate");
        caps.device_local_vram_bytes = vram_bytes;

        report.queues = qs;

        // Baseline validation
        bool ok = true;
        std::string reason;
        if (p2.properties.apiVersion < VK_API_VERSION_1_3) {
            ok = false;
            reason = "Vulkan API < 1.3";
        } else if (qs.graphics_family == UINT32_MAX) {
            ok = false;
            reason = "No graphics+compute queue family";
        } else if (surface != VK_NULL_HANDLE && qs.present_family == UINT32_MAX) {
            ok = false;
            reason = "No presentation queue family for surface";
        } else if (surface != VK_NULL_HANDLE && !has_extension(dev_exts, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
            ok = false;
            reason = "Missing VK_KHR_swapchain";
        } else if (!caps.dynamic_rendering || !caps.synchronization2 || !caps.timeline_semaphore) {
            ok = false;
            reason = "Missing mandatory Vulkan 1.3 dynamicRendering/synchronization2/timelineSemaphore";
        }

        report.meets_baseline = ok;
        report.rejection_reason = std::move(reason);
        if (ok) {
            std::int64_t score = 0;
            if (caps.is_discrete_gpu) score += 10000;
            else if (caps.is_integrated_gpu) score += 1000;
            else if (p2.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU) score += 200;
            else if (caps.is_software_rasterizer) score += 50;
            score += static_cast<std::int64_t>(vram_bytes / (256ULL * 1024ULL * 1024ULL));
            if (caps.dedicated_compute_queue) score += 25;
            if (caps.dedicated_transfer_queue) score += 25;
            report.score = score;
        }

        enumerated_reports_.push_back(std::move(report));
    }

    // Select best or explicitly requested physical device
    const PhysicalDeviceReport* selected = nullptr;
    const std::string pref_lower = lower_ascii(preferred_gpu);
    if (!pref_lower.empty() && pref_lower != "auto") {
        // Try numeric index first
        bool is_idx = std::all_of(pref_lower.begin(), pref_lower.end(), [](char c) {
            return c >= '0' && c <= '9';
        });
        if (is_idx) {
            const std::size_t idx = static_cast<std::size_t>(std::stoul(pref_lower));
            if (idx < enumerated_reports_.size()) {
                if (!enumerated_reports_[idx].meets_baseline) {
                    return core::Result<void>::fail(
                        core::ErrorCode::UnsupportedHardware,
                        "Selected GPU index " + std::to_string(idx) + " (" +
                            enumerated_reports_[idx].capabilities.device_name + ") failed baseline: " +
                            enumerated_reports_[idx].rejection_reason);
                }
                selected = &enumerated_reports_[idx];
            }
        } else {
            for (const auto& r : enumerated_reports_) {
                if (lower_ascii(r.capabilities.device_name).find(pref_lower) != std::string::npos) {
                    if (!r.meets_baseline) {
                        return core::Result<void>::fail(
                            core::ErrorCode::UnsupportedHardware,
                            "Requested GPU '" + r.capabilities.device_name + "' failed baseline: " +
                                r.rejection_reason);
                    }
                    selected = &r;
                    break;
                }
            }
        }
        if (!selected) {
            return core::Result<void>::fail(
                core::ErrorCode::InvalidArgument,
                "Requested preferred_gpu '" + std::string(preferred_gpu) + "' was not found");
        }
    } else {
        for (const auto& r : enumerated_reports_) {
            if (r.meets_baseline && (!selected || r.score > selected->score)) {
                selected = &r;
            }
        }
    }

    if (!selected) {
        std::ostringstream oss;
        oss << "No physical device met AETHER Vulkan 1.3 baseline:";
        for (const auto& r : enumerated_reports_) {
            oss << " [" << r.capabilities.device_name << ": " << r.rejection_reason << "]";
        }
        return core::Result<void>::fail(core::ErrorCode::UnsupportedHardware, oss.str());
    }

    physical_device_ = selected->device;
    queues_ = selected->queues;
    capabilities_ = selected->capabilities;

    props2_.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    vkGetPhysicalDeviceProperties2(physical_device_, &props2_);

    // Build queue create infos for unique queue families
    std::set<std::uint32_t> unique_families{queues_.graphics_family};
    if (queues_.present_family != UINT32_MAX) unique_families.insert(queues_.present_family);
    if (queues_.dedicated_compute_family) unique_families.insert(*queues_.dedicated_compute_family);
    if (queues_.dedicated_transfer_family) unique_families.insert(*queues_.dedicated_transfer_family);

    const float priority = 1.0f;
    std::vector<VkDeviceQueueCreateInfo> queue_cis;
    queue_cis.reserve(unique_families.size());
    for (std::uint32_t qf : unique_families) {
        VkDeviceQueueCreateInfo qci{};
        qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        qci.queueFamilyIndex = qf;
        qci.queueCount = 1;
        qci.pQueuePriorities = &priority;
        queue_cis.push_back(qci);
    }

    std::uint32_t ext_count = 0;
    vkEnumerateDeviceExtensionProperties(physical_device_, nullptr, &ext_count, nullptr);
    std::vector<VkExtensionProperties> dev_exts(ext_count);
    vkEnumerateDeviceExtensionProperties(physical_device_, nullptr, &ext_count, dev_exts.data());

    std::vector<const char*> enabled_exts;
    if (surface != VK_NULL_HANDLE) {
        enabled_exts.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    }
    if (capabilities_.memory_budget_extension) {
        enabled_exts.push_back("VK_EXT_memory_budget");
    }

    // Request ONLY supported features
    VkPhysicalDeviceVulkan13Features enable_f13{};
    enable_f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    enable_f13.dynamicRendering = VK_TRUE;
    enable_f13.synchronization2 = VK_TRUE;

    VkPhysicalDeviceVulkan12Features enable_f12{};
    enable_f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    enable_f12.pNext = &enable_f13;
    enable_f12.timelineSemaphore = VK_TRUE;
    if (capabilities_.descriptor_indexing) enable_f12.descriptorIndexing = VK_TRUE;
    if (capabilities_.buffer_device_address) enable_f12.bufferDeviceAddress = VK_TRUE;
    if (capabilities_.draw_indirect_count) enable_f12.drawIndirectCount = VK_TRUE;

    VkPhysicalDeviceVulkan11Features enable_f11{};
    enable_f11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
    enable_f11.pNext = &enable_f12;
    if (capabilities_.shader_draw_parameters) enable_f11.shaderDrawParameters = VK_TRUE;

    VkPhysicalDeviceFeatures2 enable_f2{};
    enable_f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    enable_f2.pNext = &enable_f11;
    if (capabilities_.multi_draw_indirect) enable_f2.features.multiDrawIndirect = VK_TRUE;

    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.pNext = &enable_f2;
    dci.queueCreateInfoCount = static_cast<std::uint32_t>(queue_cis.size());
    dci.pQueueCreateInfos = queue_cis.data();
    dci.enabledExtensionCount = static_cast<std::uint32_t>(enabled_exts.size());
    dci.ppEnabledExtensionNames = enabled_exts.empty() ? nullptr : enabled_exts.data();

    const VkResult res = vkCreateDevice(physical_device_, &dci, nullptr, &device_);
    if (res != VK_SUCCESS) {
        return core::Result<void>::fail(
            core::ErrorCode::VulkanError,
            "vkCreateDevice() failed: " + std::string(vk_result_to_string(res)));
    }

    volkLoadDevice(device_);
    debug_utils_enabled_ = (vkSetDebugUtilsObjectNameEXT != nullptr);

    vkGetDeviceQueue(device_, queues_.graphics_family, 0, &graphics_queue_);
    present_queue_ = (queues_.present_family != UINT32_MAX)
        ? [&]() {
              VkQueue q = VK_NULL_HANDLE;
              vkGetDeviceQueue(device_, queues_.present_family, 0, &q);
              return q;
          }()
        : graphics_queue_;
    compute_queue_ = queues_.dedicated_compute_family
        ? [&]() {
              VkQueue q = VK_NULL_HANDLE;
              vkGetDeviceQueue(device_, *queues_.dedicated_compute_family, 0, &q);
              return q;
          }()
        : graphics_queue_;
    transfer_queue_ = queues_.dedicated_transfer_family
        ? [&]() {
              VkQueue q = VK_NULL_HANDLE;
              vkGetDeviceQueue(device_, *queues_.dedicated_transfer_family, 0, &q);
              return q;
          }()
        : graphics_queue_;

    VkCommandPoolCreateInfo pool_ci{};
    pool_ci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_ci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool_ci.queueFamilyIndex = queues_.graphics_family;
    if (const VkResult pr = vkCreateCommandPool(device_, &pool_ci, nullptr, &immediate_pool_); pr != VK_SUCCESS) {
        shutdown();
        return core::Result<void>::fail(
            core::ErrorCode::VulkanError,
            "Failed to create immediate command pool: " + std::string(vk_result_to_string(pr)));
    }

    capabilities_.enabled_extensions.clear();
    for (const char* ext : enabled_exts) {
        capabilities_.enabled_extensions.emplace_back(ext);
    }
    capabilities_.enabled_features = {"dynamicRendering", "synchronization2", "timelineSemaphore"};
    if (capabilities_.descriptor_indexing) capabilities_.enabled_features.emplace_back("descriptorIndexing");
    if (capabilities_.buffer_device_address) capabilities_.enabled_features.emplace_back("bufferDeviceAddress");
    if (capabilities_.shader_draw_parameters) capabilities_.enabled_features.emplace_back("shaderDrawParameters");
    if (capabilities_.multi_draw_indirect) capabilities_.enabled_features.emplace_back("multiDrawIndirect");

    set_debug_name(VK_OBJECT_TYPE_DEVICE, reinterpret_cast<std::uint64_t>(device_), "AETHER_Device");
    set_debug_name(VK_OBJECT_TYPE_QUEUE, reinterpret_cast<std::uint64_t>(graphics_queue_), "AETHER_GraphicsQueue");

    AETHER_LOG_INFO("Vulkan",
                    "Selected GPU: " + capabilities_.device_name + " (" + capabilities_.driver_info + ")");
    return core::Result<void>::ok();
}

void VulkanDevice::shutdown() noexcept {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
        if (immediate_pool_ != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device_, immediate_pool_, nullptr);
            immediate_pool_ = VK_NULL_HANDLE;
        }
        vkDestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
    }
    physical_device_ = VK_NULL_HANDLE;
    graphics_queue_ = VK_NULL_HANDLE;
    present_queue_ = VK_NULL_HANDLE;
    compute_queue_ = VK_NULL_HANDLE;
    transfer_queue_ = VK_NULL_HANDLE;
}

void VulkanDevice::wait_idle() const noexcept {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }
}

core::Result<void> VulkanDevice::submit_immediate(
    const std::function<void(VkCommandBuffer cmd)>& record_fn) const {
    if (device_ == VK_NULL_HANDLE || immediate_pool_ == VK_NULL_HANDLE) {
        return core::Result<void>::fail(core::ErrorCode::InvalidArgument,
                                        "submit_immediate called on uninitialized VulkanDevice");
    }

    VkCommandBufferAllocateInfo alloc_info{};
    alloc_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    alloc_info.commandPool = immediate_pool_;
    alloc_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc_info.commandBufferCount = 1;

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (const VkResult r = vkAllocateCommandBuffers(device_, &alloc_info, &cmd); r != VK_SUCCESS) {
        return core::Result<void>::fail(core::ErrorCode::VulkanError,
                                        "vkAllocateCommandBuffers failed: " + std::string(vk_result_to_string(r)));
    }

    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &begin_info);
    record_fn(cmd);
    vkEndCommandBuffer(cmd);

    VkFenceCreateInfo fence_ci{};
    fence_ci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkFence fence = VK_NULL_HANDLE;
    vkCreateFence(device_, &fence_ci, nullptr, &fence);

    VkCommandBufferSubmitInfo cmd_info{};
    cmd_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    cmd_info.commandBuffer = cmd;

    VkSubmitInfo2 submit_info{};
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit_info.commandBufferInfoCount = 1;
    submit_info.pCommandBufferInfos = &cmd_info;

    const VkResult sr = vkQueueSubmit2(graphics_queue_, 1, &submit_info, fence);
    if (sr == VK_SUCCESS) {
        vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX);
    }

    vkDestroyFence(device_, fence, nullptr);
    vkFreeCommandBuffers(device_, immediate_pool_, 1, &cmd);

    if (sr != VK_SUCCESS) {
        return core::Result<void>::fail(core::ErrorCode::VulkanError,
                                        "vkQueueSubmit2 (immediate) failed: " + std::string(vk_result_to_string(sr)));
    }
    return core::Result<void>::ok();
}

void VulkanDevice::set_debug_name(VkObjectType type, std::uint64_t handle, const char* name) const noexcept {
    if (!debug_utils_enabled_ || device_ == VK_NULL_HANDLE || !name || handle == 0) {
        return;
    }
    VkDebugUtilsObjectNameInfoEXT info{};
    info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
    info.objectType = type;
    info.objectHandle = handle;
    info.pObjectName = name;
    vkSetDebugUtilsObjectNameEXT(device_, &info);
}

void VulkanDevice::begin_cmd_label(VkCommandBuffer cmd, const char* label, const float color[4]) const noexcept {
    if (!debug_utils_enabled_ || vkCmdBeginDebugUtilsLabelEXT == nullptr || !label) {
        return;
    }
    VkDebugUtilsLabelEXT lbl{};
    lbl.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT;
    lbl.pLabelName = label;
    if (color) {
        std::memcpy(lbl.color, color, sizeof(float) * 4);
    } else {
        lbl.color[0] = 0.25f;
        lbl.color[1] = 0.65f;
        lbl.color[2] = 0.95f;
        lbl.color[3] = 1.0f;
    }
    vkCmdBeginDebugUtilsLabelEXT(cmd, &lbl);
}

void VulkanDevice::end_cmd_label(VkCommandBuffer cmd) const noexcept {
    if (debug_utils_enabled_ && vkCmdEndDebugUtilsLabelEXT != nullptr) {
        vkCmdEndDebugUtilsLabelEXT(cmd);
    }
}

} // namespace aether::rhi::vulkan
