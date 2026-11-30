#pragma once

#include "aether/core/result.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace aether::core {

struct CliOverrides {
    std::string config_path{"config/aether.toml"};
    std::optional<std::uint32_t> width;
    std::optional<std::uint32_t> height;
    std::optional<bool> fullscreen;
    std::optional<bool> headless;
    std::optional<bool> vsync;
    std::optional<bool> validation;
    std::optional<std::uint32_t> frames_in_flight;
    std::optional<std::string> preferred_gpu;
    std::optional<std::uint32_t> worker_threads;
    std::optional<std::string> log_level;
    std::optional<bool> benchmark;
    std::optional<double> benchmark_warmup_seconds;
    std::optional<double> benchmark_duration_seconds;
    std::optional<std::uint64_t> max_frames;
    std::optional<std::string> benchmark_output_path;
    std::optional<std::string> export_format;
    bool show_help{false};
    bool show_version{false};
};

[[nodiscard]] Result<CliOverrides> parse_command_line(int argc, const char* const* argv);
[[nodiscard]] std::string format_command_line_help(std::string_view program_name);

} // namespace aether::core
