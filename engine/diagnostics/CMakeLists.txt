add_library(aether_diagnostics STATIC
    src/logger.cpp
)

add_library(aether::diagnostics ALIAS aether_diagnostics)

target_include_directories(aether_diagnostics
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(aether_diagnostics
    PUBLIC
        aether::core
)

aether_configure_target(aether_diagnostics)
