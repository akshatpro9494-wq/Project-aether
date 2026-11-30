#include "aether/config/config.hpp"
#include "aether/core/command_line.hpp"
#include "aether/core/lifecycle.hpp"
#include "aether/core/version.hpp"
#include "aether/diagnostics/capability_report.hpp"
#include "aether/diagnostics/logger.hpp"
#include "aether/ecs/components.hpp"
#include "aether/ecs/registry.hpp"
#include "aether/jobs/scheduler.hpp"
#include "aether/math/math.hpp"
#include "aether/memory/frame_arena.hpp"
#include "aether/platform/platform.hpp"
#include "aether/profiling/profiler.hpp"
#include "aether/renderer/sandbox_renderer.hpp"
#include "aether/rhi/vulkan/vulkan_context.hpp"
#include "aether/rhi/vulkan/vulkan_resource_manager.hpp"
#include "aether/rhi/vulkan/vulkan_swapchain.hpp"

#include <cmath>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace {

class SandboxApplication final : public aether::core::IApplication {
public:
    explicit SandboxApplication(aether::config::EngineConfig config)
        : config_(std::move(config)) {}

    aether::core::Result<void> on_initialize() override {
        using namespace aether;

        logger_.configure(diagnostics::LoggerConfig{
            .level = config_.logging.level,
            .console_output = config_.logging.console_output,
            .file_output = config_.logging.file_output,
            .directory = config_.logging.directory,
            .file_prefix = "aether_sandbox",
            .max_file_size_bytes = config_.logging.max_file_size_mib * 1024ULL * 1024ULL,
            .max_files = config_.logging.max_files,
        });
        diagnostics::set_default_logger(&logger_);

        frame_arena_ = std::make_unique<memory::FrameArena>(config_.memory.frame_arena_kib * 1024ULL);
        profiler_ = std::make_unique<profiling::FrameProfiler>(config_.profiling.enabled);
        if (config_.benchmark.enabled) {
            profiler_->set_warmup_seconds(config_.benchmark.warmup_seconds);
        }

        lifecycle_.register_subsystem(
            "PULSE_JobSystem",
            [this]() { return jobs_.initialize(config_.jobs.worker_threads); },
            [this]() { jobs_.shutdown(); });

        if (!config_.engine.headless) {
            lifecycle_.register_subsystem(
                "Platform_Window",
                [this]() {
                    return window_.initialize(platform::WindowDesc{
                        .title = config_.window.title,
                        .width = config_.window.width,
                        .height = config_.window.height,
                        .fullscreen = config_.window.fullscreen,
                        .resizable = config_.window.resizable,
                    });
                },
                [this]() { window_.shutdown(); });
        }

        lifecycle_.register_subsystem(
            "Vulkan_Instance",
            [this]() -> core::Result<void> {
                auto res = vk_instance_.initialize(
                    rhi::vulkan::InstanceConfig{
                        .application_name = config_.window.title,
                        .enable_validation = config_.renderer.validation,
                        .headless = config_.engine.headless,
                        .extra_extensions = {},
                    },
                    config_.engine.headless ? nullptr : &window_);
                if (!res) return res;
                if (!config_.engine.headless) {
                    auto surf = vk_instance_.create_surface(window_);
                    if (!surf) return surf.error();
                    surface_ = surf.value();
                }
                return core::Result<void>::ok();
            },
            [this]() {
                if (surface_ != VK_NULL_HANDLE) {
                    vk_instance_.destroy_surface(surface_);
                    surface_ = VK_NULL_HANDLE;
                }
                vk_instance_.shutdown();
            });

        lifecycle_.register_subsystem(
            "Vulkan_Device",
            [this]() { return vk_device_.initialize(vk_instance_, surface_, config_.renderer.preferred_gpu); },
            [this]() { vk_device_.shutdown(); });

        lifecycle_.register_subsystem(
            "Vulkan_ResourceManager",
            [this]() { return resource_mgr_.initialize(vk_device_); },
            [this]() { resource_mgr_.shutdown(); });

        if (!config_.engine.headless) {
            lifecycle_.register_subsystem(
                "Vulkan_Swapchain",
                [this]() {
                    const auto ext = window_.extent();
                    return swapchain_.initialize(
                        vk_device_,
                        surface_,
                        rhi::vulkan::SwapchainConfig{
                            .width = ext.framebuffer_width > 0 ? ext.framebuffer_width : config_.window.width,
                            .height = ext.framebuffer_height > 0 ? ext.framebuffer_height : config_.window.height,
                            .vsync = config_.renderer.vsync,
                            .frames_in_flight = config_.renderer.frames_in_flight,
                        });
                },
                [this]() { swapchain_.shutdown(); });
        }

        lifecycle_.register_subsystem(
            "Sandbox_Renderer",
            [this]() {
                const VkFormat fmt = config_.engine.headless
                    ? VK_FORMAT_B8G8R8A8_SRGB
                    : swapchain_.format();
                return renderer_.initialize(
                    vk_device_,
                    resource_mgr_,
                    fmt,
                    renderer::RendererInitConfig{
                        .frames_in_flight = config_.renderer.frames_in_flight,
                        .max_instances = 1024,
                        .enable_pipeline_cache = config_.renderer.pipeline_cache,
                        .pipeline_cache_path = "aether_pipeline.cache",
                        .shader_dir = {},
                        .enable_gpu_timestamps = config_.profiling.gpu_timestamps,
                    });
            },
            [this]() { renderer_.shutdown(); });

        if (auto sr = lifecycle_.startup_all(); !sr) {
            return sr.error();
        }

        sys_info_ = platform::query_system_info();
        emit_capability_report();
        populate_scene();
        return core::Result<void>::ok();
    }

