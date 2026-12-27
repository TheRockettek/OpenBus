#!/bin/sh
set -eu

base=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
cd "$base"

cmake --preset desktop -B build/trace-desktop -DCMAKE_BUILD_TYPE=Release -DOPENBUS_ENABLE_TRACING=ON
cmake --build build/trace-desktop --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}" "$@"

mangohud ./build/trace-desktop/omsi-native --benchmark-kowloon
