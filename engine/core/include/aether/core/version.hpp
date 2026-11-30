#pragma once

#include <cstdint>
#include <string_view>

namespace aether::core {

struct Version {
    std::uint32_t major{0};
    std::uint32_t minor{1};
    std::uint32_t patch{0};
    std::string_view prerelease{"dev"};
};

inline constexpr Version kEngineVersion{0, 1, 0, "dev"};
inline constexpr std::string_view kEngineName{"AETHER"};
inline constexpr std::string_view kEngineVersionString{"0.1.0-dev"};

} // namespace aether::core
