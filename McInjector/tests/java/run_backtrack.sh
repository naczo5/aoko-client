#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
bash gen_backtrack.sh --check
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
"${JAVAC:-javac}" --release 8 -Xlint:all,-options -cp "$NETTY_JAR" -d "$dir" \
    src/main/java/com/aoko/helper/Backtrack.java tests/java/BacktrackTest.java
"${JAVA:-java}" -ea:com.aoko.helper... -cp "$dir:$NETTY_JAR" com.aoko.helper.BacktrackTest
if [[ -n "${NETTY_MODERN_CP:-}" ]]; then
    "${JAVA:-java}" -ea:com.aoko.helper... -cp "$dir:$NETTY_MODERN_CP" com.aoko.helper.BacktrackTest
fi
