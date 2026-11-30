include(FetchContent)

# Keep downloaded third-party dependencies in a shared local cache directory
# so multiple CMake presets reuse cached downloads without re-fetching.
if(NOT DEFINED FETCHCONTENT_BASE_DIR OR FETCHCONTENT_BASE_DIR STREQUAL "")
    set(FETCHCONTENT_BASE_DIR "${CMAKE_SOURCE_DIR}/third_party/cache/deps" CACHE PATH "Shared FetchContent cache" FORCE)
endif()

# Pinned dependency versions & licenses:
#   - volk: vulkan-sdk-1.3.296.0 (MIT)
#   - VulkanMemoryAllocator: v3.1.0 (MIT)
#   - glm: 1.0.1 (Happy Bunny / MIT)
#   - glfw: system >= 3.3 or FetchContent 3.4 (zlib/libpng)
#   - tomlplusplus: v3.4.0 (MIT)
#   - Catch2: v3.7.1 (BSL-1.0)

function(aether_configure_dependencies)
    # 1. toml++ (MIT)
    FetchContent_Declare(
        tomlplusplus
        GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git
        GIT_TAG v3.4.0
        GIT_SHALLOW TRUE
        SYSTEM
    )
    set(TOML_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(TOML_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(TOML_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(tomlplusplus)

    # 2. GLM (Happy Bunny / MIT)
    FetchContent_Declare(
        glm
        GIT_REPOSITORY https://github.com/g-truc/glm.git
        GIT_TAG 1.0.1
        GIT_SHALLOW TRUE
        SYSTEM
    )
    set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLM_ENABLE_CXX_20 ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(glm)

    # 3. Vulkan dependencies (only when Vulkan backend is enabled)
    if(AETHER_ENABLE_VULKAN)
        find_package(Vulkan REQUIRED)

        # Volk (MIT)
        FetchContent_Declare(
            volk
            GIT_REPOSITORY https://github.com/zeux/volk.git
            GIT_TAG vulkan-sdk-1.3.296.0
            GIT_SHALLOW TRUE
            SYSTEM
        )
        if(WIN32)
            set(VOLK_STATIC_DEFINES VK_USE_PLATFORM_WIN32_KHR CACHE STRING "" FORCE)
        elseif(UNIX)
            # We load surface extensions dynamically; Xlib/Wayland extensions are created by GLFW
            set(VOLK_STATIC_DEFINES "" CACHE STRING "" FORCE)
        endif()
        FetchContent_MakeAvailable(volk)

        # VulkanMemoryAllocator (MIT)
        FetchContent_Declare(
            VulkanMemoryAllocator
            GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
            GIT_TAG v3.1.0
            GIT_SHALLOW TRUE
            SYSTEM
        )
        set(VMA_BUILD_DOCUMENTATION OFF CACHE BOOL "" FORCE)
        set(VMA_BUILD_SAMPLE OFF CACHE BOOL "" FORCE)
        FetchContent_MakeAvailable(VulkanMemoryAllocator)
    endif()

    # 4. GLFW (zlib/libpng) - needed by platform windowing
    if(AETHER_ENABLE_PLATFORM_WINDOW)
        find_package(glfw3 3.3 QUIET)
        if(NOT TARGET glfw)
            FetchContent_Declare(
                glfw
                GIT_REPOSITORY https://github.com/glfw/glfw.git
                GIT_TAG 3.4
                GIT_SHALLOW TRUE
            )
            set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
            set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
            set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
            set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
            FetchContent_MakeAvailable(glfw)
        endif()
    endif()

    # 5. Catch2 (BSL-1.0) - linked ONLY by test & benchmark targets
    if(AETHER_BUILD_TESTS OR AETHER_BUILD_BENCHMARKS)
        FetchContent_Declare(
            Catch2
            GIT_REPOSITORY https://github.com/catchorg/Catch2.git
            GIT_TAG v3.7.1
            GIT_SHALLOW TRUE
        )
        set(CATCH_INSTALL_DOCS OFF CACHE BOOL "" FORCE)
        set(CATCH_INSTALL_EXTRAS OFF CACHE BOOL "" FORCE)
        FetchContent_MakeAvailable(Catch2)
        list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
        set(CMAKE_MODULE_PATH "${CMAKE_MODULE_PATH}" PARENT_SCOPE)
    endif()
endfunction()
