include(FetchContent)

function(openbus_diligent_core)
    # DiligentCore API256021. Use the same immutable gitlinks as upstream.
    # Only the Vulkan engine and SPIR-V reflection are needed at runtime.
    foreach(feature OPENGL DIRECT3D11 DIRECT3D12 WEBGPU HLSL GLSLANG ARCHIVER SUPER_RESOLUTION)
        set(DILIGENT_NO_${feature} ON)
    endforeach()
    set(DILIGENT_BUILD_TESTS OFF)
    set(DILIGENT_INSTALL_CORE OFF)
    set(CMAKE_CXX_STANDARD 20) # Keep the dependency independent of OpenBus's language mode.
    set(exclude)
    if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.28)
        set(exclude EXCLUDE_FROM_ALL)
    endif()
    FetchContent_Declare(DiligentCore
        GIT_REPOSITORY https://github.com/DiligentGraphics/DiligentCore.git
        GIT_TAG 3a8e287ec364f6899b1b4210319cb81040d32def
        GIT_SUBMODULES ThirdParty/Vulkan-Headers ThirdParty/volk ThirdParty/xxHash
                       ThirdParty/SPIRV-Headers ThirdParty/SPIRV-Cross
        GIT_SUBMODULES_RECURSE FALSE
        GIT_CONFIG submodule.fetchJobs=4
        ${exclude})
    if(CMAKE_VERSION VERSION_LESS 3.28)
        FetchContent_GetProperties(DiligentCore)
        if(NOT diligentcore_POPULATED)
            FetchContent_Populate(DiligentCore)
            add_subdirectory("${diligentcore_SOURCE_DIR}" "${diligentcore_BINARY_DIR}" EXCLUDE_FROM_ALL)
        endif()
    else()
        FetchContent_MakeAvailable(DiligentCore)
    endif()

    # Forward the upstream Clang warning list in order. clang-cl appends
    # /clang: arguments after its own options, so forwarding -Wall alone
    # would override the upstream warning exclusions. Ninja handles jobs.
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        get_target_property(diligent_warnings Diligent-BuildSettings INTERFACE_COMPILE_OPTIONS)
        list(REMOVE_ITEM diligent_warnings /MP)
        string(REGEX REPLACE "(^|[;:])-W" "\\1/clang:-W" diligent_warnings "${diligent_warnings}")
        set_property(TARGET Diligent-BuildSettings PROPERTY INTERFACE_COMPILE_OPTIONS "${diligent_warnings}")
    endif()

    # API256021 clears each acquired swap image once. Its UNDEFINED layout
    # transition can run before the default COLOR_OUTPUT | TRANSFER wait.
    # Cover that initial barrier too. Patch a build-local copy so shared,
    # read-only source overrides and subsequent configures remain untouched.
    set(vk_target Diligent-GraphicsEngineVk-static)
    get_target_property(vk_dir ${vk_target} SOURCE_DIR)
    get_target_property(vk_sources ${vk_target} SOURCES)
    set(swap_source src/SwapChainVkImpl.cpp)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${vk_dir}/${swap_source}")
    file(READ "${vk_dir}/${swap_source}" swap_code)
    string(REPLACE "AddWaitSemaphore(ImageAcquiredSemaphore, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT)"
                   "AddWaitSemaphore(ImageAcquiredSemaphore, m_SwapChainImagesInitialized[m_BackBufferIndex] ? VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT)"
                   fixed_swap_code "${swap_code}")
    if(swap_code STREQUAL fixed_swap_code OR NOT swap_source IN_LIST vk_sources)
        message(FATAL_ERROR "Review DiligentCore Vulkan acquisition synchronization before upgrading")
    endif()
    # A queue can support graphics but not this display (e.g. X11 without
    # DRI3). The constructor throws before the swap chain destructor can run.
    set(unsupported "if (!PhysicalDevice.CheckPresentSupport(QueueFamilyIndex, m_VkSurface))\n        {")
    string(REPLACE "${unsupported}"
                   "${unsupported}\n            vkDestroySurfaceKHR(m_Instance->GetVkInstance(), m_VkSurface, nullptr);\n            m_VkSurface = VK_NULL_HANDLE;"
                   swap_code "${fixed_swap_code}")
    if(swap_code STREQUAL fixed_swap_code)
        message(FATAL_ERROR "Review DiligentCore Vulkan surface cleanup before upgrading")
    endif()
    set(swap_copy "${diligentcore_BINARY_DIR}/OpenBusSwapChainVkImpl.cpp")
    file(CONFIGURE OUTPUT "${swap_copy}" CONTENT "@swap_code@" @ONLY)
    list(REMOVE_ITEM vk_sources "${swap_source}")
    set_property(TARGET ${vk_target} PROPERTY SOURCES ${vk_sources} "${swap_copy}")

    # The engine is linked statically. Stage notices for both CMake install
    # and the portable Windows ZIP, without installing engine SDK artifacts.
    set(notices "${CMAKE_BINARY_DIR}/diligent-licenses")
    foreach(file License.txt ThirdParty/volk/LICENSE.md ThirdParty/xxHash/LICENSE
                 ThirdParty/SPIRV-Headers/LICENSE ThirdParty/SPIRV-Cross/LICENSE
                 ThirdParty/Vulkan-Headers/LICENSE.md
                 ThirdParty/Vulkan-Headers/LICENSES/Apache-2.0.txt
                 ThirdParty/Vulkan-Headers/LICENSES/MIT.txt
                 ThirdParty/DirectXShaderCompiler/LICENSE.TXT
                 ThirdParty/DirectXShaderCompiler/ThirdPartyNotices.txt
                 ThirdParty/stb/stb_image_write_license.txt ThirdParty/stb/stb_image_license.txt)
        configure_file("${diligentcore_SOURCE_DIR}/${file}" "${notices}/${file}" COPYONLY)
    endforeach()
    install(DIRECTORY "${notices}" DESTINATION "${CMAKE_INSTALL_DOCDIR}")
endfunction()
