set(AETHER_SHADER_OUT_DIR "${CMAKE_BINARY_DIR}/shaders")

aether_compile_slang_shader(
    SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/field_sim.slang"
    ENTRY cs_main
    STAGE compute
    OUTPUT "${AETHER_SHADER_OUT_DIR}/field_sim.comp.spv"
)

aether_compile_slang_shader(
    SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/geometry.slang"
    ENTRY vs_main
    STAGE vertex
    OUTPUT "${AETHER_SHADER_OUT_DIR}/geometry.vert.spv"
)

aether_compile_slang_shader(
    SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/geometry.slang"
    ENTRY fs_main
    STAGE fragment
    OUTPUT "${AETHER_SHADER_OUT_DIR}/geometry.frag.spv"
)

aether_compile_slang_shader(
    SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/composite.slang"
    ENTRY vs_main
    STAGE vertex
    OUTPUT "${AETHER_SHADER_OUT_DIR}/composite.vert.spv"
)

aether_compile_slang_shader(
    SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/composite.slang"
    ENTRY fs_main
    STAGE fragment
    OUTPUT "${AETHER_SHADER_OUT_DIR}/composite.frag.spv"
)

get_property(AETHER_SHADER_OUTPUTS GLOBAL PROPERTY AETHER_COMPILED_SHADER_OUTPUTS)
add_custom_target(aether_shaders ALL DEPENDS ${AETHER_SHADER_OUTPUTS})
