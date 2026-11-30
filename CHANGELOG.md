# Changelog

All notable changes to Project AETHER will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [0.1.0-dev] - 2026-11-30

### Added
- **Core (`aether_core`)**: Engine lifecycle, ordered subsystem startup/shutdown, main loop, delta-time & fixed-timestep accumulator, command-line override parsing, error propagation (`Result<T>`), headless execution, version reporting.
- **Diagnostics (`aether_diagnostics`)**: Multi-sink logging (console + rotating file), severity levels (Trace to Critical), thread/module tags, startup hardware & capability report generator.
- **Configuration (`aether_config`)**: TOML configuration loader and validator with development/release presets and CLI overrides.
- **Platform (`aether_platform`)**: Cross-platform (Linux/Windows) GLFW windowing, high-DPI framebuffer vs logical size tracking, keyboard/mouse input state, fullscreen toggling, high-res timing, CPU/RAM/OS system queries, filesystem paths.
- **Math (`aether_math`)**: Right-handed Y-up metres/radians convention, GLM-backed vectors/matrices/quaternions, Vulkan clip-space reverse-Z perspective & orthographic projections, transform composition.
- **Memory (`aether_memory`)**: Frame-local linear arena allocator (`FrameArena`) and allocation statistics tracking.
- **Profiling (`aether_profiling`)**: CPU frame stage timing, frame statistics (median, p95, p99, p99.9, 1% & 0.1% low FPS, max frame time), CSV/JSON export, benchmark mode runner, Vulkan timestamp query pool helper.
- **Jobs (`aether_jobs` / PULSE)**: Work-stealing multithreaded job scheduler with per-worker Chase-Lev deques, job counters/groups, DAG dependencies, cooperative waiting without starvation, parallel-for, exception propagation, and benchmarks.
- **ECS (`aether_ecs` / AETHER World)**: Sparse-set data-oriented registry, generation-based `EntityId`, multi-component views, non-trivial component lifetime safety, `Transform`, `Tag`, `Camera`, `MeshRenderable` components, and benchmarks.
- **RHI & Vulkan (`aether_rhi_vulkan`)**: Volk dynamic loader, Vulkan 1.3 baseline + runtime Vulkan 1.4 & future ray-tracing/mesh-shader capability discovery, physical device scoring & selection, queue management, Synchronization2, dynamic rendering, timeline semaphores, VMA GPU allocator, generation-based resource handles, completion-tracked deferred destruction, swapchain & frame-in-flight sync, shader/pipeline & disk pipeline cache.
- **Render Graph (`aether_rendergraph`)**: Declarative pass builder, external & transient resources, read/write hazard tracking (RAW/WAR/WAW), topological sort, cycle detection, resource lifetime analysis, Synchronization2 barrier & layout transition synthesis, DOT/JSON graph export.
- **Renderer & Sandbox (`aether_renderer`, `aether_sandbox`)**: Procedural 3D scene with compute-to-graphics render graph pipeline (compute particle/wave field -> offscreen HDR/color+depth render -> swapchain blit/present), ECS-driven transforms, profiling overlay/CLI benchmark mode, resize/VSync/fullscreen handling.
- **Tests, Benchmarks & Docs**: Catch2 unit & integration test suites, job & ECS benchmarks, Slang/GLSL shader pipeline, CMake presets, GitHub Actions CI, architecture docs & ADRs.
