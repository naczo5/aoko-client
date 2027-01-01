#!/usr/bin/env bash
# Compile against the game's Netty 4.0 API. The jar is never bundled.
set -euo pipefail
cd "$(dirname "$0")"
: "${NETTY_JAR:?Set NETTY_JAR to netty-all-4.0.23.Final.jar from Minecraft 1.8.9}"
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
source_file=src/main/java/com/aoko/helper/Backtrack.java
target=src/main/cpp/jni_core/backtrack.inc
"${JAVAC:-javac}" --release 8 -g:none -Xlint:all,-options -cp "$NETTY_JAR" -d "$dir" "$source_file"
{
    echo '// Generated from Backtrack.java by McInjector/gen_backtrack.sh.'
    echo 'static const unsigned char kBacktrackClass[] = {'
    od -An -v -tu1 "$dir/com/aoko/helper/Backtrack.class" | awk '{printf "   "; for(i=1;i<=NF;i++) printf " %3d,", $i; print ""}'
    echo '};'
} > "$dir/backtrack.inc"
case "${1:-}" in
    --check) diff --strip-trailing-cr "$target" "$dir/backtrack.inc" ;;
    "") cp "$dir/backtrack.inc" "$target" ;;
    *) echo 'Usage: gen_backtrack.sh [--check]' >&2; exit 2 ;;
esac
