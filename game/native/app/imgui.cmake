include(FetchContent)

function(openbus_imgui_backend)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    FetchContent_Declare(imgui
        URL https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.92.7
        URL_HASH SHA512=4f9ea15689b6ad02286744c8917ac6b6f3b1c47c86691f357f01b8ecb84130eaab90cb1931a09d457cfd0c965c95e8fe66418350e839561af7818973f82180a1)
    FetchContent_MakeAvailable(imgui)
    # The panels are passive. Keep input, cursor and window ownership in
    # OpenBus and submit geometry through the built-in render provider.
    add_library(openbus_imgui STATIC
        "${imgui_SOURCE_DIR}/imgui.cpp"
        "${imgui_SOURCE_DIR}/imgui_draw.cpp"
        "${imgui_SOURCE_DIR}/imgui_tables.cpp"
        "${imgui_SOURCE_DIR}/imgui_widgets.cpp")
    target_include_directories(openbus_imgui SYSTEM PUBLIC "${imgui_SOURCE_DIR}")
    set_target_properties(openbus_imgui PROPERTIES POSITION_INDEPENDENT_CODE ON)
    set(notices "${CMAKE_BINARY_DIR}/imgui-licenses")
    configure_file("${imgui_SOURCE_DIR}/LICENSE.txt" "${notices}/LICENSE.txt" COPYONLY)
    install(DIRECTORY "${notices}" DESTINATION "${CMAKE_INSTALL_DOCDIR}")
endfunction()
