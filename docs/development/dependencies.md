# Dependencies and Licenses

AETHER v0.1 uses a minimal, audited set of permissively licensed C++ dependencies. Every dependency is version-pinned in `cmake/Dependencies.cmake` and supports local caching under `third_party/cache/` for reproducible offline builds.

| Dependency | Version | License | Purpose | Acquisition |
|---|---|---|---|---|
| **Volk** | `vulkan-sdk-1.3.296.0` | MIT | Dynamic Vulkan 1.3/1.4 meta-loader | CMake FetchContent / `third_party/cache` |
| **VulkanMemoryAllocator (VMA)** | `v3.1.0` | MIT | Sub-allocating Vulkan GPU memory pools | CMake FetchContent / `third_party/cache` |
| **GLM** | `1.0.1` | Happy Bunny / MIT | Vector, matrix, quaternion mathematics | CMake FetchContent / `third_party/cache` |
| **GLFW** | `3.3.8` (system) / `3.4` (fallback) | zlib/libpng | Cross-platform windowing & input | `find_package(glfw3)` or FetchContent |
| **toml++** | `v3.4.0` | MIT | TOML configuration parsing & validation | CMake FetchContent / `third_party/cache` |
| **Catch2** | `v3.7.1` | BSL-1.0 | Automated unit, integration & micro-benchmarks | CMake FetchContent / `third_party/cache` |
| **Slang** | `v2026.23` | Apache-2.0 with LLVM Exception | Slang-to-SPIR-V shader compilation (`slangc`) | Local cache (`third_party/cache/slang`) or `PATH` |

## Build & Package Size Policy
- `Catch2` is linked **only** into test/benchmark executables and excluded from `aether_sandbox` and runtime engine libraries.
- `toml++` and `volk` are header-only or statically compiled into their respective targets without duplicate runtime shared libraries.
- `slangc` is invoked at build time (or offline tool time) to emit `.spv` binaries; shipping builds do not bundle the Slang compiler toolchain or `.slang` source files.
