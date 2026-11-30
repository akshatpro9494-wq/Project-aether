#include "aether/config/config.hpp"

#include <toml++/toml.hpp>

#include <algorithm>
#include <sstream>

namespace aether::config {

namespace {

std::string lower_ascii(std::string_view sv) {
    std::string out(sv);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

template <typename T>
core::Result<void> read_opt(const toml::table* tbl,
                            std::string_view section,
                            std::string_view key,
                            T& target) {
    if (!tbl) return core::Result<void>::ok();
    const toml::node* node = tbl->get(key);
    if (!node) return core::Result<void>::ok();

    if constexpr (std::is_same_v<T, bool>) {
        if (auto v = node->as_boolean()) {
            target = v->get();
            return core::Result<void>::ok();
        }
    } else if constexpr (std::is_same_v<T, std::string>) {
        if (auto v = node->as_string()) {
            target = v->get();
            return core::Result<void>::ok();
        }
    } else if constexpr (std::is_floating_point_v<T>) {
        if (auto v = node->as_floating_point()) {
            target = static_cast<T>(v->get());
            return core::Result<void>::ok();
        }
        if (auto v = node->as_integer()) {
            target = static_cast<T>(v->get());
            return core::Result<void>::ok();
        }
    } else if constexpr (std::is_integral_v<T>) {
        if (auto v = node->as_integer()) {
            if (v->get() < 0) {
                return core::Result<void>::fail(
                    core::ErrorCode::InvalidConfig,
                    "Negative integer not allowed for [" + std::string(section) + "]." + std::string(key));
            }
            target = static_cast<T>(v->get());
            return core::Result<void>::ok();
        }
    }

    return core::Result<void>::fail(
        core::ErrorCode::InvalidConfig,
        "Type mismatch in config key [" + std::string(section) + "]." + std::string(key));
}

core::Result<EngineConfig> parse_table(const toml::table& root) {
    EngineConfig cfg;

    if (const auto* eng = root["engine"].as_table()) {
        if (auto r = read_opt(eng, "engine", "name", cfg.engine.name); !r) return r.error();
        if (auto r = read_opt(eng, "engine", "version", cfg.engine.version); !r) return r.error();
        if (auto r = read_opt(eng, "engine", "headless", cfg.engine.headless); !r) return r.error();
        if (auto r = read_opt(eng, "engine", "fixed_timestep_hz", cfg.engine.fixed_timestep_hz); !r) return r.error();
        if (auto r = read_opt(eng, "engine", "max_frame_delta_seconds", cfg.engine.max_frame_delta_seconds); !r) return r.error();
    }

    if (const auto* win = root["window"].as_table()) {
        if (auto r = read_opt(win, "window", "title", cfg.window.title); !r) return r.error();
        if (auto r = read_opt(win, "window", "width", cfg.window.width); !r) return r.error();
        if (auto r = read_opt(win, "window", "height", cfg.window.height); !r) return r.error();
        if (auto r = read_opt(win, "window", "fullscreen", cfg.window.fullscreen); !r) return r.error();
        if (auto r = read_opt(win, "window", "resizable", cfg.window.resizable); !r) return r.error();
    }

    if (const auto* rnd = root["renderer"].as_table()) {
        if (auto r = read_opt(rnd, "renderer", "backend", cfg.renderer.backend); !r) return r.error();
        if (auto r = read_opt(rnd, "renderer", "vsync", cfg.renderer.vsync); !r) return r.error();
        if (auto r = read_opt(rnd, "renderer", "frames_in_flight", cfg.renderer.frames_in_flight); !r) return r.error();
        if (auto r = read_opt(rnd, "renderer", "validation", cfg.renderer.validation); !r) return r.error();
        if (auto r = read_opt(rnd, "renderer", "preferred_gpu", cfg.renderer.preferred_gpu); !r) return r.error();
        if (auto r = read_opt(rnd, "renderer", "pipeline_cache", cfg.renderer.pipeline_cache); !r) return r.error();
    }

    if (const auto* mem = root["memory"].as_table()) {
        if (auto r = read_opt(mem, "memory", "gpu_budget_mib", cfg.memory.gpu_budget_mib); !r) return r.error();
        if (auto r = read_opt(mem, "memory", "enable_statistics", cfg.memory.enable_statistics); !r) return r.error();
        if (auto r = read_opt(mem, "memory", "frame_arena_kib", cfg.memory.frame_arena_kib); !r) return r.error();
    }

    if (const auto* jobs = root["jobs"].as_table()) {
        if (auto r = read_opt(jobs, "jobs", "worker_threads", cfg.jobs.worker_threads); !r) return r.error();
    }

    if (const auto* log = root["logging"].as_table()) {
        std::string lvl_str = "info";
        if (log->get("level")) {
            if (auto r = read_opt(log, "logging", "level", lvl_str); !r) return r.error();
            bool ok = false;
            cfg.logging.level = diagnostics::parse_log_level(lvl_str, &ok);
            if (!ok) {
                return core::Result<EngineConfig>::fail(
                    core::ErrorCode::InvalidConfig,
                    "Invalid logging.level '" + lvl_str + "'");
            }
        }
        if (auto r = read_opt(log, "logging", "console_output", cfg.logging.console_output); !r) return r.error();
        if (auto r = read_opt(log, "logging", "file_output", cfg.logging.file_output); !r) return r.error();
        if (auto r = read_opt(log, "logging", "directory", cfg.logging.directory); !r) return r.error();
        if (auto r = read_opt(log, "logging", "max_file_size_mib", cfg.logging.max_file_size_mib); !r) return r.error();
        if (auto r = read_opt(log, "logging", "max_files", cfg.logging.max_files); !r) return r.error();
    }

    if (const auto* prof = root["profiling"].as_table()) {
        if (auto r = read_opt(prof, "profiling", "enabled", cfg.profiling.enabled); !r) return r.error();
        if (auto r = read_opt(prof, "profiling", "gpu_timestamps", cfg.profiling.gpu_timestamps); !r) return r.error();
    }

    if (const auto* bench = root["benchmark"].as_table()) {
        if (auto r = read_opt(bench, "benchmark", "enabled", cfg.benchmark.enabled); !r) return r.error();
        if (auto r = read_opt(bench, "benchmark", "warmup_seconds", cfg.benchmark.warmup_seconds); !r) return r.error();
        if (auto r = read_opt(bench, "benchmark", "duration_seconds", cfg.benchmark.duration_seconds); !r) return r.error();
        if (auto r = read_opt(bench, "benchmark", "max_frames", cfg.benchmark.max_frames); !r) return r.error();
        if (auto r = read_opt(bench, "benchmark", "export_format", cfg.benchmark.export_format); !r) return r.error();
        if (auto r = read_opt(bench, "benchmark", "output_path", cfg.benchmark.output_path); !r) return r.error();
    }

    if (auto valid = validate_config(cfg); !valid) {
        return valid.error();
    }

    return core::Result<EngineConfig>::ok(std::move(cfg));
}

} // namespace

std::string EngineConfig::summarize() const {
    std::ostringstream os;
    os << window.width << "x" << window.height
       << (engine.headless ? " [headless]" : (window.fullscreen ? " [fullscreen]" : " [windowed]"))
       << ", backend=" << renderer.backend
       << ", vsync=" << (renderer.vsync ? "on" : "off")
       << ", frames_in_flight=" << renderer.frames_in_flight
       << ", validation=" << (renderer.validation ? "on" : "off")
       << ", workers=" << (jobs.worker_threads == 0 ? std::string("auto") : std::to_string(jobs.worker_threads));
    return os.str();
}

core::Result<EngineConfig> load_config_from_string(std::string_view toml_text) {
    try {
        toml::table tbl = toml::parse(toml_text);
        return parse_table(tbl);
    } catch (const toml::parse_error& err) {
        return core::Result<EngineConfig>::fail(
            core::ErrorCode::InvalidConfig,
            std::string("TOML parse error: ") + std::string(err.description()));
    }
}

core::Result<EngineConfig> load_config_from_file(const std::filesystem::path& path,
                                                 bool allow_missing) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        if (allow_missing) {
            return core::Result<EngineConfig>::ok(EngineConfig{});
        }
        return core::Result<EngineConfig>::fail(
            core::ErrorCode::FileNotFound,
            "Configuration file not found: " + path.string());
    }

