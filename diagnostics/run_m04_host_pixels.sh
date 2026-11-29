#!/bin/sh
# Real EGL/GLES dispatch through Mesa/GLVND; host-only declaration headers.
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
c=app/src/main/cpp
JAVA_HOME=${JAVA_HOME:-/usr/lib/jvm/java-21-openjdk-amd64}
${CXX:-c++} -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -pthread -DIP_REPLAY_TEST -Idiagnostics/test_support -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" -I$c diagnostics/egl_ink_test.cpp "$c/native_bridge.cpp" "$c"/document/*.cpp "$c"/input/*.cpp "$c/stroke/spline.cpp" -l:libEGL.so.1 -l:libGL.so.1 -o "$t/pixels"
export IP_PLAN_TEST=1 EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 MESA_GLES_VERSION_OVERRIDE=2.0
case "${IP_PIXEL_MODE:-both}" in
    both) export IP_RAMP_REFERENCE="$t/ramp.rgba"; IP_EXPECT_MAX=1 "$t/pixels"; IP_EXPECT_MAX=0 MESA_EXTENSION_OVERRIDE=-GL_EXT_blend_minmax "$t/pixels";;
    max) IP_EXPECT_MAX=1 "$t/pixels";;
    fallback) IP_EXPECT_MAX=0 MESA_EXTENSION_OVERRIDE=-GL_EXT_blend_minmax "$t/pixels";;
    *) echo "Invalid IP_PIXEL_MODE" >&2; exit 2;;
esac