    void on_fixed_update(double fixed_dt) override {
        fixed_time_ += fixed_dt;
    }

    aether::core::Result<bool> on_update(const aether::core::FrameTiming& timing) override {
        using namespace aether;
        frame_arena_->reset();
        profiler_->begin_frame(timing.elapsed_seconds);

        if (!config_.engine.headless) {
            window_.poll_events();
            if (window_.should_close() || window_.was_key_pressed(platform::KeyCode::Escape)) {
                return core::Result<bool>::ok(false);
            }
            if (window_.was_key_pressed(platform::KeyCode::F11) || window_.was_key_pressed(platform::KeyCode::F)) {
                window_.set_fullscreen(!window_.is_fullscreen());
            }
            if (window_.was_key_pressed(platform::KeyCode::V)) {
                config_.renderer.vsync = !config_.renderer.vsync;
                swapchain_.set_vsync(config_.renderer.vsync);
                AETHER_LOG_INFO("Sandbox", std::string("Toggled VSync: ") + (config_.renderer.vsync ? "ON" : "OFF"));
            }
        }

        // Update ECS transforms in parallel via PULSE
        double update_ms = 0.0;
        {
            profiling::ScopedCpuStage upd_scope(update_ms, profiler_->enabled());

            if (auto* tf_pool = world_.pool<ecs::TransformComponent>()) {
                auto& transforms = tf_pool->data();
                const float dt = static_cast<float>(timing.clamped_delta_seconds);
                jobs_.parallel_for(0, transforms.size(), [&](std::size_t begin, std::size_t end) {
                    for (std::size_t i = begin; i < end; ++i) {
                        auto& tc = transforms[i];
                        if (glm::length(tc.angular_velocity) > 0.0f) {
                            const float speed = glm::length(tc.angular_velocity);
                            const math::Vec3 axis = tc.angular_velocity / speed;
                            const math::Quat dq = glm::angleAxis(speed * dt, axis);
                            tc.transform.rotation = glm::normalize(dq * tc.transform.rotation);
                        }
                    }
                });
            }

            // Orbit primary camera gently around scene origin
            if (world_.is_valid(camera_entity_)) {
                auto& cam_tf = world_.get<ecs::TransformComponent>(camera_entity_);
                const float angle = static_cast<float>(timing.elapsed_seconds) * 0.35f;
                const float radius = 14.5f;
                const math::Vec3 pos{std::sin(angle) * radius, 7.2f, std::cos(angle) * radius};
                cam_tf.transform.position = pos;
                const math::Vec3 dir = glm::normalize(math::Vec3{0.0f, 0.0f, 0.0f} - pos);
                cam_tf.transform.rotation = glm::quatLookAt(dir, math::kWorldUp);
            }
        }
        profiler_->add_stage_ms(profiling::CpuStage::Update, update_ms);

        // Benchmark exit condition
        if (config_.benchmark.enabled && config_.benchmark.duration_seconds > 0.0) {
            const double total_target = config_.benchmark.warmup_seconds + config_.benchmark.duration_seconds;
            if (timing.elapsed_seconds >= total_target) {
                return core::Result<bool>::ok(false);
            }
        }

        return core::Result<bool>::ok(true);
    }

