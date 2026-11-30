#pragma once

#include "aether/core/command_line.hpp"
#include "aether/core/result.hpp"
#include "aether/diagnostics/logger.hpp"

#include <cstdint>
#include <filesystem>
#include <string>

namespace aether::config {

struct EngineSection {
    std::string name{"AETHER"};
    std::string version{"0.1.0-dev"};
    bool headless{false};
    double fixed_timestep_hz{60.0};
    double max_frame_delta_seconds{0.1};
};

struct WindowSection {
    std::string title{"AETHER Sandbox"};
    std::uint32_t width{1280};
    std::uint32_t height{720};
    bool fullscreen{false};
    bool resizable{true};
};

struct RendererSection {
    std::string backend{"vulkan"};
    bool vsync{true};
    std::uint32_t frames_in_flight{2};
    bool validation{true};
    std::string preferred_gpu{"auto"};
    bool pipeline_cache{true};
};

struct MemorySection {
    std::uint64_t gpu_budget_mib{0}; // 0 = automatic driver budget / query
    bool enable_statistics{true};
    std::uint64_t frame_arena_kib{512};
};

struct JobsSection {
    std::uint32_t worker_threads{0}; // 0 = auto (logical_cores - 1, minimum 1)
};

struct LoggingSection {
    diagnostics::LogLevel level{diagnostics::LogLevel::Info};
    bool console_output{true};
    bool file_output{true};
    std::string directory{"logs"};
    std::uint64_t max_file_size_mib{16};
    std::uint32_t max_files{3};
};

struct ProfilingSection {
    bool enabled{true};
    bool gpu_timestamps{true};
};

struct BenchmarkSection {
    bool enabled{false};
    double warmup_seconds{2.0};
    double duration_seconds{5.0};
    std::uint64_t max_frames{0}; // 0 = bounded by duration or manual exit
    std::string export_format{"json"};
    std::string output_path{"benchmark_results/sandbox_benchmark.json"};
};

struct EngineConfig {
    EngineSection engine;
    WindowSection window;
    RendererSection renderer;
    MemorySection memory;
    JobsSection jobs;
    LoggingSection logging;
    ProfilingSection profiling;
    BenchmarkSection benchmark;

    [[nodiscard]] std::string summarize() const;
};

[[nodiscard]] core::Result<EngineConfig> load_config_from_string(std::string_view toml_text);
[[nodiscard]] core::Result<EngineConfig> load_config_from_file(const std::filesystem::path& path,
                                                               bool allow_missing = false);
[[nodiscard]] core::Result<void> apply_cli_overrides(EngineConfig& cfg,
                                                     const core::CliOverrides& cli);
[[nodiscard]] core::Result<void> validate_config(const EngineConfig& cfg);

} // namespace aether::config
