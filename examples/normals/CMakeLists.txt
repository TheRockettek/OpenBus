# Passed through -DOPENBUS_BACKEND_DIR=.../examples/normals.
# Only the public render and SDL interfaces are visible to this provider.
add_library(omsi_graphics normals.cpp)
target_link_libraries(omsi_graphics PUBLIC omsi_render PkgConfig::SDL3)
target_compile_options(omsi_graphics PRIVATE -Wall -Wextra -Wpedantic -Wconversion)

if(BUILD_TESTING)
    add_executable(normals-test test.cpp)
    target_link_libraries(normals-test PRIVATE omsi_graphics)
    add_test(NAME normals COMMAND normals-test)
    set_tests_properties(normals PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")
endif()
