#include "aether/profiling/profiler.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <numeric>
#include <sstream>

namespace aether::profiling {

namespace {

double percentile_sorted(const std::vector<double>& sorted, double p) noexcept {
    if (sorted.empty()) return 0.0;
    if (sorted.size() == 1) return sorted.front();
    const double rank = p * static_cast<double>(sorted.size() - 1);
    const std::size_t lo = static_cast<std::size_t>(std::floor(rank));
    const std::size_t hi = static_cast<std::size_t>(std::ceil(rank));
    const double frac = rank - static_cast<double>(lo);
    return sorted[lo] * (1.0 - frac) + sorted[hi] * frac;
}

double tail_low_fps(const std::vector<double>& sorted_asc, double worst_fraction) noexcept {
    if (sorted_asc.empty()) return 0.0;
    const std::size_t tail_count = std::max<std::size_t>(
        1, static_cast<std::size_t>(std::ceil(static_cast<double>(sorted_asc.size()) * worst_fraction)));
    const std::size_t start_idx = sorted_asc.size() - tail_count;
    double sum_ms = 0.0;
    for (std::size_t i = start_idx; i < sorted_asc.size(); ++i) {
        sum_ms += sorted_asc[i];
    }
    const double avg_tail_ms = sum_ms / static_cast<double>(tail_count);
    return avg_tail_ms > 0.0 ? (1000.0 / avg_tail_ms) : 0.0;
}

std::string json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out += c; break;
        }
    }
    return out;
}

} // namespace

FrameProfiler::FrameProfiler(bool enabled, std::size_t max_retained_samples)
    : enabled_(enabled),
      max_retained_samples_(max_retained_samples > 0 ? max_retained_samples : 1000) {
    samples_.reserve(std::min<std::size_t>(max_retained_samples_, 4096));
}

void FrameProfiler::reset() {
    samples_.clear();
    warmup_start_elapsed_ = -1.0;
    in_warmup_ = false;
    current_ = FrameSample{};
    last_sample_ = FrameSample{};
}

void FrameProfiler::begin_frame(double elapsed_seconds) {
    if (!enabled_) return;
    if (warmup_start_elapsed_ < 0.0) {
        warmup_start_elapsed_ = elapsed_seconds;
    }
    in_warmup_ = (elapsed_seconds - warmup_start_elapsed_) < warmup_seconds_;
    current_ = FrameSample{};
    frame_start_ = std::chrono::steady_clock::now();
}

void FrameProfiler::add_stage_ms(CpuStage stage, double ms) noexcept {
    if (!enabled_) return;
    current_.stage_ms[static_cast<std::size_t>(stage)] += ms;
}

void FrameProfiler::set_gpu_timings(double total_gpu_ms, std::vector<GpuPassTiming> passes) {
    if (!enabled_) return;
    current_.gpu_frame_ms = total_gpu_ms;
    current_.gpu_passes = std::move(passes);
}

void FrameProfiler::end_frame() {
    if (!enabled_) return;
    const auto now = std::chrono::steady_clock::now();
    const double total_ms = std::chrono::duration<double, std::milli>(now - frame_start_).count();
    current_.cpu_frame_ms = total_ms;
    current_.stage_ms[static_cast<std::size_t>(CpuStage::FrameTotal)] = total_ms;

    const double active_ms =
        current_.stage_ms[static_cast<std::size_t>(CpuStage::Update)] +
        current_.stage_ms[static_cast<std::size_t>(CpuStage::RenderPrep)] +
        current_.stage_ms[static_cast<std::size_t>(CpuStage::GraphCompile)] +
        current_.stage_ms[static_cast<std::size_t>(CpuStage::CommandRecord)] +
        current_.stage_ms[static_cast<std::size_t>(CpuStage::Submit)];
    current_.cpu_active_ms = active_ms;

    last_sample_ = current_;
    if (!in_warmup_ && samples_.size() < max_retained_samples_) {
        samples_.push_back(current_);
    }
}

