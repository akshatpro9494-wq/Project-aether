add_library(aether_rhi INTERFACE)

add_library(aether::rhi ALIAS aether_rhi)

target_include_directories(aether_rhi
    INTERFACE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(aether_rhi
    INTERFACE
        aether::core
        aether::math
        aether::memory
)
