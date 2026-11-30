# PROJECT AETHER — v0.1: ENGINE FOUNDATION

AETHER is a native, data-oriented, cross-platform 3D game engine written in **C++23** and **Vulkan 1.3**, built from the ground up with explicit resource ownership, a declarative Synchronization2 render graph, a work-stealing job scheduler (**PULSE**), and a sparse-set ECS (**AETHER World**).

## Implemented Subsystems (v0.1.0-dev)

- **Core (`aether_core`)**: Ordered subsystem lifecycle with rollback, delta-time & fixed-timestep accumulator, `Result<T>` error propagation, CLI overrides, headless execution.
- **Diagnostics & Config (`aether_diagnostics`, `aether_config`)**: Rotating log sinks with severity filtering, startup hardware/Vulkan capability report, TOML configuration (`config/aether.toml`).
- **Platform & Math & Memory (`aether_platform`, `aether_math`, `aether_memory`)**: Cross-platform GLFW windowing with HiDPI awareness and minimize pause, right-handed Y-up metres/radians math with Vulkan Reverse-Z projections, per-frame linear `FrameArena`.
- **PULSE (`aether_jobs`)**: Per-worker Chase-Lev work-stealing deques, job groups, dependency DAGs, cooperative worker waiting, `parallel_for`, and idle sleep.
- **AETHER World (`aether_ecs`)**: Paged sparse-set ECS with 64-bit generation-tracked `EntityId`, non-trivial component lifetime safety, and multi-component views.
- **Vulkan RHI & Render Graph (`aether_rhi_vulkan`, `aether_rendergraph`)**: Volk dynamic loading, Vulkan 1.3 baseline + 1.4/RT/Mesh capability probing, VMA allocations, timeline-semaphore deferred resource destruction, swapchain with per-image presentation semaphores, Slang-to-SPIR-V shader compilation, disk pipeline cache, Synchronization2 barrier synthesis, cycle detection, and resource lifetime tracking.
- **Profiling & Sandbox (`aether_profiling`, `aether_renderer`, `aether_sandbox`)**: CPU stage profiling, Vulkan timestamp query GPU profiling, percentile & 1%/0.1% low FPS metrics, JSON/CSV benchmark export, and a 3-pass Compute -> Geometry -> Composite demonstration.

## Prerequisites

### Linux (Debian/Ubuntu/Arch)
- CMake >= 3.24, Ninja, GCC 12+ or Clang 14+
- Vulkan headers & loader (`libvulkan-dev` / `vulkan-headers`), GLFW (`libglfw3-dev`)
- Optional for software Vulkan testing: `mesa-vulkan-drivers` (Lavapipe), `vulkan-validationlayers`, `xvfb`
- Slang compiler (`./scripts/fetch_dependencies.sh --slang-only` or Vulkan SDK)

### Windows
- Visual Studio 2022 (MSVC 19.34+) with C++23 support, CMake >= 3.24, Ninja
- Vulkan SDK (1.3.250+ recommended, includes `slangc` / Vulkan headers)

## Build & Run

```bash
# 1. Fetch Slang compiler (and optionally pre-cache FetchContent deps)
chmod +x scripts/fetch_dependencies.sh scripts/measure_package_size.sh
./scripts/fetch_dependencies.sh --slang-only

# 2. Configure and build (Debug, Release, RelWithDebInfo, Clang, or Sanitizers)
cmake --preset linux-gcc-debug
cmake --build --preset linux-gcc-debug

# 3. Run CPU unit tests (no GPU required)
ctest --test-dir build/linux-gcc-debug -LE vulkan --output-on-failure

# 4. Run Vulkan integration tests (requires Vulkan 1.3 GPU or Mesa Lavapipe)
ctest --test-dir build/linux-gcc-debug -L vulkan --output-on-failure

# 5. Run Benchmarks (Release build recommended)
cmake --preset linux-gcc-release
cmake --build --preset linux-gcc-release
./build/linux-gcc-release/tests/aether_benchmarks

# 6. Run AETHER Sandbox
./build/linux-gcc-release/applications/sandbox/aether_sandbox --benchmark --warmup 1 --duration 3
# Or headless:
./build/linux-gcc-release/applications/sandbox/aether_sandbox --headless --frames 120
```

On Windows (from a Developer PowerShell for VS 2022):
```powershell
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release
ctest --test-dir build/windows-msvc-release --output-on-failure
.\build\windows-msvc-release\applications\sandbox\aether_sandbox.exe
```

## Documentation
- [Architecture Overview](docs/architecture/overview.md)
- [Vulkan RHI & Render Graph](docs/rendering/vulkan_architecture.md)
- [Performance & Benchmark Methodology](docs/performance/methodology.md)
- [Dependencies & Licenses](docs/development/dependencies.md)
- Architecture Decision Records: [ADR-001](docs/architecture/adr_001_cpp23_vulkan13.md), [ADR-002](docs/architecture/adr_002_ecs_sparse_set.md), [ADR-003](docs/architecture/adr_003_pulse_work_stealing.md), [ADR-004](docs/architecture/adr_004_render_graph.md)
