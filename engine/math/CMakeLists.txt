add_library(aether_math STATIC
    src/math.cpp
)

add_library(aether::math ALIAS aether_math)

target_include_directories(aether_math
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_definitions(aether_math
    PUBLIC
        GLM_FORCE_RADIANS
        GLM_FORCE_DEPTH_ZERO_TO_ONE
        GLM_ENABLE_EXPERIMENTAL
)

target_link_libraries(aether_math
    PUBLIC
        aether::core
        glm::glm
)

aether_configure_target(aether_math)
