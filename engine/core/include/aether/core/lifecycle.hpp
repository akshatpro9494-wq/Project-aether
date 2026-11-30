#pragma once

#include "aether/core/clock.hpp"
#include "aether/core/result.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace aether::core {

class SubsystemLifecycle {
public:
    struct Entry {
        std::string name;
        std::function<Result<void>()> startup;
        std::function<void()> shutdown;
    };

    void register_subsystem(std::string name,
                            std::function<Result<void>()> startup,
                            std::function<void()> shutdown);

    [[nodiscard]] Result<void> startup_all();
    void shutdown_all() noexcept;

    [[nodiscard]] std::size_t active_count() const noexcept { return started_count_; }

private:
    std::vector<Entry> entries_;
    std::size_t started_count_{0};
};

struct ExitStatus {
    int code{0};
    std::string reason;
};

struct LoopConfig {
    double fixed_timestep_hz{60.0};
    double max_frame_delta_seconds{0.1};
    std::uint64_t max_frames{0}; // 0 = run until application requests exit
};

class IApplication {
public:
    virtual ~IApplication() = default;

    [[nodiscard]] virtual Result<void> on_initialize() = 0;
    virtual void on_fixed_update([[maybe_unused]] double fixed_dt_seconds) {}
    [[nodiscard]] virtual Result<bool> on_update([[maybe_unused]] const FrameTiming& timing) {
        return Result<bool>::ok(true); // true = continue running
    }
    [[nodiscard]] virtual Result<void> on_render([[maybe_unused]] const FrameTiming& timing) {
        return Result<void>::ok();
    }
    virtual void on_shutdown() noexcept = 0;
};

class ApplicationRunner {
public:
    [[nodiscard]] static ExitStatus run(IApplication& app, const LoopConfig& config);
};

} // namespace aether::core
