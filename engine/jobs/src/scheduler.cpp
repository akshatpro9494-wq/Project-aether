#include "aether/jobs/scheduler.hpp"
#include "aether/diagnostics/logger.hpp"

#include <algorithm>
#include <array>

namespace aether::jobs {

namespace {
thread_local std::int32_t t_worker_index = -1;
} // namespace

struct JobState {
    InlineTask<96> task;
    JobGroup* group{nullptr};
    std::atomic<std::uint32_t> unresolved_deps{1}; // +1 registration guard
    std::atomic<bool> completed{false};
    std::atomic<bool> failed{false};
    std::atomic<bool> dependency_failed{false};
    std::exception_ptr exception{};

    std::mutex dep_mutex;
    std::vector<std::shared_ptr<JobState>> dependents;
    std::shared_ptr<JobState> queued_pin;
};

bool JobHandle::is_complete() const noexcept {
    return !state_ || state_->completed.load(std::memory_order_acquire);
}

bool JobHandle::has_failed() const noexcept {
    return state_ && state_->failed.load(std::memory_order_acquire);
}

std::exception_ptr JobHandle::exception() const noexcept {
    return state_ ? state_->exception : nullptr;
}

void JobGroup::increment() noexcept {
    pending_.fetch_add(1, std::memory_order_relaxed);
}

void JobGroup::decrement(std::exception_ptr err) noexcept {
    if (err) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!first_exception_) {
            first_exception_ = err;
        }
        failed_.store(true, std::memory_order_release);
    }
    if (pending_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        std::lock_guard<std::mutex> lock(mutex_);
        cv_.notify_all();
    }
}

std::exception_ptr JobGroup::first_exception() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return first_exception_;
}

void JobGroup::rethrow_if_failed() const {
    if (auto ex = first_exception()) {
        std::rethrow_exception(ex);
    }
}

void JobGroup::reset() noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    pending_.store(0, std::memory_order_relaxed);
    failed_.store(false, std::memory_order_relaxed);
    first_exception_ = nullptr;
}

struct Scheduler::WorkStealingDeque {
    static constexpr std::size_t kCapacity = 4096;
    static constexpr std::size_t kMask = kCapacity - 1;

    alignas(64) std::atomic<std::int64_t> top{0};
    alignas(64) std::atomic<std::int64_t> bottom{0};
    std::array<std::atomic<JobState*>, kCapacity> ring{};

