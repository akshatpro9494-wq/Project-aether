add_library(aether_profiling STATIC
    src/profiler.cpp
)

add_library(aether::profiling ALIAS aether_profiling)

target_include_directories(aether_profiling
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(aether_profiling
    PUBLIC
        aether::core
        aether::diagnostics
)

aether_configure_target(aether_profiling)
