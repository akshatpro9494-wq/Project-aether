# Release Notes — AETHER v0.1.0-dev (Engine Foundation)

## Overview
`v0.1.0-dev` establishes the native C++23 and Vulkan 1.3 foundation for Project AETHER. All core infrastructure, threading, ECS, memory tracking, Vulkan RHI, Synchronization2 render graph, Slang shader compilation, profiling, automated tests, and the procedural sandbox demonstration are implemented and modularly separated.

> **Version Label Policy**: This codebase uses `0.1.0-dev` until mandatory verification gates are executed and passed on at least one physical discrete/integrated GPU (e.g., the primary NVIDIA RTX 4060 Laptop GPU reference system) in addition to Mesa Lavapipe software rasterization.

## Included Modules
- `aether_core`: Engine lifecycle, ordered subsystem init/rollback, fixed-timestep loop, CLI parsing, `Result<T>`.
- `aether_diagnostics`: Multi-sink rotating logger, startup hardware & Vulkan capability report.
- `aether_config`: TOML configuration loader/validator with CLI overrides.
- `aether_memory`: Frame-local `FrameArena` linear allocator.
- `aether_math`: Right-handed Y-up metres/radians math, Vulkan Reverse-Z projections.
- `aether_profiling`: CPU stage timing, percentile frame stats (median, p95, p99, p99.9, 1% & 0.1% low FPS), JSON/CSV export.
- `aether_platform`: Cross-platform GLFW windowing (HiDPI, fullscreen, minimize pause, input) + Linux/Windows system queries + headless mode.
- `aether_jobs` (**PULSE**): Work-stealing scheduler with Chase-Lev deques, DAG dependencies, cooperative waiting, `parallel_for`, and idle sleep.
- `aether_ecs` (**AETHER World**): Paged sparse-set ECS with 64-bit generation handles and multi-component queries.
- `aether_rhi` & `aether_rhi_vulkan`: Volk dynamic loading, Vulkan 1.3 baseline + runtime 1.4/RT/Mesh probes, VMA allocator, timeline-semaphore deferred destruction, swapchain with per-image presentation semaphores, disk pipeline cache, Vulkan timestamp profiler.
- `aether_rendergraph`: Declarative pass builder, RAW/WAR/WAW hazard analysis, cycle detection, lifetime intervals, Synchronization2 barrier synthesis, DOT/JSON export.
- `aether_renderer` & `aether_sandbox`: Slang-to-SPIR-V Compute -> Geometry -> Composite demonstration.

## Known Limitations in v0.1.0-dev
1. **Single-Queue Execution**: RenderGraph executes compute and graphics passes on the primary graphics+compute queue; dedicated async compute and transfer queue overlap are probed at startup but deferred to v0.2.
2. **Physical Memory Aliasing**: RenderGraph computes transient resource lifetime intervals (`[first_pass, last_pass]`), while actual VMA transient heap aliasing is deferred to v0.2.
3. **Ray Tracing & Virtualized Geometry**: `VK_KHR_acceleration_structure`, `VK_KHR_ray_tracing_pipeline`, `VK_KHR_ray_query`, and `VK_EXT_mesh_shader` are discovered and reported at startup, but PHOTON, SPECTRA, and ATOM remain intentionally unimplemented per v0.1 scope.
4. **Windows Verification**: CMake presets and CI workflow are provided for Windows MSVC; physical Windows 11 execution requires running on a Windows host.

## Recommended v0.2 Implementation Plan
1. **Transient Resource Memory Aliasing**: Map RenderGraph lifetime intervals onto VMA aliasing pools to cut transient render-target VRAM usage.
2. **Async Compute & Dedicated Transfer Queue**: Schedule independent compute passes and **NEXUS** staging uploads onto dedicated queues with timeline semaphore cross-queue sync.
3. **VAULT & NEXUS Foundations**: Chunked compressed asset container format with BLAKE3/SHA256 deduplication and async streaming residency manager.
4. **Scene & PBR Foundation**: Hierarchical scene transforms, glTF mesh/texture ingestion, bindless descriptor indexing table, and basic physically based shading.
5. **Physical GPU Verification Gate**: Run full validation + benchmark suite on NVIDIA RTX 4060 Laptop GPU (Windows 11 & Arch Linux) to promote `0.1.0-dev` -> `0.1.0`.
