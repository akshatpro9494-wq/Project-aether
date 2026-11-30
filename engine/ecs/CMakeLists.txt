add_library(aether_ecs STATIC
    src/registry.cpp
)

add_library(aether::ecs ALIAS aether_ecs)

target_include_directories(aether_ecs
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(aether_ecs
    PUBLIC
        aether::core
        aether::math
)

aether_configure_target(aether_ecs)
