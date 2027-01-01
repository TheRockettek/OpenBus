#!/bin/sh
set -eu

base=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
cd "$base"

cmake --preset desktop -B build/trace-desktop -DCMAKE_BUILD_TYPE=Release -DOPENBUS_ENABLE_TRACING=ON
cmake --build build/trace-desktop --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}" "$@"

# Use the Vulkan layer directly. MangoHud 0.8.4 can crash on Wayland exit.
if [ -z "${WAYLAND_DISPLAY:-}" ] || [ "${SDL_VIDEO_DRIVER:-}" = x11 ]; then
    export MANGOHUD="${MANGOHUD:-1}"
fi
exec ./build/trace-desktop/omsi-native --benchmark-kowloon
