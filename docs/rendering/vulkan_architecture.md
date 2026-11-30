# AETHER Vulkan RHI & Render Graph Architecture

## 1. Device Selection & Capability Negotiation
`VulkanDevice` enumerates all `VkPhysicalDevice` instances and scores them:
- **Mandatory Baseline (Vulkan 1.3)**:
  - `apiVersion >= VK_API_VERSION_1_3`
  - Graphics + Compute queue family (and present capability when not headless)
  - Core 1.3 features: `dynamicRendering`, `synchronization2`, `timelineSemaphore`
- **Scoring**:
  - Discrete GPU (`+10000`), Integrated GPU (`+1000`), Virtual GPU (`+200`), CPU/llvmpipe (`+50`)
  - Dedicated device-local VRAM size bonus
  - Explicit override via `[renderer].preferred_gpu` or `--gpu <name|index>`
- **Optional & Future Capabilities Probed at Startup**:
  - Runtime Vulkan 1.4 (`VK_API_VERSION_1_4`)
  - Descriptor indexing (`VK_EXT_descriptor_indexing` / Vulkan 1.2 core features)
  - Buffer device address (`bufferDeviceAddress`)
  - Dedicated compute & transfer queue families
  - `VK_EXT_memory_budget`
  - `VK_KHR_acceleration_structure`, `VK_KHR_ray_tracing_pipeline`, `VK_KHR_ray_query`
  - `VK_EXT_mesh_shader`, `VK_EXT_descriptor_buffer`, `VK_KHR_fragment_shading_rate`

Unsupported optional extensions are never requested on `vkCreateDevice`.

## 2. Frame Synchronization & Swapchain
- Default `frames_in_flight = 2` (configurable).
- Per-frame resources (`FrameSync`): command pool, primary command buffer, `in_flight` fence, `image_available` semaphore.
- **Per-swapchain-image `render_finished` semaphore**: Indexed by the acquired swapchain `image_index` (not `frame_index`) so a submission fence on frame `N` never prematurely recycles a presentation semaphore still held by the presentation engine for an older image.
- Separate graphics and presentation queue families are handled automatically via `VK_SHARING_MODE_CONCURRENT` or queue-family ownership transfer barriers when needed.
- Minimized or `0x0` framebuffers pause rendering cleanly without recreating zero-sized swapchains or busy-looping.

## 3. Resource Management & Deferred Destruction
- All GPU buffers, images, image views, samplers, and pipelines are owned by `VulkanResourceManager` and exposed via 64-bit generation-tracked handles (`index | generation`).
- VMA sub-allocates device-local and host-visible memory blocks; non-coherent memory is flushed/invalidated automatically when required.
- A dedicated graphics-queue timeline semaphore (`retirement_timeline_`) advances on every submitted command buffer (`signal_value`).
- Destroying a handle moves the underlying `VkBuffer`/`VkImage`/`VmaAllocation` into `pending_retirements_` tagged with the current submission timeline value; `collect_garbage()` queries `vkGetSemaphoreCounterValue` and destroys entries only once `completed_value >= entry.retire_value`.

## 4. Render Graph & Barrier Synthesis
- Passes declare `read()` and `write()` operations with `ResourceUsage` and `SubresourceRange`.
- `RenderGraphCompiler` resolves RAW, WAR, and WAW edges, runs Kahn's topological sort, detects cycles, validates subresource compatibility, computes lifetime intervals (`[first_pass, last_pass]`), and emits `VkImageMemoryBarrier2` / `VkBufferMemoryBarrier2` via `vkCmdPipelineBarrier2`.

## 5. Shader Compilation & Pipeline Cache
- Slang shaders (`shaders/*.slang`) are compiled to SPIR-V 1.5 at build time by `slangc` (with explicit diagnostic propagation on failure and no silent fallback shaders).
- `VulkanPipelineCache` stores `VkPipelineCache` blobs on disk with a binary header encoding `vendorID`, `deviceID`, and `pipelineCacheUUID`; mismatched caches are cleanly discarded and regenerated.

## 6. Future Ray Tracing & Virtualized Geometry Integration
- **PHOTON & SPECTRA**: Will register AS-build and ray-dispatch passes in `RenderGraph` using `ResourceUsage::AccelerationStructureRead/Write` and query `bufferDeviceAddress` from `VulkanResourceManager`.
- **ATOM**: Will consume `VK_EXT_mesh_shader` and indirect draw buffers through `RenderGraph` transient buffer aliasing enabled by v0.1's resource lifetime intervals.
