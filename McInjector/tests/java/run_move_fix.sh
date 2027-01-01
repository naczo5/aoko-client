#!/usr/bin/env bash
# Linux, JDK 25+. Pass one or more Mojmap client classpaths including their libraries.
set -euo pipefail
cd "$(dirname "$0")/../.."
: "${JAVA_HOME:?Set JAVA_HOME to JDK 25 or later}"
: "${1:?Pass a mapped Minecraft client classpath}"
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
"${CXX:-g++}" -std=c++11 -O2 -fPIC -shared -Isrc/main/cpp \
    -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" tests/java/move_fix_jni.cpp -o "$dir/test.so"
"$JAVA_HOME/bin/javac" --release 8 -Xlint:-options -d "$dir" src/main/java/com/aoko/helper/CombatHelper.java
for cp in "$@"; do
    "$JAVA_HOME/bin/javac" -proc:none -cp "$dir:$cp" -d "$dir" tests/java/MoveFixTest.java
    "$JAVA_HOME/bin/java" -ea:MoveFixTest -Xcheck:jni --enable-native-access=ALL-UNNAMED \
        -cp "$dir:$cp" MoveFixTest "$dir/test.so"
done
