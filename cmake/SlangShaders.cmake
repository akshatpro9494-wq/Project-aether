find_program(AETHER_SLANGC_EXECUTABLE
    NAMES slangc slangc.exe
    HINTS
        "${CMAKE_SOURCE_DIR}/third_party/cache/slang/bin"
        "$ENV{VULKAN_SDK}/Bin"
        "$ENV{VULKAN_SDK}/bin"
)

if(AETHER_ENABLE_VULKAN AND NOT AETHER_SLANGC_EXECUTABLE)
    message(FATAL_ERROR
        "Slang compiler (slangc) not found. "
        "Place slangc in PATH, VULKAN_SDK, or third_party/cache/slang/bin (via scripts/fetch_dependencies.sh)."
    )
endif()

function(aether_compile_slang_shader)
    set(options "")
    set(oneValueArgs SOURCE ENTRY STAGE OUTPUT TARGET_DEP)
    set(multiValueArgs INCLUDE_DIRS)
    cmake_parse_arguments(SLANG "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})

    get_filename_component(OUTPUT_DIR "${SLANG_OUTPUT}" DIRECTORY)
    file(MAKE_DIRECTORY "${OUTPUT_DIR}")

    set(INCLUDE_ARGS "")
    foreach(DIR ${SLANG_INCLUDE_DIRS})
        list(APPEND INCLUDE_ARGS -I "${DIR}")
    endforeach()

    add_custom_command(
        OUTPUT "${SLANG_OUTPUT}"
        COMMAND "${AETHER_SLANGC_EXECUTABLE}"
            "${SLANG_SOURCE}"
            -target spirv
            -profile spirv_1_5
            -emit-spirv-via-glsl
            -matrix-layout-column-major
            -fvk-use-entrypoint-name
            -entry "${SLANG_ENTRY}"
            -stage "${SLANG_STAGE}"
            ${INCLUDE_ARGS}
            -o "${SLANG_OUTPUT}"
        DEPENDS "${SLANG_SOURCE}"
        COMMENT "Compiling Slang shader ${SLANG_SOURCE} (${SLANG_ENTRY} [${SLANG_STAGE}]) -> ${SLANG_OUTPUT}"
        VERBATIM
    )

    set_property(GLOBAL APPEND PROPERTY AETHER_COMPILED_SHADER_OUTPUTS "${SLANG_OUTPUT}")
endfunction()
