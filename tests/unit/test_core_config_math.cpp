#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "aether/config/config.hpp"
#include "aether/core/clock.hpp"
#include "aether/core/command_line.hpp"
#include "aether/core/lifecycle.hpp"
#include "aether/core/result.hpp"
#include "aether/diagnostics/logger.hpp"
#include "aether/math/math.hpp"
#include "aether/memory/frame_arena.hpp"
#include "aether/profiling/profiler.hpp"

#include <filesystem>
#include <vector>

using Catch::Matchers::WithinAbs;

TEST_CASE("Core Result<T> error propagation", "[core]") {
    auto ok = aether::core::Result<int>::ok(42);
    REQUIRE(ok.has_value());
    REQUIRE(ok.value() == 42);

    auto err = aether::core::Result<int>::fail(
        aether::core::ErrorCode::InvalidConfig, "bad value", "test");
    REQUIRE(!err.has_value());
    REQUIRE(err.error().code == aether::core::ErrorCode::InvalidConfig);
    REQUIRE(err.error().format().find("bad value") != std::string::npos);
}

TEST_CASE("Core SubsystemLifecycle initializes in order and rolls back on failure", "[core]") {
    std::vector<std::string> events;
    aether::core::SubsystemLifecycle lc;

    lc.register_subsystem(
        "A",
        [&]() {
            events.push_back("init:A");
            return aether::core::Result<void>::ok();
        },
        [&]() { events.push_back("stop:A"); });

    lc.register_subsystem(
        "B",
        [&]() {
            events.push_back("init:B");
            return aether::core::Result<void>::fail(aether::core::ErrorCode::InitializationFailed, "boom");
        },
        [&]() { events.push_back("stop:B"); });

    lc.register_subsystem(
        "C",
        [&]() {
            events.push_back("init:C");
            return aether::core::Result<void>::ok();
        },
        [&]() { events.push_back("stop:C"); });

    auto res = lc.startup_all();
    REQUIRE(!res.has_value());
    REQUIRE(lc.active_count() == 0);
    REQUIRE(events == std::vector<std::string>{"init:A", "init:B", "stop:A"});
}

TEST_CASE("Core FixedTimestepAccumulator steps deterministically", "[core][timing]") {
    aether::core::FixedTimestepAccumulator acc(1.0 / 60.0, 4);
    REQUIRE(acc.advance(1.0 / 120.0) == 0);
    REQUIRE(acc.advance(1.0 / 120.0) == 1);
    REQUIRE(acc.advance(0.1) == 4); // capped at max_substeps=4, spiral prevented
    REQUIRE(acc.accumulator() == 0.0);
}

TEST_CASE("Config TOML parsing, invalid rejection, and CLI overrides", "[config]") {
    const std::string valid_toml = R"(
[engine]
name = "AETHER"
version = "0.1.0-dev"
headless = true

[window]
width = 1920
height = 1080

[renderer]
backend = "vulkan"
vsync = false
frames_in_flight = 3
)";

    auto cfg = aether::config::load_config_from_string(valid_toml);
    REQUIRE(cfg.has_value());
    REQUIRE(cfg.value().engine.headless);
    REQUIRE(cfg.value().window.width == 1920);
    REQUIRE(cfg.value().renderer.frames_in_flight == 3);
    REQUIRE(!cfg.value().renderer.vsync);

    const char* argv[] = {"aether", "--width", "2560", "--height", "1440", "--frames-in-flight", "2"};
    auto cli = aether::core::parse_command_line(7, argv);
    REQUIRE(cli.has_value());
    REQUIRE(aether::config::apply_cli_overrides(cfg.value(), cli.value()).has_value());
    REQUIRE(cfg.value().window.width == 2560);
    REQUIRE(cfg.value().renderer.frames_in_flight == 2);

    // Invalid frames_in_flight rejected
    const std::string bad_toml = R"(
[renderer]
frames_in_flight = 9
)";
    REQUIRE(!aether::config::load_config_from_string(bad_toml).has_value());

    // Invalid TOML syntax rejected
    REQUIRE(!aether::config::load_config_from_string("[window\nwidth = 'oops'").has_value());
}

TEST_CASE("Memory FrameArena alignment, reset, and overflow handling", "[memory]") {
    aether::memory::FrameArena arena(256);
    void* p1 = arena.allocate(13, 16);
    void* p2 = arena.allocate(32, 64);
    REQUIRE((reinterpret_cast<std::uintptr_t>(p1) % 16) == 0);
    REQUIRE((reinterpret_cast<std::uintptr_t>(p2) % 64) == 0);
    REQUIRE(arena.stats().overflow_heap_allocations == 0);

    // Overflow triggers fallback without corruption, cleared on reset()
    void* big = arena.allocate(1024, 32);
    REQUIRE((reinterpret_cast<std::uintptr_t>(big) % 32) == 0);
    REQUIRE(arena.stats().overflow_heap_allocations == 1);

    arena.reset();
    REQUIRE(arena.stats().used_bytes == 0);
    REQUIRE(arena.stats().overflow_heap_allocations == 0);
}

