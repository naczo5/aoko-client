#!/usr/bin/env bash
# Stage a self-contained Aoko application directory (system GTK/WebKit required).
set -euo pipefail
cd "$(dirname "$0")/.."
profile="${1:-release}"
case "$profile" in
    release) args=(--release);;
    debug) args=(); export CMAKE_BUILD_TYPE=Debug;;
    *) echo "Usage: $0 [debug|release]" >&2; exit 2;;
esac

build=$(realpath -m "${AOKO_LINUX_BUILD:-$PWD/target/linux-bridge}")
out="$PWD/dist/Aoko-Linux"
McInjector/build_linux.sh "$build"
npm --prefix ui run build
cargo build -p aoko-tauri --bin aoko-tauri --features custom-protocol "${args[@]}"
target=$(cargo metadata --no-deps --format-version 1 | node -p 'JSON.parse(require("fs").readFileSync(0)).target_directory')
mkdir -p "$out"
install -m755 "$target/$profile/aoko-tauri" "$out/Aoko"
install -m644 "$build"/{bridge.so,bridge_261.so} \
    McInjector/assets/Manrope-{Medium.ttf,OFL.md} McInjector/src/main/cpp/linux_compat/NOTICE.md \
    LICENSE THIRD_PARTY_NOTICES.md docs/linux.md "$out/"
printf 'Application: %s/Aoko\n' "$out"
