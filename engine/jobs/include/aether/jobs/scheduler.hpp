#pragma once

#include "aether/core/result.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace aether::jobs {

// Small-buffer move-only callable avoiding heap allocation for typical lambdas (<= 96 bytes).
template <std::size_t Capacity = 96>
class InlineTask {
public:
    InlineTask() = default;

    template <typename F>
    requires (!std::is_same_v<std::decay_t<F>, InlineTask> && std::is_invocable_r_v<void, F&>)
    InlineTask(F&& fn) {
        using Fn = std::decay_t<F>;
        if constexpr (sizeof(Fn) <= Capacity && alignof(Fn) <= alignof(std::max_align_t)) {
            new (storage_) Fn(std::forward<F>(fn));
            vtable_ = &inline_vtable<Fn>;
            is_inline_ = true;
        } else {
            auto* ptr = new Fn(std::forward<F>(fn));
            heap_ptr_ = ptr;
            vtable_ = &heap_vtable<Fn>;
            is_inline_ = false;
        }
    }

    ~InlineTask() { reset(); }

    InlineTask(const InlineTask&) = delete;
    InlineTask& operator=(const InlineTask&) = delete;

    InlineTask(InlineTask&& other) noexcept { move_from(std::move(other)); }
    InlineTask& operator=(InlineTask&& other) noexcept {
        if (this != &other) {
            reset();
            move_from(std::move(other));
        }
        return *this;
    }

    explicit operator bool() const noexcept { return vtable_ != nullptr; }
    [[nodiscard]] bool is_inline() const noexcept { return is_inline_; }

    void operator()() {
        if (vtable_) {
            vtable_->invoke(is_inline_ ? static_cast<void*>(storage_) : heap_ptr_);
        }
    }

    void reset() noexcept {
        if (vtable_) {
            vtable_->destroy(is_inline_ ? static_cast<void*>(storage_) : heap_ptr_);
            vtable_ = nullptr;
            heap_ptr_ = nullptr;
            is_inline_ = true;
        }
    }

private:
    struct VTable {
        void (*invoke)(void*);
        void (*move)(void* dst, void* src) noexcept;
        void (*destroy)(void*) noexcept;
    };

    template <typename Fn>
    static inline constexpr VTable inline_vtable{
        [](void* p) { (*static_cast<Fn*>(p))(); },
        [](void* dst, void* src) noexcept {
            new (dst) Fn(std::move(*static_cast<Fn*>(src)));
            static_cast<Fn*>(src)->~Fn();
        },
        [](void* p) noexcept { static_cast<Fn*>(p)->~Fn(); },
    };

    template <typename Fn>
    static inline constexpr VTable heap_vtable{
        [](void* p) { (*static_cast<Fn*>(p))(); },
        [](void*, void*) noexcept {},
        [](void* p) noexcept { delete static_cast<Fn*>(p); },
    };

    void move_from(InlineTask&& other) noexcept {
        if (!other.vtable_) return;
        vtable_ = other.vtable_;
        is_inline_ = other.is_inline_;
        if (is_inline_) {
            vtable_->move(storage_, other.storage_);
        } else {
            heap_ptr_ = other.heap_ptr_;
        }
        other.vtable_ = nullptr;
        other.heap_ptr_ = nullptr;
        other.is_inline_ = true;
    }

    alignas(std::max_align_t) std::byte storage_[Capacity]{};
    void* heap_ptr_{nullptr};
    const VTable* vtable_{nullptr};
    bool is_inline_{true};
};

class Scheduler;

struct JobState;

class JobHandle {
public:
    JobHandle() = default;
    explicit JobHandle(std::shared_ptr<JobState> state) : state_(std::move(state)) {}

    [[nodiscard]] bool valid() const noexcept { return state_ != nullptr; }
    [[nodiscard]] bool is_complete() const noexcept;
    [[nodiscard]] bool has_failed() const noexcept;
    [[nodiscard]] std::exception_ptr exception() const noexcept;

private:
    friend class Scheduler;
    std::shared_ptr<JobState> state_;
};

class JobGroup {
public:
    JobGroup() = default;
    ~JobGroup() = default;

    JobGroup(const JobGroup&) = delete;
    JobGroup& operator=(const JobGroup&) = delete;

