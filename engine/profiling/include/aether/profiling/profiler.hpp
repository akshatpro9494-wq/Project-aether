#pragma once

#include "aether/core/result.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace aether::profiling {

enum class CpuStage : std::uint8_t {
    FrameTotal = 0,
    Update,
    RenderPrep,
    GraphCompile,
    CommandRecord,
    Submit,
    Present,
    JobWait,
    Count
};

[[nodiscard]] constexpr std::string_view to_string(CpuStage stage) noexcept {
    switch (stage) {
        case CpuStage::FrameTotal: return "frame_total";
        case CpuStage::Update: return "update";
        case CpuStage::RenderPrep: return "render_prep";
        case CpuStage::GraphCompile: return "graph_compile";
        case CpuStage::CommandRecord: return "command_record";
        case CpuStage::Submit: return "submit";
        case CpuStage::Present: return "present";
        case CpuStage::JobWait: return "job_wait";
        case CpuStage::Count: return "count";
    }
    return "unknown";
}

struct GpuPassTiming {
    std::string name;
    double duration_ms{0.0};
};

struct FrameSample {
    double cpu_frame_ms{0.0};
    double cpu_active_ms{0.0};
    double gpu_frame_ms{0.0};
    double stage_ms[static_cast<std::size_t>(CpuStage::Count)]{};
    std::vector<GpuPassTiming> gpu_passes;
};

struct BenchmarkMetadata {
    std::string engine_version;
    std::string os_name;
    std::string cpu_name;
    std::uint32_t logical_threads{0};
    std::uint64_t total_ram_mib{0};
    std::string gpu_name;
    std::string gpu_driver;
    std::string vulkan_api_version;
    bool is_software_rasterizer{false};
    std::uint32_t width{0};
    std::uint32_t height{0};
    bool vsync{true};
    std::uint32_t frames_in_flight{2};
    std::uint32_t worker_threads{0};
};

struct FrameStatsSummary {
    std::size_t sample_count{0};
    double total_duration_seconds{0.0};
    double average_fps{0.0};
    double average_cpu_frame_ms{0.0};
    double average_cpu_active_ms{0.0};
    double average_gpu_frame_ms{0.0};
    double median_frame_ms{0.0};
    double p95_frame_ms{0.0};
    double p99_frame_ms{0.0};
    double p99_9_frame_ms{0.0};
    double max_frame_ms{0.0};
    double one_percent_low_fps{0.0};
    double point_one_percent_low_fps{0.0};
    double avg_stage_ms[static_cast<std::size_t>(CpuStage::Count)]{};
    std::string bottleneck_classification{"InsufficientData"};
};

class ScopedCpuStage {
public:
    ScopedCpuStage(double& out_ms, bool enabled) noexcept
        : out_ms_(out_ms), enabled_(enabled) {
        if (enabled_) {
            start_ = std::chrono::steady_clock::now();
        }
    }

    ~ScopedCpuStage() {
        if (enabled_) {
            const auto end = std::chrono::steady_clock::now();
            out_ms_ += std::chrono::duration<double, std::milli>(end - start_).count();
        }
    }

    ScopedCpuStage(const ScopedCpuStage&) = delete;
    ScopedCpuStage& operator=(const ScopedCpuStage&) = delete;

private:
    double& out_ms_;
    bool enabled_;
    std::chrono::steady_clock::time_point start_;
};

class FrameProfiler {
public:
    explicit FrameProfiler(bool enabled = true, std::size_t max_retained_samples = 20000);

    void set_enabled(bool enabled) noexcept { enabled_ = enabled; }
    [[nodiscard]] bool enabled() const noexcept { return enabled_; }

    void set_warmup_seconds(double seconds) noexcept { warmup_seconds_ = seconds > 0.0 ? seconds : 0.0; }
    void reset();

    void begin_frame(double elapsed_seconds);
    void add_stage_ms(CpuStage stage, double ms) noexcept;
    void set_gpu_timings(double total_gpu_ms, std::vector<GpuPassTiming> passes);
    void end_frame();

    [[nodiscard]] double* stage_slot(CpuStage stage) noexcept {
        return &current_.stage_ms[static_cast<std::size_t>(stage)];
    }

    [[nodiscard]] const FrameSample& last_sample() const noexcept { return last_sample_; }
    [[nodiscard]] std::size_t recorded_samples() const noexcept { return samples_.size(); }

    [[nodiscard]] FrameStatsSummary compute_summary(bool vsync_enabled = false) const;

    [[nodiscard]] std::string export_json(const BenchmarkMetadata& meta, bool vsync_enabled) const;
    [[nodiscard]] std::string export_csv(const BenchmarkMetadata& meta) const;
    [[nodiscard]] core::Result<void> write_export(const std::filesystem::path& path,
                                                  std::string_view format,
                                                  const BenchmarkMetadata& meta,
                                                  bool vsync_enabled) const;

private:
    bool enabled_{true};
    bool in_warmup_{false};
    double warmup_seconds_{0.0};
    double warmup_start_elapsed_{-1.0};
    std::size_t max_retained_samples_{20000};
    std::chrono::steady_clock::time_point frame_start_{};
    FrameSample current_{};
    FrameSample last_sample_{};
    std::vector<FrameSample> samples_;
};

} // namespace aether::profiling
