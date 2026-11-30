include(Catch)

if(AETHER_BUILD_TESTS)
    add_executable(aether_unit_tests
        unit/test_core_config_math.cpp
        unit/test_jobs.cpp
        unit/test_ecs.cpp
        unit/test_rendergraph.cpp
    )

    target_link_libraries(aether_unit_tests
        PRIVATE
            aether::core
            aether::diagnostics
            aether::memory
            aether::math
            aether::config
            aether::profiling
            aether::jobs
            aether::ecs
            Catch2::Catch2WithMain
    )

    if(AETHER_ENABLE_VULKAN)
        target_link_libraries(aether_unit_tests PRIVATE aether::rendergraph)
    else()
        target_compile_definitions(aether_unit_tests PRIVATE AETHER_NO_VULKAN=1)
    endif()

    aether_configure_target(aether_unit_tests)
    catch_discover_tests(aether_unit_tests TEST_PREFIX "unit.")

    if(AETHER_ENABLE_VULKAN)
        add_executable(aether_integration_tests
            integration/test_vulkan_integration.cpp
        )
        target_link_libraries(aether_integration_tests
            PRIVATE
                aether::core
                aether::diagnostics
                aether::platform
                aether::ecs
                aether::rhi_vulkan
                aether::rendergraph
                aether::renderer
                Catch2::Catch2WithMain
        )
        add_dependencies(aether_integration_tests aether_shaders)
        target_compile_definitions(aether_integration_tests
            PRIVATE
                AETHER_COMPILED_SHADER_DIR="${CMAKE_BINARY_DIR}/shaders"
        )
        aether_configure_target(aether_integration_tests)
        catch_discover_tests(aether_integration_tests TEST_PREFIX "vulkan." PROPERTIES LABELS "vulkan")
    endif()
endif()

if(AETHER_BUILD_BENCHMARKS)
    add_executable(aether_benchmarks
        benchmarks/bench_main.cpp
    )
    target_link_libraries(aether_benchmarks
        PRIVATE
            aether::core
            aether::diagnostics
            aether::platform
            aether::jobs
            aether::ecs
            aether::math
    )
    aether_configure_target(aether_benchmarks)
endif()
