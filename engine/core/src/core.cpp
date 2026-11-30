#include "aether/core/command_line.hpp"
#include "aether/core/lifecycle.hpp"
#include "aether/core/version.hpp"

#include <charconv>
#include <sstream>

namespace aether::core {

namespace {

template <typename T>
Result<T> parse_number(std::string_view sv, std::string_view flag) {
    T value{};
    const char* begin = sv.data();
    const char* end = sv.data() + sv.size();
    auto [ptr, ec] = std::from_chars(begin, end, value);
    if (ec != std::errc{} || ptr != end) {
        return Result<T>::fail(ErrorCode::InvalidArgument,
                               "Invalid numeric value '" + std::string(sv) + "' for " + std::string(flag));
    }
    return Result<T>::ok(value);
}

Result<double> parse_double(std::string_view sv, std::string_view flag) {
    try {
        std::size_t idx = 0;
        const std::string s(sv);
        const double val = std::stod(s, &idx);
        if (idx != s.size()) {
            return Result<double>::fail(ErrorCode::InvalidArgument,
                                        "Invalid floating value '" + s + "' for " + std::string(flag));
        }
        return Result<double>::ok(val);
    } catch (...) {
        return Result<double>::fail(ErrorCode::InvalidArgument,
                                    "Invalid floating value '" + std::string(sv) + "' for " + std::string(flag));
    }
}

} // namespace

Result<CliOverrides> parse_command_line(int argc, const char* const* argv) {
    CliOverrides out;
    auto require_value = [&](int& i, std::string_view flag) -> Result<std::string_view> {
        if (i + 1 >= argc) {
            return Result<std::string_view>::fail(ErrorCode::InvalidArgument,
                                                  "Missing value after argument " + std::string(flag));
        }
        return Result<std::string_view>::ok(argv[++i]);
    };

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            out.show_help = true;
        } else if (arg == "-v" || arg == "--version") {
            out.show_version = true;
        } else if (arg == "--config") {
            auto val = require_value(i, arg);
            if (!val) return val.error();
            out.config_path = std::string(val.value());
        } else if (arg == "--width") {
            auto val = require_value(i, arg);
            if (!val) return val.error();
            auto n = parse_number<std::uint32_t>(val.value(), arg);
            if (!n) return n.error();
            out.width = n.value();
        } else if (arg == "--height") {
            auto val = require_value(i, arg);
            if (!val) return val.error();
            auto n = parse_number<std::uint32_t>(val.value(), arg);
            if (!n) return n.error();
            out.height = n.value();
        } else if (arg == "--fullscreen") {
            out.fullscreen = true;
        } else if (arg == "--windowed") {
            out.fullscreen = false;
        } else if (arg == "--headless") {
            out.headless = true;
        } else if (arg == "--vsync") {
            out.vsync = true;
        } else if (arg == "--no-vsync") {
            out.vsync = false;
        } else if (arg == "--validation") {
            out.validation = true;
        } else if (arg == "--no-validation") {
            out.validation = false;
        } else if (arg == "--frames-in-flight") {
            auto val = require_value(i, arg);
            if (!val) return val.error();
            auto n = parse_number<std::uint32_t>(val.value(), arg);
            if (!n) return n.error();
            out.frames_in_flight = n.value();
        } else if (arg == "--gpu") {
            auto val = require_value(i, arg);
            if (!val) return val.error();
            out.preferred_gpu = std::string(val.value());
        } else if (arg == "--workers") {
            auto val = require_value(i, arg);
            if (!val) return val.error();
            auto n = parse_number<std::uint32_t>(val.value(), arg);
            if (!n) return n.error();
            out.worker_threads = n.value();
        } else if (arg == "--log-level") {
            auto val = require_value(i, arg);
            if (!val) return val.error();
            out.log_level = std::string(val.value());
        } else if (arg == "--benchmark") {
            out.benchmark = true;
        } else if (arg == "--warmup") {
            auto val = require_value(i, arg);
            if (!val) return val.error();
            auto d = parse_double(val.value(), arg);
            if (!d) return d.error();
            out.benchmark_warmup_seconds = d.value();
        } else if (arg == "--duration") {
            auto val = require_value(i, arg);
            if (!val) return val.error();
            auto d = parse_double(val.value(), arg);
            if (!d) return d.error();
            out.benchmark_duration_seconds = d.value();
        } else if (arg == "--frames") {
            auto val = require_value(i, arg);
            if (!val) return val.error();
            auto n = parse_number<std::uint64_t>(val.value(), arg);
            if (!n) return n.error();
            out.max_frames = n.value();
        } else if (arg == "--export-format") {
            auto val = require_value(i, arg);
            if (!val) return val.error();
            out.export_format = std::string(val.value());
        } else if (arg == "--benchmark-out") {
            auto val = require_value(i, arg);
            if (!val) return val.error();
            out.benchmark_output_path = std::string(val.value());
        } else {
            return Result<CliOverrides>::fail(ErrorCode::InvalidArgument,
                                              "Unknown command-line argument: " + std::string(arg));
        }
    }

    return Result<CliOverrides>::ok(std::move(out));
}

