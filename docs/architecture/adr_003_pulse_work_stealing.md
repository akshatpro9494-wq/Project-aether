# ADR-003: PULSE Work-Stealing Job System

## Context
Modern game engines must scale across heterogeneous core counts (e.g. 14-core/20-thread Intel i7-13700H) without mutex bottlenecks, busy-waiting when idle, or deadlocks when a worker waits on nested child jobs.

## Decision
Implement **PULSE** (`aether::jobs::Scheduler`) using:
- Per-worker bounded lock-free **Chase-Lev work-stealing deques** (LIFO local push/pop for cache locality, FIFO steal from victim workers).
- A global MPMC injection queue for external/main-thread submissions and overflow.
- Fixed-size preallocated job slots (`JobPool` / slab) with atomic reference-counted `JobCounter` handles and explicit dependency lists (`depends_on`), avoiding per-job heap allocations in steady state.
- **Cooperative waiting**: When a worker thread calls `wait(counter)`, it executes stolen/local jobs while spinning briefly and yielding before checking completion, eliminating nested-job starvation deadlocks.
- **Idle sleep**: Workers block on a `std::condition_variable` when all queues are empty so idle CPU utilization stays near 0%.

## Alternatives Considered
1. **Single global mutex queue**: Simple, but saturates under high small-job throughput (>100k jobs/sec).
2. **Fibers / stackful coroutines**: Enables arbitrary suspension anywhere, but requires platform-specific assembly (`ucontext` / Windows Fibers), complicates sanitizers/stack debuggers, and is unnecessary when dependencies are explicit.

## Reasons for the Decision
Chase-Lev work stealing plus cooperative waiting gives lock-free local fast paths, natural parent-child locality, and zero assembly maintenance across Windows MSVC and Linux GCC/Clang.

## Trade-offs
- Waiting from a worker executes other queued jobs on the same call stack; jobs must avoid holding non-recursive locks across a `wait()` call.
- Bounded per-worker deques (`4096` slots) spill safely to the global injection queue under burst loads.

## Future Implications
Subsystem-specific priority lanes (e.g. streaming I/O vs frame-critical simulation) can be added as tagged worker groups without changing `JobHandle` / `JobCounter` semantics.