FrameStatsSummary FrameProfiler::compute_summary(bool vsync_enabled) const {
    FrameStatsSummary sum;
    if (samples_.empty()) {
        return sum;
    }

    sum.sample_count = samples_.size();
    std::vector<double> sorted_ms;
    sorted_ms.reserve(samples_.size());

    double total_cpu_ms = 0.0;
    double total_active_ms = 0.0;
    double total_gpu_ms = 0.0;
    std::size_t gpu_samples = 0;

    for (const auto& s : samples_) {
        sorted_ms.push_back(s.cpu_frame_ms);
        total_cpu_ms += s.cpu_frame_ms;
        total_active_ms += s.cpu_active_ms;
        if (s.gpu_frame_ms > 0.0) {
            total_gpu_ms += s.gpu_frame_ms;
            ++gpu_samples;
        }
        for (std::size_t i = 0; i < static_cast<std::size_t>(CpuStage::Count); ++i) {
            sum.avg_stage_ms[i] += s.stage_ms[i];
        }
    }

    const double n = static_cast<double>(samples_.size());
    for (std::size_t i = 0; i < static_cast<std::size_t>(CpuStage::Count); ++i) {
        sum.avg_stage_ms[i] /= n;
    }

    std::sort(sorted_ms.begin(), sorted_ms.end());
    sum.total_duration_seconds = total_cpu_ms / 1000.0;
    sum.average_cpu_frame_ms = total_cpu_ms / n;
    sum.average_cpu_active_ms = total_active_ms / n;
    sum.average_gpu_frame_ms = gpu_samples > 0 ? (total_gpu_ms / static_cast<double>(gpu_samples)) : 0.0;
    sum.average_fps = sum.average_cpu_frame_ms > 0.0 ? (1000.0 / sum.average_cpu_frame_ms) : 0.0;
    sum.median_frame_ms = percentile_sorted(sorted_ms, 0.50);
    sum.p95_frame_ms = percentile_sorted(sorted_ms, 0.95);
    sum.p99_frame_ms = percentile_sorted(sorted_ms, 0.99);
    sum.p99_9_frame_ms = percentile_sorted(sorted_ms, 0.999);
    sum.max_frame_ms = sorted_ms.back();
    sum.one_percent_low_fps = tail_low_fps(sorted_ms, 0.01);
    sum.point_one_percent_low_fps = tail_low_fps(sorted_ms, 0.001);

    const double present_wait = sum.avg_stage_ms[static_cast<std::size_t>(CpuStage::Present)];
    if (vsync_enabled && present_wait > sum.average_cpu_active_ms && present_wait > sum.average_gpu_frame_ms) {
        sum.bottleneck_classification = "Presentation/VSync-limited";
    } else if (sum.average_gpu_frame_ms > 0.0 && sum.average_gpu_frame_ms > sum.average_cpu_active_ms * 1.15) {
        sum.bottleneck_classification = "GPU-limited";
    } else if (sum.average_cpu_active_ms > sum.average_gpu_frame_ms * 1.15) {
        sum.bottleneck_classification = "CPU-limited";
    } else {
        sum.bottleneck_classification = "Balanced/Mixed";
    }

    return sum;
}

