#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
bash gen_combat_helper.sh --check
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
"${JAVAC:-javac}" --release 8 -Xlint:all,-options -d "$dir" \
    src/main/java/com/aoko/helper/CombatHelper.java tests/java/CombatHelperTest.java
"${JAVA:-java}" -ea -cp "$dir" com.aoko.helper.CombatHelperTest
