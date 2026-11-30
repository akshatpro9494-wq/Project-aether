# AETHER v0.1 — Performance & Benchmark Methodology

## 1. Timing & Metrics Definitions
- **CPU Frame Time**: Wall-clock `std::chrono::steady_clock` duration of the full frame (`update` + `render_prep` + `graph_compile` + `cmd_record` + `submit_present`).
- **GPU Frame Time**: Measured via Vulkan `VK_QUERY_TYPE_TIMESTAMP` query pairs (`bottom_of_pipe - top_of_pipe` / pass boundaries) scaled by `VkPhysicalDeviceLimits::timestampPeriod`, read back with `frames_in_flight` latency and `VK_QUERY_RESULT_64_BIT` availability check without calling `vkDeviceWaitIdle()` or blocking the GPU.
- **Percentile Metrics**: Computed over all post-warmup measured frames sorted ascending:
  - **Median**: 50th percentile frame time (ms).
  - **p95 / p99 / p99.9**: 95th, 99th, and 99.9th percentile frame times (ms).
  - **1% Low FPS**: `1000.0 / avg_of_worst_1_percent_frame_times_ms` (and **0.1% Low FPS** over the worst 0.1% frames).
- **Bottleneck Attribution**: Compares CPU active work time, GPU pass timestamp time, and total wall-clock frame interval (accounting for VSync presentation wait) to classify frames as CPU-bound, GPU-bound, or presentation/VSync-limited.

## 2. Reproducibility & Honest Reporting Rules
- Software Vulkan drivers (`llvmpipe` / Lavapipe) are strictly labeled as CPU software rasterization and **never** presented as physical GPU performance.
- Every benchmark export (JSON/CSV) embeds OS, CPU model/core count, RAM, GPU name, driver version, Vulkan API version, resolution, VSync state, and `frames_in_flight`.
- Reference hardware target (`Intel Core i7-13700H`, `RTX 4060 Laptop GPU`, `8 GB VRAM`, `16 GB DDR5`, `2560x1440 @ 165 Hz`, `Windows 11 / Arch Linux`) is documented separately from container/CI verification hardware.
