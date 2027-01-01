#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
source_file=src/main/java/com/aoko/helper/CombatHelper.java
target=src/main/cpp/jni_core/combat_helper.inc
"${JAVAC:-javac}" --release 8 -g:none -Xlint:all,-options -d "$dir" "$source_file"
{
    echo '// Generated from CombatHelper.java by McInjector/gen_combat_helper.sh.'
    echo 'static const unsigned char kCombatHelperClass[] = {'
    od -An -v -tu1 "$dir/com/aoko/helper/CombatHelper.class" | awk '{printf "   "; for(i=1;i<=NF;i++) printf " %3d,", $i; print ""}'
    echo '};'
} > "$dir/combat_helper.inc"
case "${1:-}" in
    --check) diff --strip-trailing-cr "$target" "$dir/combat_helper.inc" ;;
    "") cp "$dir/combat_helper.inc" "$target" ;;
    *) echo 'Usage: gen_combat_helper.sh [--check]' >&2; exit 2 ;;
esac
