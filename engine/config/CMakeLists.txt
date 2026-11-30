add_library(aether_config STATIC
    src/config.cpp
)

add_library(aether::config ALIAS aether_config)

target_include_directories(aether_config
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(aether_config
    PUBLIC
        aether::core
        aether::diagnostics
        tomlplusplus::tomlplusplus
)

aether_configure_target(aether_config)