    aether::core::Result<void> on_render(const aether::core::FrameTiming& timing) override {
        using namespace aether;

        if (config_.engine.headless) {
            auto hr = renderer_.render_headless_offscreen(
                world_, config_.window.width, config_.window.height, static_cast<float>(timing.elapsed_seconds));
            if (!hr) return hr;
            resource_mgr_.collect_garbage();
            profiler_->end_frame();
            return core::Result<void>::ok();
        }

        if (window_.is_minimized()) {
            window_.wait_events_timeout(0.05);
            profiler_->end_frame();
            return core::Result<void>::ok();
        }

        const auto ext = window_.extent();
        rhi::vulkan::AcquiredFrame frame{};
        auto acq = swapchain_.begin_frame(ext.framebuffer_width, ext.framebuffer_height, frame);
        if (!acq) return acq.error();
        if (!acq.value()) {
            profiler_->end_frame();
            return core::Result<void>::ok();
        }

        auto rr = renderer_.render_frame(
            frame, world_, static_cast<float>(timing.elapsed_seconds), profiler_.get());
        if (!rr) return rr;

        {
            double submit_ms = 0.0;
            core::Result<void> end_res = core::Result<void>::ok();
            {
                profiling::ScopedCpuStage sub_scope(submit_ms, profiler_->enabled());
                end_res = swapchain_.end_frame(frame, resource_mgr_);
            }
            profiler_->add_stage_ms(profiling::CpuStage::Submit, submit_ms);
            if (!end_res) return end_res;
        }

        resource_mgr_.collect_garbage();
        profiler_->end_frame();

        // Update lightweight window title telemetry twice per second
        if (timing.elapsed_seconds - last_title_update_ >= 0.5) {
            last_title_update_ = timing.elapsed_seconds;
            const auto& sample = profiler_->last_sample();
            const auto mem = resource_mgr_.memory_statistics();
            std::ostringstream title;
            title << std::fixed << std::setprecision(2)
                  << config_.window.title
                  << " | CPU: " << sample.cpu_frame_ms << " ms"
                  << " | GPU: " << sample.gpu_frame_ms << " ms"
                  << " | VRAM Alloc: " << (static_cast<double>(mem.allocated_gpu_bytes) / (1024.0 * 1024.0)) << " MiB"
                  << " | Entities: " << world_.alive_count()
                  << " | VSync: " << (config_.renderer.vsync ? "ON" : "OFF");
            window_.set_title(title.str());
        }

        return core::Result<void>::ok();
    }