TEST_CASE("Math Reverse-Z perspective & orthographic projections and transforms", "[math]") {
    using namespace aether::math;

    const float near_p = 0.5f;
    const float far_p = 100.0f;
    const Mat4 proj = perspective_reverse_z(radians(60.0f), 16.0f / 9.0f, near_p, far_p);

    // Near plane maps to NDC z = 1.0, far plane maps to NDC z = 0.0
    const Vec4 near_clip = proj * Vec4(0.0f, 0.0f, -near_p, 1.0f);
    const Vec4 far_clip = proj * Vec4(0.0f, 0.0f, -far_p, 1.0f);
    REQUIRE_THAT(near_clip.z / near_clip.w, WithinAbs(1.0f, 1e-5f));
    REQUIRE_THAT(far_clip.z / far_clip.w, WithinAbs(0.0f, 1e-5f));

    // Vulkan Y-down: +Y in view space maps to negative NDC Y (top of screen)
    const Vec4 top_clip = proj * Vec4(0.0f, 1.0f, -2.0f, 1.0f);
    REQUIRE((top_clip.y / top_clip.w) < 0.0f);

    // Infinite reverse-Z
    const Mat4 inf_proj = perspective_infinite_reverse_z(radians(60.0f), 1.0f, near_p);
    const Vec4 inf_near = inf_proj * Vec4(0.0f, 0.0f, -near_p, 1.0f);
    const Vec4 inf_far = inf_proj * Vec4(0.0f, 0.0f, -100000.0f, 1.0f);
    REQUIRE_THAT(inf_near.z / inf_near.w, WithinAbs(1.0f, 1e-5f));
    REQUIRE_THAT(inf_far.z / inf_far.w, WithinAbs(0.0f, 1e-4f));

    // Orthographic reverse-Z
    const Mat4 ortho = orthographic_reverse_z(-10.0f, 10.0f, -5.0f, 5.0f, 1.0f, 51.0f);
    const Vec4 o_near = ortho * Vec4(0.0f, 5.0f, -1.0f, 1.0f);
    const Vec4 o_far = ortho * Vec4(0.0f, -5.0f, -51.0f, 1.0f);
    REQUIRE_THAT(o_near.z / o_near.w, WithinAbs(1.0f, 1e-5f));
    REQUIRE_THAT(o_near.y / o_near.w, WithinAbs(-1.0f, 1e-5f)); // +Y -> -1 top
    REQUIRE_THAT(o_far.z / o_far.w, WithinAbs(0.0f, 1e-5f));
    REQUIRE_THAT(o_far.y / o_far.w, WithinAbs(1.0f, 1e-5f));   // -Y -> +1 bottom

    // Transform composition T * R * S
    Transform tf;
    tf.position = {3.0f, 4.0f, -5.0f};
    tf.scale = {2.0f, 2.0f, 2.0f};
    const Vec4 world_pt = tf.to_matrix() * Vec4(1.0f, 0.0f, 0.0f, 1.0f);
    REQUIRE_THAT(world_pt.x, WithinAbs(5.0f, 1e-5f));
    REQUIRE_THAT(world_pt.y, WithinAbs(4.0f, 1e-5f));
    REQUIRE_THAT(world_pt.z, WithinAbs(-5.0f, 1e-5f));
}

TEST_CASE("Diagnostics Logger rotation and filtering", "[diagnostics]") {
    const auto tmp_dir = std::filesystem::temp_directory_path() / "aether_log_test";
    std::error_code ec;
    std::filesystem::remove_all(tmp_dir, ec);

    {
        aether::diagnostics::Logger logger;
        logger.configure(aether::diagnostics::LoggerConfig{
            .level = aether::diagnostics::LogLevel::Warn,
            .console_output = false,
            .file_output = true,
            .directory = tmp_dir,
            .file_prefix = "unit",
            .max_file_size_bytes = 1024,
            .max_files = 2,
        });

        AETHER_LOG(&logger, aether::diagnostics::LogLevel::Info, "Test", "filtered out");
        REQUIRE(logger.total_messages() == 0);

        for (int i = 0; i < 40; ++i) {
            AETHER_LOG(&logger, aether::diagnostics::LogLevel::Warn, "Test",
                       "warning message payload to force log file rotation index=" + std::to_string(i));
        }
        logger.flush();
        REQUIRE(logger.total_messages() == 40);
        REQUIRE(std::filesystem::exists(tmp_dir / "unit.log"));
        REQUIRE(std::filesystem::exists(tmp_dir / "unit.2.log"));
    }

    std::filesystem::remove_all(tmp_dir, ec);
}

TEST_CASE("Profiler percentile math and JSON/CSV export", "[profiling]") {
    aether::profiling::FrameProfiler profiler(true);
    for (int i = 1; i <= 100; ++i) {
        profiler.begin_frame(static_cast<double>(i) * 0.01);
        profiler.add_stage_ms(aether::profiling::CpuStage::Update, 0.5);
        profiler.end_frame();
    }
    const auto sum = profiler.compute_summary(false);
    REQUIRE(sum.sample_count == 100);
    REQUIRE(sum.median_frame_ms > 0.0);
    REQUIRE(sum.p99_frame_ms >= sum.p95_frame_ms);
    REQUIRE(sum.max_frame_ms >= sum.p99_frame_ms);

    aether::profiling::BenchmarkMetadata meta;
    meta.engine_version = "0.1.0-dev";
    meta.gpu_name = "TestDevice";
    const std::string json = profiler.export_json(meta, false);
    REQUIRE(json.find("\"p99_frame_ms\"") != std::string::npos);
    const std::string csv = profiler.export_csv(meta);
    REQUIRE(csv.find("frame_index,cpu_frame_ms") != std::string::npos);
}