    [[nodiscard]] std::uint32_t pending_count() const noexcept {
        return pending_.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool is_complete() const noexcept {
        return pending_count() == 0;
    }

    [[nodiscard]] bool has_failed() const noexcept {
        return failed_.load(std::memory_order_acquire);
    }

    [[nodiscard]] std::exception_ptr first_exception() const;
    void rethrow_if_failed() const;
    void reset() noexcept;

private:
    friend class Scheduler;
    void increment() noexcept;
    void decrement(std::exception_ptr err) noexcept;

    std::atomic<std::uint32_t> pending_{0};
    std::atomic<bool> failed_{false};
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::exception_ptr first_exception_{};
};

struct SchedulerStats {
    std::uint32_t worker_count{0};
    std::uint64_t jobs_submitted{0};
    std::uint64_t jobs_completed{0};
    std::uint64_t jobs_failed{0};
    std::uint64_t jobs_stolen{0};
    std::uint64_t inline_task_allocs{0};
    std::uint64_t heap_task_allocs{0};
    std::uint64_t queue_overflow_spills{0};
};

class Scheduler {
public:
    Scheduler();
    ~Scheduler();

    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;

    // worker_threads == 0 -> auto (max(1, logical_cores - 1) to reserve main thread capacity).
    [[nodiscard]] core::Result<void> initialize(std::uint32_t worker_threads = 0);
    void shutdown() noexcept;

    [[nodiscard]] bool is_running() const noexcept { return running_.load(std::memory_order_acquire); }
    [[nodiscard]] std::uint32_t worker_count() const noexcept { return static_cast<std::uint32_t>(workers_.size()); }
    [[nodiscard]] std::int32_t current_worker_index() noexcept;

    // Submit a standalone job or attach to an optional JobGroup & dependency handles.
    JobHandle submit(InlineTask<96> task,
                     JobGroup* group = nullptr,
                     std::span<const JobHandle> dependencies = {});

    template <typename Fn>
    requires std::is_invocable_r_v<void, Fn&>
    JobHandle submit(Fn&& fn, JobGroup* group = nullptr, std::span<const JobHandle> dependencies = {}) {
        return submit(InlineTask<96>(std::forward<Fn>(fn)), group, dependencies);
    }

    // Parallel-for over [begin, end) with automatic grain sizing.
    template <typename Fn>
    requires std::is_invocable_v<Fn&, std::size_t, std::size_t>
    void parallel_for(std::size_t begin,
                      std::size_t end,
                      Fn&& body,
                      std::size_t min_grain_size = 0) {
        if (end <= begin) return;
        const std::size_t count = end - begin;
        const std::size_t workers = std::max<std::size_t>(1, worker_count() + 1);
        const std::size_t grain = (min_grain_size > 0)
            ? min_grain_size
            : std::max<std::size_t>(1, (count + workers * 4 - 1) / (workers * 4));

        if (count <= grain || !is_running()) {
            body(begin, end);
            return;
        }

        JobGroup group;
        for (std::size_t offset = begin; offset < end; offset += grain) {
            const std::size_t chunk_end = std::min(end, offset + grain);
            submit([&body, offset, chunk_end]() { body(offset, chunk_end); }, &group);
        }
        wait(group);
        group.rethrow_if_failed();
    }

    // Cooperatively executes ready jobs while waiting so worker-thread waits never deadlock.
    void wait(JobGroup& group);
    void wait(const JobHandle& handle);

    [[nodiscard]] SchedulerStats stats() const noexcept;
    void reset_stats() noexcept;

private:
    struct WorkStealingDeque;
    struct WorkerContext;

    void worker_loop(std::uint32_t worker_index);
    void enqueue_ready(std::shared_ptr<JobState> job);
    std::shared_ptr<JobState> acquire_job(std::int32_t caller_worker, bool allow_steal);
    void execute_job(std::shared_ptr<JobState> job);

    std::atomic<bool> running_{false};
    std::atomic<bool> stop_requested_{false};
    std::vector<std::unique_ptr<WorkerContext>> workers_;
    std::vector<std::thread> threads_;

    // Global injection queue for main/external thread submissions and local deque overflows
    std::mutex global_mutex_;
    std::vector<std::shared_ptr<JobState>> global_queue_;

    // Wakeup condition variable for idle workers and waiting threads
    std::mutex wake_mutex_;
    std::condition_variable wake_cv_;
    std::atomic<std::uint64_t> ready_hint_{0};

    std::atomic<std::uint64_t> jobs_submitted_{0};
    std::atomic<std::uint64_t> jobs_completed_{0};
    std::atomic<std::uint64_t> jobs_failed_{0};
    std::atomic<std::uint64_t> jobs_stolen_{0};
    std::atomic<std::uint64_t> inline_task_allocs_{0};
    std::atomic<std::uint64_t> heap_task_allocs_{0};
    std::atomic<std::uint64_t> queue_overflow_spills_{0};
};

} // namespace aether::jobs
