add_library(aether_platform STATIC
    src/platform.cpp
)

add_library(aether::platform ALIAS aether_platform)

target_include_directories(aether_platform
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(aether_platform
    PUBLIC
        aether::core
        aether::diagnostics
)

if(AETHER_ENABLE_PLATFORM_WINDOW)
    target_compile_definitions(aether_platform PUBLIC AETHER_HAS_GLFW=1)
    target_link_libraries(aether_platform PUBLIC glfw)
else()
    target_compile_definitions(aether_platform PUBLIC AETHER_HAS_GLFW=0)
endif()

aether_configure_target(aether_platform)
