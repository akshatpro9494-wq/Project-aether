#pragma once

#include "aether/core/result.hpp"
#include "aether/rhi/types.hpp"

#include <volk.h>

#include <string>
#include <string_view>

namespace aether::rhi::vulkan {

[[nodiscard]] constexpr std::string_view vk_result_to_string(VkResult res) noexcept {
    switch (res) {
        case VK_SUCCESS: return "VK_SUCCESS";
        case VK_NOT_READY: return "VK_NOT_READY";
        case VK_TIMEOUT: return "VK_TIMEOUT";
        case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
        case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
        case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
        case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
        case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
        case VK_ERROR_MEMORY_MAP_FAILED: return "VK_ERROR_MEMORY_MAP_FAILED";
        case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
        case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
        case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
        case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
        case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
        case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
        default: return "VK_RESULT_OTHER";
    }
}

[[nodiscard]] constexpr VkFormat to_vk_format(Format fmt) noexcept {
    switch (fmt) {
        case Format::Undefined: return VK_FORMAT_UNDEFINED;
        case Format::R8G8B8A8_Unorm: return VK_FORMAT_R8G8B8A8_UNORM;
        case Format::R8G8B8A8_Srgb: return VK_FORMAT_R8G8B8A8_SRGB;
        case Format::B8G8R8A8_Unorm: return VK_FORMAT_B8G8R8A8_UNORM;
        case Format::B8G8R8A8_Srgb: return VK_FORMAT_B8G8R8A8_SRGB;
        case Format::R16G16B16A16_Float: return VK_FORMAT_R16G16B16A16_SFLOAT;
        case Format::R32G32B32A32_Float: return VK_FORMAT_R32G32B32A32_SFLOAT;
        case Format::D32_Float: return VK_FORMAT_D32_SFLOAT;
        case Format::D24_Unorm_S8_Uint: return VK_FORMAT_D24_UNORM_S8_UINT;
    }
    return VK_FORMAT_UNDEFINED;
}

[[nodiscard]] constexpr Format from_vk_format(VkFormat fmt) noexcept {
    switch (fmt) {
        case VK_FORMAT_R8G8B8A8_UNORM: return Format::R8G8B8A8_Unorm;
        case VK_FORMAT_R8G8B8A8_SRGB: return Format::R8G8B8A8_Srgb;
        case VK_FORMAT_B8G8R8A8_UNORM: return Format::B8G8R8A8_Unorm;
        case VK_FORMAT_B8G8R8A8_SRGB: return Format::B8G8R8A8_Srgb;
        case VK_FORMAT_R16G16B16A16_SFLOAT: return Format::R16G16B16A16_Float;
        case VK_FORMAT_R32G32B32A32_SFLOAT: return Format::R32G32B32A32_Float;
        case VK_FORMAT_D32_SFLOAT: return Format::D32_Float;
        case VK_FORMAT_D24_UNORM_S8_UINT: return Format::D24_Unorm_S8_Uint;
        default: return Format::Undefined;
    }
}

[[nodiscard]] constexpr bool is_depth_format(Format fmt) noexcept {
    return fmt == Format::D32_Float || fmt == Format::D24_Unorm_S8_Uint;
}

[[nodiscard]] constexpr std::uint32_t bytes_per_pixel(Format fmt) noexcept {
    switch (fmt) {
        case Format::R8G8B8A8_Unorm:
        case Format::R8G8B8A8_Srgb:
        case Format::B8G8R8A8_Unorm:
        case Format::B8G8R8A8_Srgb:
        case Format::D32_Float:
        case Format::D24_Unorm_S8_Uint:
            return 4;
        case Format::R16G16B16A16_Float:
            return 8;
        case Format::R32G32B32A32_Float:
            return 16;
        case Format::Undefined:
            return 0;
    }
    return 0;
}

} // namespace aether::rhi::vulkan
