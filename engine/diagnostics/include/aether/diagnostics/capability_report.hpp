#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace aether::diagnostics {

struct SystemCapabilityData {
    std::string engine_version;
    std::string os_name;
    std::string cpu_name;
    std::uint32_t logical_threads{0};
    std::uint64_t total_ram_mib{0};
    std::uint64_t available_ram_mib{0};
    std::string gpu_name{"N/A (Headless/Uninitialized)"};
    std::string gpu_driver;
    std::string vulkan_api_version;
    std::vector<std::string> queue_capabilities;
    std::vector<std::string> optional_technologies;
    std::vector<std::string> enabled_extensions;
    std::vector<std::string> enabled_features;
    std::string active_config_summary;
};

[[nodiscard]] std::string format_capability_report(const SystemCapabilityData& data);

} // namespace aether::diagnostics
