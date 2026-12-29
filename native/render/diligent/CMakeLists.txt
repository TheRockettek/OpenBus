# Build shaders once with a host tool (also when cross compiling). The executable
# contains the bytecode, including the resource names required by reflection.
set(glslang_vcpkg_hints)
if(VCPKG_INSTALLED_DIR)
    if(VCPKG_HOST_TRIPLET)
        list(APPEND glslang_vcpkg_hints "${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/tools/glslang")
    elseif(NOT CMAKE_CROSSCOMPILING AND VCPKG_TARGET_TRIPLET)
        list(APPEND glslang_vcpkg_hints "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools/glslang")
    endif()
endif()
find_program(OPENBUS_GLSLANG_VALIDATOR NAMES glslangValidator glslang HINTS ${glslang_vcpkg_hints})
if(NOT OPENBUS_GLSLANG_VALIDATOR)
    message(FATAL_ERROR "A host glslangValidator is required to compile shaders. With vcpkg, install glslang[tools] for the host triplet, or set OPENBUS_GLSLANG_VALIDATOR to the executable path.")
endif()
set(shader_headers)
foreach(program surface shadow sky stars particle flare weather overlay)
    foreach(stage vert frag)
        set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${program}.${stage}")
        set(header "${CMAKE_CURRENT_BINARY_DIR}/${program}.${stage}.h")
        add_custom_command(OUTPUT "${header}"
            COMMAND "${OPENBUS_GLSLANG_VALIDATOR}" -V --vn "${program}_${stage}"
                    --depfile "${header}.d" -o "${header}" "${source}"
            DEPENDS "${source}" DEPFILE "${header}.d" VERBATIM)
        list(APPEND shader_headers "${header}")
    endforeach()
endforeach()

add_library(omsi_graphics device.cpp resources.cpp pipelines.cpp context.cpp
    ../../platform/diligent_desktop.cpp ${shader_headers})
target_include_directories(omsi_graphics PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(omsi_graphics PUBLIC omsi_render PkgConfig::SDL3
    PRIVATE PkgConfig::DESKTOP Threads::Threads Diligent-GraphicsEngineVk-static Diligent-Common)
# Treat dependency interface headers as external when compiling our provider.
# Diligent's own compilation still retains its upstream diagnostics.
target_include_directories(omsi_graphics SYSTEM PRIVATE
    "$<TARGET_PROPERTY:Diligent-GraphicsEngineVk-static,INTERFACE_INCLUDE_DIRECTORIES>"
    "$<TARGET_PROPERTY:Diligent-Common,INTERFACE_INCLUDE_DIRECTORIES>")