    void on_shutdown() noexcept override {
        using namespace aether;

        if (profiler_ && profiler_->recorded_samples() > 0) {
            const auto& caps = vk_device_.capabilities();
            const profiling::BenchmarkMetadata meta{
                .engine_version = std::string(core::kEngineVersionString),
                .os_name = sys_info_.os_name,
                .cpu_name = sys_info_.cpu_name,
                .logical_threads = sys_info_.logical_cpu_count,
                .total_ram_mib = sys_info_.total_ram_mib,
                .gpu_name = caps.device_name,
                .gpu_driver = caps.driver_info,
                .vulkan_api_version = std::to_string(caps.api_version_major) + "." +
                                      std::to_string(caps.api_version_minor) + "." +
                                      std::to_string(caps.api_version_patch),
                .is_software_rasterizer = caps.is_software_rasterizer,
                .width = config_.window.width,
                .height = config_.window.height,
                .vsync = config_.renderer.vsync,
                .frames_in_flight = config_.renderer.frames_in_flight,
                .worker_threads = jobs_.worker_count(),
            };

            const auto summary = profiler_->compute_summary(config_.renderer.vsync);
            std::ostringstream msg;
            msg << std::fixed << std::setprecision(3)
                << "Session Summary: samples=" << summary.sample_count
                << ", avg_fps=" << summary.average_fps
                << ", median_ms=" << summary.median_frame_ms
                << ", p95_ms=" << summary.p95_frame_ms
                << ", p99_ms=" << summary.p99_frame_ms
                << ", 1%_low_fps=" << summary.one_percent_low_fps
                << ", gpu_avg_ms=" << summary.average_gpu_frame_ms
                << ", bottleneck=" << summary.bottleneck_classification;
            AETHER_LOG_INFO("Profiler", msg.str());

            if (config_.benchmark.enabled) {
                auto exp = profiler_->write_export(
                    config_.benchmark.output_path, config_.benchmark.export_format, meta, config_.renderer.vsync);
                if (!exp) {
                    AETHER_LOG_ERROR("Profiler", "Failed exporting benchmark: " + exp.error().message);
                } else {
                    AETHER_LOG_INFO("Profiler", "Exported benchmark results to " + config_.benchmark.output_path);
                }
            }
        }

        if (vk_instance_.validation_error_count() > 0) {
            AETHER_LOG_ERROR("VulkanValidation",
                             "Total validation errors observed: " +
                                 std::to_string(vk_instance_.validation_error_count()));
        } else {
            AETHER_LOG_INFO("VulkanValidation", "0 validation errors observed");
        }

        world_.clear();
        lifecycle_.shutdown_all();
        diagnostics::set_default_logger(nullptr);
        logger_.shutdown();
    }

private:
    void populate_scene() {
        camera_entity_ = world_.create_entity();
        world_.emplace<aether::ecs::NameComponent>(camera_entity_, aether::ecs::NameComponent{"PrimaryCamera"});
        world_.emplace<aether::ecs::TransformComponent>(camera_entity_, aether::ecs::TransformComponent{
            .transform = {.position = {0.0f, 7.2f, 14.5f}},
        });
        world_.emplace<aether::ecs::CameraComponent>(camera_entity_, aether::ecs::CameraComponent{
            .fov_y_radians = aether::math::radians(55.0f),
            .near_plane = 0.1f,
            .far_plane = 150.0f,
            .primary = true,
        });

        constexpr int kGrid = 16;
        constexpr float kSpacing = 0.95f;
        const float half = (kGrid - 1) * kSpacing * 0.5f;

        for (int z = 0; z < kGrid; ++z) {
            for (int x = 0; x < kGrid; ++x) {
                const auto e = world_.create_entity();
                const float px = static_cast<float>(x) * kSpacing - half;
                const float pz = static_cast<float>(z) * kSpacing - half;
                const float phase = static_cast<float>(x * 0.35 + z * 0.35);

                world_.emplace<aether::ecs::TransformComponent>(e, aether::ecs::TransformComponent{
                    .transform = {
                        .position = {px, 0.0f, pz},
                        .scale = {0.58f, 0.58f, 0.58f},
                    },
                    .angular_velocity = {0.35f, 0.7f + 0.05f * static_cast<float>(x), 0.15f},
                });
                world_.emplace<aether::ecs::RenderableComponent>(e, aether::ecs::RenderableComponent{
                    .mesh_id = 0,
                    .tint = {0.2f, 0.6f, 0.95f, 1.0f},
                    .phase_offset = phase,
                    .visible = true,
                });
            }
        }
    }