    bool push_bottom(JobState* slot) noexcept {
        const std::int64_t b = bottom.load(std::memory_order_relaxed);
        const std::int64_t t = top.load(std::memory_order_acquire);
        if (b - t >= static_cast<std::int64_t>(kCapacity)) {
            return false;
        }
        ring[static_cast<std::size_t>(b) & kMask].store(slot, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        bottom.store(b + 1, std::memory_order_relaxed);
        return true;
    }

    JobState* pop_bottom() noexcept {
        const std::int64_t b = bottom.load(std::memory_order_relaxed) - 1;
        bottom.store(b, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        std::int64_t t = top.load(std::memory_order_relaxed);
        if (t <= b) {
            JobState* slot = ring[static_cast<std::size_t>(b) & kMask].load(std::memory_order_relaxed);
            if (t == b) {
                if (!top.compare_exchange_strong(t, t + 1,
                                                 std::memory_order_seq_cst,
                                                 std::memory_order_relaxed)) {
                    slot = nullptr;
                }
                bottom.store(b + 1, std::memory_order_relaxed);
            }
            return slot;
        }
        bottom.store(b + 1, std::memory_order_relaxed);
        return nullptr;
    }

    JobState* steal_top(bool& aborted) noexcept {
        aborted = false;
        std::int64_t t = top.load(std::memory_order_acquire);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        const std::int64_t b = bottom.load(std::memory_order_acquire);
        if (t < b) {
            JobState* slot = ring[static_cast<std::size_t>(t) & kMask].load(std::memory_order_relaxed);
            if (!top.compare_exchange_strong(t, t + 1,
                                             std::memory_order_seq_cst,
                                             std::memory_order_relaxed)) {
                aborted = true;
                return nullptr;
            }
            return slot;
        }
        return nullptr;
    }
};

struct Scheduler::WorkerContext {
    WorkStealingDeque deque;
    std::uint32_t steal_cursor{0};
};

Scheduler::Scheduler() = default;

Scheduler::~Scheduler() {
    shutdown();
}

core::Result<void> Scheduler::initialize(std::uint32_t worker_threads) {
    if (running_.load(std::memory_order_acquire)) {
        return core::Result<void>::ok();
    }

    std::uint32_t count = worker_threads;
    if (count == 0) {
        const std::uint32_t hw = std::max(1U, std::thread::hardware_concurrency());
        count = hw > 1 ? (hw - 1) : 1;
    }
    count = std::clamp(count, 1U, 128U);

    stop_requested_.store(false, std::memory_order_release);
    workers_.clear();
    threads_.clear();
    workers_.reserve(count);
    threads_.reserve(count);

    for (std::uint32_t i = 0; i < count; ++i) {
        auto ctx = std::make_unique<WorkerContext>();
        ctx->steal_cursor = (i + 1) % count;
        workers_.push_back(std::move(ctx));
    }

    running_.store(true, std::memory_order_release);
    for (std::uint32_t i = 0; i < count; ++i) {
        threads_.emplace_back([this, i]() { worker_loop(i); });
    }

    AETHER_LOG_INFO("PULSE", "Initialized work-stealing scheduler with " + std::to_string(count) + " worker(s)");
    return core::Result<void>::ok();
}

void Scheduler::shutdown() noexcept {
    if (!running_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(wake_mutex_);
        stop_requested_.store(true, std::memory_order_release);
    }
    wake_cv_.notify_all();

    for (auto& t : threads_) {
        if (t.joinable()) {
            t.join();
        }
    }
    threads_.clear();

    for (auto& w : workers_) {
        while (JobState* raw = w->deque.pop_bottom()) {
            auto pin = std::move(raw->queued_pin);
            (void)pin;
        }
    }
    {
        std::lock_guard<std::mutex> lock(global_mutex_);
        global_queue_.clear();
    }
    workers_.clear();
}

std::int32_t Scheduler::current_worker_index() noexcept {
    return t_worker_index;
}

JobHandle Scheduler::submit(InlineTask<96> task,
                            JobGroup* group,
                            std::span<const JobHandle> dependencies) {
    auto state = std::make_shared<JobState>();
    if (task.is_inline()) {
        inline_task_allocs_.fetch_add(1, std::memory_order_relaxed);
    } else {
        heap_task_allocs_.fetch_add(1, std::memory_order_relaxed);
    }
    state->task = std::move(task);
    state->group = group;
    state->unresolved_deps.store(1, std::memory_order_relaxed); // registration guard

    if (group) {
        group->increment();
    }
    jobs_submitted_.fetch_add(1, std::memory_order_relaxed);

    for (const auto& dep : dependencies) {
        if (!dep.state_) continue;
        std::lock_guard<std::mutex> lock(dep.state_->dep_mutex);
        if (!dep.state_->completed.load(std::memory_order_acquire)) {
            state->unresolved_deps.fetch_add(1, std::memory_order_relaxed);
            dep.state_->dependents.push_back(state);
        } else if (dep.state_->failed.load(std::memory_order_acquire)) {
            state->dependency_failed.store(true, std::memory_order_release);
            if (!state->exception && dep.state_->exception) {
                state->exception = dep.state_->exception;
            }
        }
    }

    if (state->unresolved_deps.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        if (running_.load(std::memory_order_acquire)) {
            enqueue_ready(state);
        } else {
            execute_job(state);
        }
    }

    return JobHandle(std::move(state));
}

void Scheduler::enqueue_ready(std::shared_ptr<JobState> job) {
    const std::int32_t widx = t_worker_index;
    if (widx >= 0 && static_cast<std::size_t>(widx) < workers_.size()) {
        job->queued_pin = job;
        if (workers_[static_cast<std::size_t>(widx)]->deque.push_bottom(job.get())) {
            ready_hint_.fetch_add(1, std::memory_order_release);
            wake_cv_.notify_one();
            return;
        }
        job->queued_pin.reset();
        queue_overflow_spills_.fetch_add(1, std::memory_order_relaxed);
    }

    {
        std::lock_guard<std::mutex> lock(global_mutex_);
        global_queue_.push_back(std::move(job));
    }
    ready_hint_.fetch_add(1, std::memory_order_release);
    wake_cv_.notify_one();
}

std::shared_ptr<JobState> Scheduler::acquire_job(std::int32_t caller_worker, bool allow_steal) {
    const std::uint32_t n = static_cast<std::uint32_t>(workers_.size());
    if (caller_worker >= 0 && static_cast<std::uint32_t>(caller_worker) < n) {
        if (JobState* raw = workers_[static_cast<std::uint32_t>(caller_worker)]->deque.pop_bottom()) {
            std::shared_ptr<JobState> job = std::move(raw->queued_pin);
            return job;
        }
    }

    // Check global injection queue
    {
        std::lock_guard<std::mutex> lock(global_mutex_);
        if (!global_queue_.empty()) {
            auto job = std::move(global_queue_.back());
            global_queue_.pop_back();
            return job;
        }
    }

    if (!allow_steal || n == 0) {
        return nullptr;
    }

    const bool is_worker = (caller_worker >= 0 && static_cast<std::uint32_t>(caller_worker) < n);
    const std::uint32_t start = is_worker
        ? workers_[static_cast<std::uint32_t>(caller_worker)]->steal_cursor
        : 0U;
    for (std::uint32_t offset = 0; offset < n; ++offset) {
        const std::uint32_t victim = (start + offset) % n;
        if (is_worker && victim == static_cast<std::uint32_t>(caller_worker)) continue;
        bool aborted = false;
        if (JobState* raw = workers_[victim]->deque.steal_top(aborted)) {
            if (is_worker) {
                workers_[static_cast<std::uint32_t>(caller_worker)]->steal_cursor = victim;
            }
            jobs_stolen_.fetch_add(1, std::memory_order_relaxed);
            std::shared_ptr<JobState> job = std::move(raw->queued_pin);
            return job;
        }
    }

    return nullptr;
}

void Scheduler::execute_job(std::shared_ptr<JobState> job) {
    std::exception_ptr err;
    if (job->dependency_failed.load(std::memory_order_acquire)) {
        err = job->exception ? job->exception
                             : std::make_exception_ptr(std::runtime_error("Upstream job dependency failed"));
    } else if (job->task) {
        try {
            job->task();
        } catch (...) {
            err = std::current_exception();
        }
    }
    job->task.reset();

    if (err) {
        job->exception = err;
        job->failed.store(true, std::memory_order_release);
        jobs_failed_.fetch_add(1, std::memory_order_relaxed);
    } else {
        jobs_completed_.fetch_add(1, std::memory_order_relaxed);
    }

    std::vector<std::shared_ptr<JobState>> unlocked_dependents;
    {
        std::lock_guard<std::mutex> lock(job->dep_mutex);
        job->completed.store(true, std::memory_order_release);
        unlocked_dependents = std::move(job->dependents);
    }

    for (auto& dep : unlocked_dependents) {
        if (err) {
            dep->dependency_failed.store(true, std::memory_order_release);
            if (!dep->exception) {
                dep->exception = err;
            }
        }
        if (dep->unresolved_deps.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            if (running_.load(std::memory_order_acquire)) {
                enqueue_ready(std::move(dep));
            } else {
                execute_job(std::move(dep));
            }
        }
    }

    if (job->group) {
        job->group->decrement(err);
    }

    // Wake any threads sleeping in wait()
    wake_cv_.notify_all();
}

void Scheduler::worker_loop(std::uint32_t worker_index) {
    const std::int32_t self_idx = static_cast<std::int32_t>(worker_index);
    t_worker_index = self_idx;

    while (!stop_requested_.load(std::memory_order_acquire)) {
        if (auto job = acquire_job(self_idx, true)) {
            execute_job(std::move(job));
            continue;
        }

        const std::uint64_t seen_hint = ready_hint_.load(std::memory_order_seq_cst);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        // Re-check queues once before sleeping to avoid missed wakeups
        if (auto job = acquire_job(self_idx, true)) {
            execute_job(std::move(job));
            continue;
        }

        std::unique_lock<std::mutex> lock(wake_mutex_);
        wake_cv_.wait(lock, [&]() {
            return stop_requested_.load(std::memory_order_acquire) ||
                   ready_hint_.load(std::memory_order_seq_cst) != seen_hint;
        });
    }

    t_worker_index = -1;
}

void Scheduler::wait(JobGroup& group) {
    if (group.is_complete()) {
        return;
    }

    const std::int32_t caller = t_worker_index;

    while (!group.is_complete()) {
        if (running_.load(std::memory_order_acquire)) {
            if (auto job = acquire_job(caller, true)) {
                execute_job(std::move(job));
                continue;
            }
        }
        std::unique_lock<std::mutex> lock(group.mutex_);
        group.cv_.wait_for(lock, std::chrono::microseconds(200), [&]() {
            return group.is_complete() || !running_.load(std::memory_order_acquire);
        });
    }
}

void Scheduler::wait(const JobHandle& handle) {
    if (!handle.state_ || handle.is_complete()) {
        return;
    }

    const std::int32_t caller = t_worker_index;

    while (!handle.is_complete()) {
        if (running_.load(std::memory_order_acquire)) {
            if (auto job = acquire_job(caller, true)) {
                execute_job(std::move(job));
                continue;
            }
        }
        std::unique_lock<std::mutex> lock(wake_mutex_);
        wake_cv_.wait_for(lock, std::chrono::microseconds(200), [&]() {
            return handle.is_complete() || stop_requested_.load(std::memory_order_acquire);
        });
    }
}

SchedulerStats Scheduler::stats() const noexcept {
    return SchedulerStats{
        .worker_count = static_cast<std::uint32_t>(workers_.size()),
        .jobs_submitted = jobs_submitted_.load(std::memory_order_relaxed),
        .jobs_completed = jobs_completed_.load(std::memory_order_relaxed),
        .jobs_failed = jobs_failed_.load(std::memory_order_relaxed),
        .jobs_stolen = jobs_stolen_.load(std::memory_order_relaxed),
        .inline_task_allocs = inline_task_allocs_.load(std::memory_order_relaxed),
        .heap_task_allocs = heap_task_allocs_.load(std::memory_order_relaxed),
        .queue_overflow_spills = queue_overflow_spills_.load(std::memory_order_relaxed),
    };
}

void Scheduler::reset_stats() noexcept {
    jobs_submitted_.store(0, std::memory_order_relaxed);
    jobs_completed_.store(0, std::memory_order_relaxed);
    jobs_failed_.store(0, std::memory_order_relaxed);
    jobs_stolen_.store(0, std::memory_order_relaxed);
    inline_task_allocs_.store(0, std::memory_order_relaxed);
    heap_task_allocs_.store(0, std::memory_order_relaxed);
    queue_overflow_spills_.store(0, std::memory_order_relaxed);
}

} // namespace aether::jobs
