#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
c=app/src/main/cpp
JAVA_HOME=${JAVA_HOME:-/usr/lib/jvm/java-21-openjdk-amd64}
san=""
if [ "${IP_SPAN_SANITIZE:-0}" = 1 ]; then
    CXX=${CXX:-clang++}
    san="-fsanitize=address,undefined -shared-libasan -fno-omit-frame-pointer -g"
fi
${CXX:-c++} $san -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -pthread -fPIC -shared -Wl,--no-undefined \
    -I$c -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" diagnostics/m04_canonical_jni_stub.cpp \
    "$c/tablet/store_jni.cpp" "$c/tablet/span_jni.cpp" "$c"/document/*.cpp "$c"/input/*.cpp "$c/stroke/spline.cpp" -o "$t/libip_tablet.so"
"$JAVA_HOME/bin/javac" --release 17 -Xlint:all -Werror -d "$t" app/src/main/java/com/infinipaint/storage/StorePort.java app/src/main/java/com/infinipaint/storage/SpanPort.java diagnostics/m04_span_jni_test.java
if [ "${IP_SPAN_SANITIZE:-0}" = 1 ]; then
    runtime=$($CXX -print-file-name=libclang_rt.asan-x86_64.so)
    # JVM allocates process-lifetime objects outside the test library; this
    # campaign verifies native bounds/UB, not whole-JVM leak freedom.
    export LD_PRELOAD="$runtime${LD_PRELOAD:+:$LD_PRELOAD}"
    export LD_LIBRARY_PATH="$(dirname "$runtime")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    export ASAN_OPTIONS="detect_leaks=0:halt_on_error=1"
    export UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1"
fi
"$JAVA_HOME/bin/java" -Xcheck:jni -Djava.library.path="$t" -cp "$t" com.infinipaint.storage.SpanJniHostTest "$@"