    void emit_capability_report() const {
        const auto& caps = vk_device_.capabilities();
        aether::diagnostics::SystemCapabilityData data;
        data.engine_version = std::string(aether::core::kEngineVersionString);
        data.os_name = sys_info_.os_name;
        data.cpu_name = sys_info_.cpu_name;
        data.logical_threads = sys_info_.logical_cpu_count;
        data.total_ram_mib = sys_info_.total_ram_mib;
        data.available_ram_mib = sys_info_.available_ram_mib;
        data.gpu_name = caps.device_name + (caps.is_software_rasterizer ? " [SOFTWARE]" : "");
        data.gpu_driver = caps.driver_info;
        data.vulkan_api_version = std::to_string(caps.api_version_major) + "." +
                                  std::to_string(caps.api_version_minor) + "." +
                                  std::to_string(caps.api_version_patch) +
                                  (caps.vulkan_1_4_supported ? " (Vulkan 1.4 supported)" : "");

        data.queue_capabilities.push_back("Graphics+Compute family index: " +
                                          std::to_string(vk_device_.queue_indices().graphics_family));
        if (caps.dedicated_compute_queue) {
            data.queue_capabilities.push_back("Dedicated Async Compute family available");
        }
        if (caps.dedicated_transfer_queue) {
            data.queue_capabilities.push_back("Dedicated Transfer family available");
        }

        auto add_opt = [&](const char* label, bool supported) {
            data.optional_technologies.push_back(std::string(label) + ": " + (supported ? "SUPPORTED" : "No"));
        };
        add_opt("Vulkan 1.4 Runtime", caps.vulkan_1_4_supported);
        add_opt("Descriptor Indexing", caps.descriptor_indexing);
        add_opt("Buffer Device Address", caps.buffer_device_address);
        add_opt("GPU Timestamps", caps.timestamp_queries);
        add_opt("VK_EXT_memory_budget", caps.memory_budget_extension);
        add_opt("Ray Tracing (KHR AS + Pipeline)", caps.ray_tracing_pipeline);
        add_opt("Ray Query (KHR)", caps.ray_query);
        add_opt("Mesh Shaders (EXT)", caps.mesh_shader);
        add_opt("Descriptor Buffers (EXT)", caps.descriptor_buffer);
        add_opt("Fragment Shading Rate (KHR)", caps.fragment_shading_rate);

        data.enabled_extensions = caps.enabled_extensions;
        data.enabled_features = caps.enabled_features;
        data.active_config_summary = config_.summarize();

        AETHER_LOG_INFO("Startup", "\n" + aether::diagnostics::format_capability_report(data));
    }

    aether::config::EngineConfig config_;
    aether::diagnostics::Logger logger_;
    aether::core::SubsystemLifecycle lifecycle_;
    std::unique_ptr<aether::memory::FrameArena> frame_arena_;
    std::unique_ptr<aether::profiling::FrameProfiler> profiler_;
    aether::jobs::Scheduler jobs_;
    aether::platform::Window window_;
    aether::rhi::vulkan::VulkanInstance vk_instance_;
    VkSurfaceKHR surface_{VK_NULL_HANDLE};
    aether::rhi::vulkan::VulkanDevice vk_device_;
    aether::rhi::vulkan::VulkanResourceManager resource_mgr_;
    aether::rhi::vulkan::VulkanSwapchain swapchain_;
    aether::renderer::SandboxRenderer renderer_;
    aether::ecs::Registry world_;
    aether::ecs::EntityId camera_entity_{};
    aether::platform::SystemInfo sys_info_{};
    double fixed_time_{0.0};
    double last_title_update_{0.0};
};

} // namespace

int main(int argc, char** argv) {
    auto cli_res = aether::core::parse_command_line(argc, argv);
    if (!cli_res) {
        std::cerr << "Argument error: " << cli_res.error().format() << "\n";
        std::cerr << aether::core::format_command_line_help(argc > 0 ? argv[0] : "aether_sandbox");
        return 1;
    }

    const auto& cli = cli_res.value();
    if (cli.show_help) {
        std::cout << aether::core::format_command_line_help(argc > 0 ? argv[0] : "aether_sandbox");
        return 0;
    }
    if (cli.show_version) {
        std::cout << aether::core::kEngineName << " " << aether::core::kEngineVersionString << "\n";
        return 0;
    }

    auto cfg_res = aether::config::load_config_from_file(cli.config_path, /*allow_missing=*/true);
    if (!cfg_res) {
        std::cerr << "Config error: " << cfg_res.error().format() << "\n";
        return 1;
    }

    auto cfg = std::move(cfg_res.value());
    if (auto ov = aether::config::apply_cli_overrides(cfg, cli); !ov) {
        std::cerr << "Config override error: " << ov.error().format() << "\n";
        return 1;
    }

    SandboxApplication app(cfg);
    const aether::core::LoopConfig loop_cfg{
        .fixed_timestep_hz = cfg.engine.fixed_timestep_hz,
        .max_frame_delta_seconds = cfg.engine.max_frame_delta_seconds,
        .max_frames = cfg.benchmark.max_frames,
    };

    const auto status = aether::core::ApplicationRunner::run(app, loop_cfg);
    if (status.code != 0) {
        std::cerr << "AETHER terminated with error: " << status.reason << "\n";
    }
    return status.code;
}
