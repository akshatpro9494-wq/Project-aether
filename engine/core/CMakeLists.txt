add_library(aether_core STATIC
    src/core.cpp
)

add_library(aether::core ALIAS aether_core)

target_include_directories(aether_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

aether_configure_target(aether_core)
