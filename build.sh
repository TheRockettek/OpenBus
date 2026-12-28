#!/bin/sh
set -eu

base=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
cd "$base"

cmake --preset desktop -DCMAKE_BUILD_TYPE=Release -DOPENBUS_ENABLE_TRACING=OFF
cmake --build --preset desktop --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}" "$@"

# Use the Vulkan layer directly. MangoHud 0.8.4 can crash on Wayland exit.
if [ -z "${WAYLAND_DISPLAY:-}" ] || [ "${SDL_VIDEO_DRIVER:-}" = x11 ]; then
    export MANGOHUD="${MANGOHUD:-1}"
fi
exec ./build/dev-desktop/omsi-native