std::string format_command_line_help(std::string_view program_name) {
    std::ostringstream os;
    os << kEngineName << " " << kEngineVersionString << " Command-Line Options\n"
       << "Usage: " << program_name << " [options]\n\n"
       << "  -h, --help                Show this help message\n"
       << "  -v, --version             Print engine version\n"
       << "  --config <path>           Path to TOML configuration (default: config/aether.toml)\n"
       << "  --width <px>              Window width in logical pixels\n"
       << "  --height <px>             Window height in logical pixels\n"
       << "  --fullscreen / --windowed Start in fullscreen or windowed mode\n"
       << "  --headless                Run without creating a display window\n"
       << "  --vsync / --no-vsync      Enable or disable VSync\n"
       << "  --validation / --no-validation  Toggle Vulkan validation layers\n"
       << "  --frames-in-flight <n>    Set swapchain frames in flight (1..4)\n"
       << "  --gpu <auto|index|name>   Select Vulkan physical device\n"
       << "  --workers <n>             PULSE worker count (0 = auto)\n"
       << "  --log-level <lvl>         trace|debug|info|warn|error|critical\n"
       << "  --benchmark               Enable benchmark mode\n"
       << "  --warmup <sec>            Benchmark warmup duration in seconds\n"
       << "  --duration <sec>          Benchmark measurement duration in seconds\n"
       << "  --frames <n>              Exit automatically after N frames\n"
       << "  --export-format <fmt>     Benchmark export format: json|csv\n"
       << "  --benchmark-out <path>    Output path for benchmark statistics\n";
    return os.str();
}

void SubsystemLifecycle::register_subsystem(std::string name,
                                              std::function<Result<void>()> startup,
                                              std::function<void()> shutdown) {
    entries_.push_back(Entry{std::move(name), std::move(startup), std::move(shutdown)});
}

Result<void> SubsystemLifecycle::startup_all() {
    started_count_ = 0;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        auto res = entries_[i].startup ? entries_[i].startup() : Result<void>::ok();
        if (!res) {
            const Error err = res.error();
            shutdown_all();
            return Result<void>::fail(err.code,
                                      "Subsystem '" + entries_[i].name + "' failed startup: " + err.message,
                                      err.context);
        }
        ++started_count_;
    }
    return Result<void>::ok();
}

void SubsystemLifecycle::shutdown_all() noexcept {
    while (started_count_ > 0) {
        --started_count_;
        if (entries_[started_count_].shutdown) {
            entries_[started_count_].shutdown();
        }
    }
}

ExitStatus ApplicationRunner::run(IApplication& app, const LoopConfig& config) {
    auto init_res = app.on_initialize();
    if (!init_res) {
        app.on_shutdown();
        return ExitStatus{1, init_res.error().format()};
    }

    const double fixed_dt = config.fixed_timestep_hz > 0.0 ? (1.0 / config.fixed_timestep_hz) : (1.0 / 60.0);
    FixedTimestepAccumulator accumulator(fixed_dt);
    FrameClock clock(config.max_frame_delta_seconds);

    ExitStatus status{0, "Normal shutdown"};
    while (true) {
        const FrameTiming timing = clock.tick();
        if (config.max_frames > 0 && timing.frame_index >= config.max_frames) {
            break;
        }

        const std::uint32_t fixed_steps = accumulator.advance(timing.clamped_delta_seconds);
        for (std::uint32_t s = 0; s < fixed_steps; ++s) {
            app.on_fixed_update(fixed_dt);
        }

        auto upd = app.on_update(timing);
        if (!upd) {
            status = ExitStatus{1, upd.error().format()};
            break;
        }
        if (!upd.value()) {
            break;
        }

        auto rnd = app.on_render(timing);
        if (!rnd) {
            status = ExitStatus{1, rnd.error().format()};
            break;
        }
    }

    app.on_shutdown();
    return status;
}

} // namespace aether::core
