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
set(openbus_packet_bits 18)
set(draw_shader "${CMAKE_CURRENT_BINARY_DIR}/draw.comp.h")
add_custom_command(OUTPUT "${draw_shader}"
    COMMAND "${OPENBUS_GLSLANG_VALIDATOR}" -V "-DOPENBUS_PACKET_BITS=${openbus_packet_bits}" --vn draw_comp -o "${draw_shader}"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/draw.comp"
    DEPENDS shaders/draw.comp shaders/surface.glsl VERBATIM)
set(shader_headers "${draw_shader}")
set(openbus_texture_slots 512)
foreach(program surface shadow sky stars particle flare weather overlay ui_mesh fsr motion temporal_inputs post meter smaa_edges smaa_weights smaa_blend indirect_surface indirect_shadow enhanced_surface enhanced_indirect_surface enhanced_sky enhanced_weather enhanced_overlay)
    foreach(stage vert frag)
        string(REGEX REPLACE "^enhanced_" "" base_program "${program}")
        string(REGEX REPLACE "^indirect_" "" base "${base_program}")
        set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${base}.${stage}")
        set(definitions)
        if(program MATCHES "^enhanced_")
            list(APPEND definitions -DOPENBUS_ENHANCED=1)
        endif()
        if(base_program MATCHES "^indirect_")
            list(APPEND definitions --target-env vulkan1.1 "-DOPENBUS_TEXTURE_SLOTS=${openbus_texture_slots}")
            if(base_program STREQUAL "indirect_surface")
                list(APPEND definitions "-DOPENBUS_PACKET_BITS=${openbus_packet_bits}")
            endif()
            if(stage STREQUAL "vert")
                list(APPEND definitions -DOPENBUS_VERTEX=1)
            endif()
        endif()
        set(header "${CMAKE_CURRENT_BINARY_DIR}/${program}.${stage}.h")
        add_custom_command(OUTPUT "${header}"
            COMMAND "${OPENBUS_GLSLANG_VALIDATOR}" -V ${definitions} --vn "${program}_${stage}"
                    --depfile "${header}.d" -o "${header}" "${source}"
            DEPENDS "${source}" DEPFILE "${header}.d" VERBATIM)
        list(APPEND shader_headers "${header}")
    endforeach()
endforeach()

configure_file("${CMAKE_CURRENT_SOURCE_DIR}/shaders/fsr1/LICENSE.txt"
    "${CMAKE_BINARY_DIR}/fsr-licenses/LICENSE.txt" COPYONLY)
install(DIRECTORY "${CMAKE_BINARY_DIR}/fsr-licenses" DESTINATION "${CMAKE_INSTALL_DOCDIR}")

configure_file("${CMAKE_CURRENT_SOURCE_DIR}/shaders/smaa/LICENSE.txt"
    "${CMAKE_BINARY_DIR}/smaa-licenses/LICENSE.txt" COPYONLY)
install(DIRECTORY "${CMAKE_BINARY_DIR}/smaa-licenses" DESTINATION "${CMAKE_INSTALL_DOCDIR}")

add_library(omsi_graphics smaa.cpp device.cpp resources.cpp pipelines.cpp context.cpp indirect.cpp dlss.cpp fsr3.cpp xess.cpp
    ../../platform/diligent_desktop.cpp ${shader_headers})
target_compile_definitions(omsi_graphics PRIVATE OPENBUS_TEXTURE_SLOTS=${openbus_texture_slots}
    OPENBUS_PACKET_BITS=${openbus_packet_bits})
target_include_directories(omsi_graphics PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(omsi_graphics PUBLIC omsi_render PkgConfig::SDL3
    PRIVATE PkgConfig::DESKTOP Threads::Threads Diligent-GraphicsEngineVk-static Diligent-Common
    Vulkan::Headers volk::volk)
# Treat dependency interface headers as external when compiling our provider.
# Diligent's own compilation still retains its upstream diagnostics.
target_include_directories(omsi_graphics SYSTEM PRIVATE
    "$<TARGET_PROPERTY:Vulkan::Headers,INTERFACE_INCLUDE_DIRECTORIES>"
    "$<TARGET_PROPERTY:volk::volk,INTERFACE_INCLUDE_DIRECTORIES>"
    "$<TARGET_PROPERTY:Diligent-GraphicsEngineVk-static,INTERFACE_INCLUDE_DIRECTORIES>"
    "$<TARGET_PROPERTY:Diligent-Common,INTERFACE_INCLUDE_DIRECTORIES>")

set(OPENBUS_DLSS_SDK "" CACHE PATH "Optional local NVIDIA DLSS SDK root (Windows x64)")
if(OPENBUS_DLSS_SDK)
    if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "The provided DLSS SDK integration targets Windows x64")
    endif()
    target_compile_definitions(omsi_graphics PRIVATE OPENBUS_DLSS=1)
    target_include_directories(omsi_graphics SYSTEM PRIVATE "${OPENBUS_DLSS_SDK}/include")
    target_link_libraries(omsi_graphics PRIVATE "${OPENBUS_DLSS_SDK}/lib/Windows_x86_64/x64/nvsdk_ngx_d.lib")
    configure_file("${OPENBUS_DLSS_SDK}/lib/Windows_x86_64/rel/nvngx_dlss.dll" "${CMAKE_BINARY_DIR}/nvngx_dlss.dll" COPYONLY)
    configure_file("${OPENBUS_DLSS_SDK}/lib/Windows_x86_64/rel/nvngx_dlssg.dll" "${CMAKE_BINARY_DIR}/nvngx_dlssg.dll" COPYONLY)
    configure_file("${OPENBUS_DLSS_SDK}/LICENSE.txt" "${CMAKE_BINARY_DIR}/dlss-licenses/LICENSE.txt" COPYONLY)
endif()

set(OPENBUS_FSR3_SDK "" CACHE PATH "Optional local AMD FidelityFX SDK 1.1.4 root (Windows x64)")
if(OPENBUS_FSR3_SDK)
    if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "The provided FSR 3 SDK integration targets Windows x64")
    endif()
    target_compile_definitions(omsi_graphics PRIVATE OPENBUS_FSR3=1)
    target_include_directories(omsi_graphics SYSTEM PRIVATE "${OPENBUS_FSR3_SDK}/ffx-api/include")
    configure_file("${OPENBUS_FSR3_SDK}/PrebuiltSignedDLL/amd_fidelityfx_vk.dll" "${CMAKE_BINARY_DIR}/amd_fidelityfx_vk.dll" COPYONLY)
    configure_file("${OPENBUS_FSR3_SDK}/LICENSE.txt" "${CMAKE_BINARY_DIR}/fsr3-licenses/LICENSE.txt" COPYONLY)
endif()

set(OPENBUS_XESS_SDK "" CACHE PATH "Optional local Intel XeSS SDK 3.0.2 root (Windows x64)")
if(OPENBUS_XESS_SDK)
    if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "The provided XeSS SDK integration targets Windows x64")
    endif()
    target_compile_definitions(omsi_graphics PRIVATE OPENBUS_XESS=1)
    target_include_directories(omsi_graphics SYSTEM PRIVATE "${OPENBUS_XESS_SDK}/inc")
    configure_file("${OPENBUS_XESS_SDK}/bin/libxess.dll" "${CMAKE_BINARY_DIR}/libxess.dll" COPYONLY)
    configure_file("${OPENBUS_XESS_SDK}/LICENSE.txt" "${CMAKE_BINARY_DIR}/xess-licenses/LICENSE.txt" COPYONLY)
endif()
