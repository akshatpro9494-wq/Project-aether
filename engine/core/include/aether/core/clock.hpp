#pragma once

#include <chrono>
#include <cstdint>

namespace aether::core {

struct FrameTiming {
    double raw_delta_seconds{0.0};
    double clamped_delta_seconds{0.0};
    double elapsed_seconds{0.0};
    std::uint64_t frame_index{0};
};

class FixedTimestepAccumulator {
public:
    explicit FixedTimestepAccumulator(double fixed_dt_seconds = 1.0 / 60.0,
                                      std::uint32_t max_substeps = 8) noexcept
        : fixed_dt_(fixed_dt_seconds > 0.0 ? fixed_dt_seconds : 1.0 / 60.0),
          max_substeps_(max_substeps > 0 ? max_substeps : 1) {}

    void set_fixed_dt(double fixed_dt_seconds) noexcept {
        if (fixed_dt_seconds > 0.0) {
            fixed_dt_ = fixed_dt_seconds;
        }
    }

    [[nodiscard]] double fixed_dt() const noexcept { return fixed_dt_; }
    [[nodiscard]] double accumulator() const noexcept { return accumulator_; }

    // Accumulates frame delta and returns the number of fixed steps to execute (capped by max_substeps_).
    [[nodiscard]] std::uint32_t advance(double delta_seconds) noexcept {
        if (delta_seconds > 0.0) {
            accumulator_ += delta_seconds;
        }
        std::uint32_t steps = 0;
        while (accumulator_ >= fixed_dt_ && steps < max_substeps_) {
            accumulator_ -= fixed_dt_;
            ++steps;
        }
        // Prevent spiral of death if capped
        if (steps == max_substeps_ && accumulator_ > fixed_dt_) {
            accumulator_ = 0.0;
        }
        return steps;
    }

    [[nodiscard]] double interpolation_alpha() const noexcept {
        return fixed_dt_ > 0.0 ? (accumulator_ / fixed_dt_) : 0.0;
    }

    void reset() noexcept { accumulator_ = 0.0; }

private:
    double fixed_dt_;
    double accumulator_{0.0};
    std::uint32_t max_substeps_;
};

class FrameClock {
public:
    using SteadyClock = std::chrono::steady_clock;

    explicit FrameClock(double max_delta_seconds = 0.1) noexcept
        : max_delta_seconds_(max_delta_seconds > 0.0 ? max_delta_seconds : 0.1),
          start_time_(SteadyClock::now()),
          last_frame_time_(start_time_) {}

    void reset() noexcept {
        start_time_ = SteadyClock::now();
        last_frame_time_ = start_time_;
        frame_index_ = 0;
    }

    [[nodiscard]] FrameTiming tick() noexcept {
        const auto now = SteadyClock::now();
        const double raw_dt = std::chrono::duration<double>(now - last_frame_time_).count();
        last_frame_time_ = now;
        const double clamped_dt = (raw_dt < 0.0) ? 0.0 : (raw_dt > max_delta_seconds_ ? max_delta_seconds_ : raw_dt);
        const double elapsed = std::chrono::duration<double>(now - start_time_).count();
        return FrameTiming{
            .raw_delta_seconds = raw_dt,
            .clamped_delta_seconds = clamped_dt,
            .elapsed_seconds = elapsed,
            .frame_index = frame_index_++,
        };
    }

    [[nodiscard]] double elapsed_seconds() const noexcept {
        return std::chrono::duration<double>(SteadyClock::now() - start_time_).count();
    }

private:
    double max_delta_seconds_;
    SteadyClock::time_point start_time_;
    SteadyClock::time_point last_frame_time_;
    std::uint64_t frame_index_{0};
};

} // namespace aether::core
