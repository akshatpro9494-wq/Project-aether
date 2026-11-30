# AETHER v0.1 — Architecture Overview

## 1. Module Boundaries & Dependency Direction

AETHER enforces a strict acyclic module dependency graph. Lower-level modules never depend on higher-level or graphics-specific modules, allowing headless builds, deterministic CPU unit tests, and clean future stripping of development-only modules.

```text
                ┌─────────────────────┐
                │   aether_sandbox    │  (Executable Demo & Benchmark Runner)
                └──────────┬──────────┘
                           │
                ┌──────────▼──────────┐
                │   aether_renderer   │  (Procedural Scene, Compute->Graphics->Present)
                └────┬───────────┬────┘
                     │           │
        ┌────────────▼───┐   ┌───▼────────────────┐
        │ aether_render  │   │     aether_ecs     │  (AETHER World Sparse-Set ECS)
        │     graph      │   └───┬────────────────┘
        └────────┬───────┘       │
                 │               │
        ┌────────▼───────┐       │   ┌────────────────┐
        │ aether_rhi_    │       │   │  aether_jobs   │  (PULSE Work-Stealing)
        │    vulkan      │       │   └───────┬────────┘
        └────────┬───────┘       │           │
                 │               │           │
        ┌────────▼───────┐       │           │   ┌──────────────────┐
        │   aether_rhi   │       │           │   │ aether_profiling │
        └────────┬───────┘       │           │   └────────┬─────────┘
                 │               │           │            │
        ┌────────▼───────────────▼───────────▼────────────▼─────────┐
        │   aether_platform   │   aether_config   │   aether_math   │
        └────────┬────────────┴─────────┬─────────┴────────┬────────┘
                 │                      │                  │
        ┌────────▼──────────────────────▼──────────────────▼────────┐
        │      aether_diagnostics       │       aether_memory       │
        └───────────────────────┬───────┴───────────────┬───────────┘
                                │                       │
                        ┌───────▼───────────────────────▼───────────┐
                        │               aether_core                 │
                        └───────────────────────────────────────────┘
```

### Dependency Rules
1. `aether_core` depends only on the C++23 standard library.
2. `aether_jobs`, `aether_ecs`, `aether_math`, `aether_memory`, `aether_config`, `aether_diagnostics`, and `aether_profiling` have **zero** dependencies on `GLFW`, `Vulkan`, `Volk`, or `VMA`.
3. `aether_rendergraph` separates graph compilation/analysis (`RenderGraphModel`) from Vulkan command recording (`RenderGraphExecutor`), permitting full graph validation tests without a physical GPU.
4. No globally mutable engine singletons: the `Application` / `EngineContext` owns subsystem lifetimes explicitly and tears them down in exact reverse initialization order.

## 2. Engine Lifecycle

Startup proceeds in deterministic phases; any failure rolls back already-initialized subsystems in reverse order:

1. **CLI & Config (`aether_config`)**: Parse TOML config (`config/aether.toml`), apply CLI overrides (`--width`, `--height`, `--headless`, `--vsync`, `--validation`, `--gpu`, `--benchmark`, etc.), validate ranges.
2. **Diagnostics (`aether_diagnostics`)**: Initialize rotating file sink and console sink, configure severity filter.
3. **Memory & Profiling (`aether_memory`, `aether_profiling`)**: Allocate per-frame linear arena and initialize CPU stage profiler.
4. **Job System (`aether_jobs` / PULSE)**: Spawn `worker_threads` worker threads (`logical_cores - 1` when `0`), keeping main thread capacity reserved.
5. **Platform (`aether_platform`)**: Initialize GLFW (unless `headless = true`), create window respecting logical vs framebuffer HiDPI dimensions.
6. **RHI / Vulkan (`aether_rhi_vulkan`)**:
   - Load Volk, create `VkInstance`, attach debug messenger if validation enabled & available.
   - Enumerate and score physical devices (prefer discrete GPU unless `--gpu` selects specific index/name; gracefully report unsupported devices).
   - Create logical device with Vulkan 1.3 baseline (`dynamicRendering`, `synchronization2`, `timelineSemaphore`) plus optional runtime features (`Vulkan 1.4`, `descriptorIndexing`, `bufferDeviceAddress`, ray tracing / mesh shader probes).
   - Initialize VMA allocator, swapchain (if windowed), pipeline cache, and GPU timestamp query pool.
7. **Render Graph & Renderer (`aether_rendergraph`, `aether_renderer`)**: Compile Slang SPIR-V shaders, build pipelines, initialize ECS world entities.
8. **Main Loop**:
   - Poll platform events; handle minimized/zero-extent framebuffers by sleeping (`WaitEventsTimeout`) rather than busy-spinning or recreating zero-size swapchains.
   - Compute clamped `delta_time`; step fixed-timestep accumulator (`fixed_update(fixed_dt)`).
   - Run variable `update(dt)` (ECS updates + PULSE parallel jobs).
   - Reset `FrameArena`, execute `render()`, advance GPU timeline retirement, record CPU/GPU profiling metrics.
9. **Graceful Shutdown**: Wait for device idle only at shutdown, flush deferred resource destruction queue, persist pipeline cache & benchmark report if enabled, destroy subsystems in strict reverse order.

## 3. Memory Ownership & Resource Lifetimes

- **CPU**: Explicit RAII ownership (`std::unique_ptr`, move-only handles, value semantics in contiguous `std::vector` / sparse sets). Frame-transient scratch allocations use `FrameArena` reset at the start of every frame with zero heap churn in steady state.
- **GPU**: Resources are referenced by generation-packed 64-bit handles (`BufferHandle`, `ImageHandle`, `SamplerHandle`, `PipelineHandle`). Destroying a resource enqueues it into a completion-tracked retirement queue tagged with the active graphics queue timeline semaphore value. Actual VMA destruction occurs only after `vkGetSemaphoreCounterValue` confirms GPU completion.

## 4. Planned Future Integration (v0.2+)

- **VAULT & NEXUS**: `aether_rhi_vulkan::ResourceManager` exposes memory budgets (`VK_EXT_memory_budget`) and allocation stats; future NEXUS streaming will issue async transfer-queue staging uploads into generation-tracked handles and evict cold mip/cluster pages via the same retirement queue.
- **PHOTON & SPECTRA**: `VulkanDevice` already probes `VK_KHR_acceleration_structure`, `VK_KHR_ray_tracing_pipeline`, and `VK_KHR_ray_query`. Future RT passes will declare acceleration-structure reads/writes in `RenderGraph`.
- **ATOM**: `VulkanDevice` probes `VK_EXT_mesh_shader` and indirect draw limits; `RenderGraph` lifetime intervals are already computed to enable transient memory aliasing in v0.2.
