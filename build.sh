#!/bin/sh
set -eu

base=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
cd "$base"

cmake --preset desktop -DCMAKE_BUILD_TYPE=Release -DOPENBUS_ENABLE_TRACING=OFF
cmake --build --preset desktop --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}" "$@"

mangohud ./build/dev-desktop/omsi-native