    try {
        toml::table tbl = toml::parse_file(path.string());
        return parse_table(tbl);
    } catch (const toml::parse_error& err) {
        return core::Result<EngineConfig>::fail(
            core::ErrorCode::InvalidConfig,
            "TOML parse error in '" + path.string() + "': " + std::string(err.description()));
    }
}

core::Result<void> apply_cli_overrides(EngineConfig& cfg, const core::CliOverrides& cli) {
    if (cli.width) cfg.window.width = *cli.width;
    if (cli.height) cfg.window.height = *cli.height;
    if (cli.fullscreen) cfg.window.fullscreen = *cli.fullscreen;
    if (cli.headless) cfg.engine.headless = *cli.headless;
    if (cli.vsync) cfg.renderer.vsync = *cli.vsync;
    if (cli.validation) cfg.renderer.validation = *cli.validation;
    if (cli.frames_in_flight) cfg.renderer.frames_in_flight = *cli.frames_in_flight;
    if (cli.preferred_gpu) cfg.renderer.preferred_gpu = *cli.preferred_gpu;
    if (cli.worker_threads) cfg.jobs.worker_threads = *cli.worker_threads;
    if (cli.log_level) {
        bool ok = false;
        cfg.logging.level = diagnostics::parse_log_level(*cli.log_level, &ok);
        if (!ok) {
            return core::Result<void>::fail(core::ErrorCode::InvalidArgument,
                                            "Invalid --log-level '" + *cli.log_level + "'");
        }
    }
    if (cli.benchmark) cfg.benchmark.enabled = *cli.benchmark;
    if (cli.benchmark_warmup_seconds) cfg.benchmark.warmup_seconds = *cli.benchmark_warmup_seconds;
    if (cli.benchmark_duration_seconds) cfg.benchmark.duration_seconds = *cli.benchmark_duration_seconds;
    if (cli.max_frames) cfg.benchmark.max_frames = *cli.max_frames;
    if (cli.export_format) cfg.benchmark.export_format = *cli.export_format;
    if (cli.benchmark_output_path) cfg.benchmark.output_path = *cli.benchmark_output_path;

    return validate_config(cfg);
}