std::string FrameProfiler::export_json(const BenchmarkMetadata& meta, bool vsync_enabled) const {
    const FrameStatsSummary s = compute_summary(vsync_enabled);
    std::ostringstream os;
    os << std::fixed << std::setprecision(4);
    os << "{\n"
       << "  \"metadata\": {\n"
       << "    \"engine_version\": \"" << json_escape(meta.engine_version) << "\",\n"
       << "    \"os_name\": \"" << json_escape(meta.os_name) << "\",\n"
       << "    \"cpu_name\": \"" << json_escape(meta.cpu_name) << "\",\n"
       << "    \"logical_threads\": " << meta.logical_threads << ",\n"
       << "    \"total_ram_mib\": " << meta.total_ram_mib << ",\n"
       << "    \"gpu_name\": \"" << json_escape(meta.gpu_name) << "\",\n"
       << "    \"gpu_driver\": \"" << json_escape(meta.gpu_driver) << "\",\n"
       << "    \"vulkan_api_version\": \"" << json_escape(meta.vulkan_api_version) << "\",\n"
       << "    \"is_software_rasterizer\": " << (meta.is_software_rasterizer ? "true" : "false") << ",\n"
       << "    \"resolution\": \"" << meta.width << "x" << meta.height << "\",\n"
       << "    \"vsync\": " << (meta.vsync ? "true" : "false") << ",\n"
       << "    \"frames_in_flight\": " << meta.frames_in_flight << ",\n"
       << "    \"worker_threads\": " << meta.worker_threads << "\n"
       << "  },\n"
       << "  \"summary\": {\n"
       << "    \"sample_count\": " << s.sample_count << ",\n"
       << "    \"total_duration_seconds\": " << s.total_duration_seconds << ",\n"
       << "    \"average_fps\": " << s.average_fps << ",\n"
       << "    \"average_cpu_frame_ms\": " << s.average_cpu_frame_ms << ",\n"
       << "    \"average_cpu_active_ms\": " << s.average_cpu_active_ms << ",\n"
       << "    \"average_gpu_frame_ms\": " << s.average_gpu_frame_ms << ",\n"
       << "    \"median_frame_ms\": " << s.median_frame_ms << ",\n"
       << "    \"p95_frame_ms\": " << s.p95_frame_ms << ",\n"
       << "    \"p99_frame_ms\": " << s.p99_frame_ms << ",\n"
       << "    \"p99_9_frame_ms\": " << s.p99_9_frame_ms << ",\n"
       << "    \"max_frame_ms\": " << s.max_frame_ms << ",\n"
       << "    \"one_percent_low_fps\": " << s.one_percent_low_fps << ",\n"
       << "    \"point_one_percent_low_fps\": " << s.point_one_percent_low_fps << ",\n"
       << "    \"bottleneck_classification\": \"" << json_escape(s.bottleneck_classification) << "\",\n"
       << "    \"cpu_stages_avg_ms\": {\n";
    for (std::size_t i = 0; i < static_cast<std::size_t>(CpuStage::Count); ++i) {
        const auto stage = static_cast<CpuStage>(i);
        os << "      \"" << to_string(stage) << "\": " << s.avg_stage_ms[i]
           << (i + 1 < static_cast<std::size_t>(CpuStage::Count) ? "," : "") << "\n";
    }
    os << "    }\n"
       << "  }\n"
       << "}\n";
    return os.str();
}

std::string FrameProfiler::export_csv(const BenchmarkMetadata& meta) const {
    std::ostringstream os;
    os << std::fixed << std::setprecision(4);
    os << "# engine_version=" << meta.engine_version
       << ",gpu=" << meta.gpu_name
       << ",software_rasterizer=" << (meta.is_software_rasterizer ? "true" : "false")
       << ",resolution=" << meta.width << "x" << meta.height << "\n";
    os << "frame_index,cpu_frame_ms,cpu_active_ms,gpu_frame_ms,update_ms,render_prep_ms,graph_compile_ms,command_record_ms,submit_ms,present_ms\n";
    for (std::size_t i = 0; i < samples_.size(); ++i) {
        const auto& s = samples_[i];
        os << i << ","
           << s.cpu_frame_ms << ","
           << s.cpu_active_ms << ","
           << s.gpu_frame_ms << ","
           << s.stage_ms[static_cast<std::size_t>(CpuStage::Update)] << ","
           << s.stage_ms[static_cast<std::size_t>(CpuStage::RenderPrep)] << ","
           << s.stage_ms[static_cast<std::size_t>(CpuStage::GraphCompile)] << ","
           << s.stage_ms[static_cast<std::size_t>(CpuStage::CommandRecord)] << ","
           << s.stage_ms[static_cast<std::size_t>(CpuStage::Submit)] << ","
           << s.stage_ms[static_cast<std::size_t>(CpuStage::Present)] << "\n";
    }
    return os.str();
}

core::Result<void> FrameProfiler::write_export(const std::filesystem::path& path,
                                               std::string_view format,
                                               const BenchmarkMetadata& meta,
                                               bool vsync_enabled) const {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            return core::Result<void>::fail(core::ErrorCode::IoError,
                                            "Failed to create benchmark output directory: " + ec.message());
        }
    }

    std::ofstream out(path, std::ios::out | std::ios::trunc);
    if (!out.is_open()) {
        return core::Result<void>::fail(core::ErrorCode::IoError,
                                        "Failed to open benchmark output file: " + path.string());
    }

    const std::string data = (format == "csv")
        ? export_csv(meta)
        : export_json(meta, vsync_enabled);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.flush();
    if (!out.good()) {
        return core::Result<void>::fail(core::ErrorCode::IoError,
                                        "Failed writing benchmark output file: " + path.string());
    }
    return core::Result<void>::ok();
}

} // namespace aether::profiling
