#!/usr/bin/env bash
# Build the native Linux game bridges (bridge.so for 1.8.9, bridge_261.so for 1.21/26.x).
set -euo pipefail
cd "$(dirname "$0")"
out="$(realpath -m "${1:-../target/linux-bridge}")"
cmake -S . -B "$out" -DCMAKE_BUILD_TYPE="${CMAKE_BUILD_TYPE:-Release}"
cmake --build "$out" --parallel "${JOBS:-2}"
