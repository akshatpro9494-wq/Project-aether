add_library(aether_jobs STATIC
    src/scheduler.cpp
)

add_library(aether::jobs ALIAS aether_jobs)

target_include_directories(aether_jobs
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(aether_jobs
    PUBLIC
        aether::core
        aether::diagnostics
)

find_package(Threads REQUIRED)
target_link_libraries(aether_jobs PRIVATE Threads::Threads)

aether_configure_target(aether_jobs)
