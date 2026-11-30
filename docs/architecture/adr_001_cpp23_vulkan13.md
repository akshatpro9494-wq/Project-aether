# ADR-001: C++23, Vulkan 1.3 Baseline, and Dynamic Loading via Volk

## Context
AETHER targets AAA-grade visual fidelity with minimal CPU overhead, fine-grained hardware control, and cross-platform execution across Windows (MSVC) and Linux (GCC/Clang).

## Decision
- Standardize on **C++23** (`CMAKE_CXX_STANDARD 23`).
- Use **Vulkan 1.3** as the mandatory minimum graphics API baseline, leveraging core `VK_KHR_dynamic_rendering`, `VK_KHR_synchronization2`, and `VK_KHR_timeline_semaphore` without legacy `VkRenderPass` / `VkFramebuffer` boilerplate.
- Detect **Vulkan 1.4** and optional extensions (ray tracing, mesh shaders, descriptor buffers, memory budget) at runtime without requiring them for v0.1 startup.
- Load all Vulkan entry points dynamically via **Volk** instead of linking directly against static loader dispatch stubs.

## Alternatives Considered
1. **Vulkan 1.1 / 1.2 baseline**: Forces legacy `VkRenderPass` / subpass management that complicates dynamic render-graph synthesis.
2. **Vulkan 1.4 mandatory**: Excludes current stable driver baselines (e.g. Vulkan 1.3.239 drivers on Debian 12 / older Windows drivers).
3. **Direct `vulkan-1` static linking**: Adds loader trampoline overhead on every Vulkan call and complicates optional extension function retrieval.

## Reasons for the Decision
Vulkan 1.3 is universally available across modern NVIDIA, AMD, and Intel drivers as well as Mesa Lavapipe for CI validation, while unifying dynamic rendering and Synchronization2 into core. Volk eliminates loader dispatch overhead and cleanly integrates with VMA.

## Trade-offs
- Requires modern toolchains (GCC 12+, Clang 14+/15+, MSVC 19.34+).
- Vulkan 1.3 dynamic rendering shifts barrier responsibility entirely to the engine's render graph.

## Future Implications
Future DirectX 12 support will sit alongside `aether_rhi_vulkan` under `aether_rhi` without leaking Vulkan types into `aether_core` or `aether_ecs`.
