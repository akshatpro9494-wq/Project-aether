# ADR-004: Declarative Render Graph with Synchronization2 Barrier Synthesis

## Context
Manual `vkCmdPipelineBarrier` placement scales poorly once compute, offscreen rasterization, post-processing, and future ray tracing passes interact. Incorrect layout transitions or missing RAW/WAR/WAW hazards cause driver corruption that is difficult to diagnose.

## Decision
Implement `aether::rendergraph` with a two-phase design:
1. **Pure Graph Compiler (`RenderGraphModel`)**:
   - Passes declare typed `RGResourceHandle` reads/writes with `ResourceUsage` (ComputeRead, ComputeWrite, ColorAttachment, DepthAttachment, SampledRead, TransferSrc, TransferDst, Present) and subresource ranges (`baseMip`, `mipCount`, `baseLayer`, `layerCount`).
   - Tracks per-resource state across passes to generate RAW, WAR, and WAW dependency edges without inserting redundant barriers between independent passes.
   - Performs Kahn's topological sort with deterministic tie-breaking and explicit cycle detection (rejecting cyclic or dangling graphs with diagnostics).
   - Computes first-use / last-use pass lifetime intervals for every transient resource to prepare for future v0.2 memory aliasing.
   - Exports Graphviz DOT and JSON representations for inspection.
2. **Vulkan Execution Backend (`RenderGraphExecutor`)**:
   - Allocates transient `VulkanImage` / `VulkanBuffer` resources via `VulkanResourceManager` (or reuses cached transients).
   - Translates compiled pass edges into `VkDependencyInfo` (`VkImageMemoryBarrier2` / `VkBufferMemoryBarrier2`) using Vulkan 1.3 Synchronization2.
   - Preserves imported external resource initial states and guarantees transition to declared final states (e.g. `VK_IMAGE_LAYOUT_PRESENT_SRC_KHR` for swapchain images).

## Alternatives Considered
1. **Static hardcoded pass list**: Insufficient for future PHOTON/ATOM/PRISM passes and cannot validate hazards automatically.
2. **Immediate-mode barriers per draw/dispatch**: Causes redundant pipeline stalls and cannot optimize pass order or resource lifetimes.

## Reasons for the Decision
Separating `RenderGraphModel` from `RenderGraphExecutor` makes all scheduling, cycle detection, subresource conflict validation, and barrier placement 100% unit-testable in headless CI without a GPU, while executing directly on Vulkan 1.3 Synchronization2.

## Trade-offs
- Single graphics queue execution in v0.1 (compute workloads run on the graphics+compute queue). Cross-queue async compute semaphore splitting is deferred to v0.2.
- Overlapping subresource writes within the same pass or conflicting subresource states across unserialized passes are explicitly rejected rather than partially barriered.

## Future Implications
Resource lifetime intervals calculated in v0.1 map directly onto VMA aliasing pools in v0.2, and queue-domain tags can be attached to pass nodes for async compute without rewriting pass declarations.