core::Result<void> validate_config(const EngineConfig& cfg) {
    if (cfg.window.width == 0 || cfg.window.height == 0) {
        return core::Result<void>::fail(core::ErrorCode::InvalidConfig,
                                        "window.width and window.height must be > 0");
    }
    if (lower_ascii(cfg.renderer.backend) != "vulkan") {
        return core::Result<void>::fail(core::ErrorCode::InvalidConfig,
                                        "Unsupported renderer.backend '" + cfg.renderer.backend + "' (expected 'vulkan')");
    }
    if (cfg.renderer.frames_in_flight == 0 || cfg.renderer.frames_in_flight > 4) {
        return core::Result<void>::fail(core::ErrorCode::InvalidConfig,
                                        "renderer.frames_in_flight must be in range [1, 4]");
    }
    if (cfg.engine.fixed_timestep_hz <= 0.0 || cfg.engine.max_frame_delta_seconds <= 0.0) {
        return core::Result<void>::fail(core::ErrorCode::InvalidConfig,
                                        "fixed_timestep_hz and max_frame_delta_seconds must be > 0");
    }
    if (cfg.memory.frame_arena_kib == 0) {
        return core::Result<void>::fail(core::ErrorCode::InvalidConfig,
                                        "memory.frame_arena_kib must be > 0");
    }
    if (cfg.logging.max_file_size_mib == 0 || cfg.logging.max_files == 0) {
        return core::Result<void>::fail(core::ErrorCode::InvalidConfig,
                                        "logging.max_file_size_mib and max_files must be > 0");
    }
    const std::string fmt = lower_ascii(cfg.benchmark.export_format);
    if (fmt != "json" && fmt != "csv") {
        return core::Result<void>::fail(core::ErrorCode::InvalidConfig,
                                        "benchmark.export_format must be 'json' or 'csv'");
    }
    if (cfg.benchmark.warmup_seconds < 0.0 || cfg.benchmark.duration_seconds < 0.0) {
        return core::Result<void>::fail(core::ErrorCode::InvalidConfig,
                                        "benchmark warmup_seconds and duration_seconds must be >= 0");
    }
    return core::Result<void>::ok();
}

} // namespace aether::config
