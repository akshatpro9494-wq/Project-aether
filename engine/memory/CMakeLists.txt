add_library(aether_memory STATIC
    src/memory.cpp
)

add_library(aether::memory ALIAS aether_memory)

target_include_directories(aether_memory
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(aether_memory
    PUBLIC
        aether::core
)

aether_configure_target(aether_memory)
