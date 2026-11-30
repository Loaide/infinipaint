#!/bin/sh
# Real DocumentDatabase Java writer against host SQLite, not Android runtime.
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
    -I$c -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" diagnostics/m04_canonical_jni_stub.cpp diagnostics/m04_viewport_coordinator_jni.cpp diagnostics/m04_paged_eraser_jni.cpp \
    "$c/tablet/store_jni.cpp" "$c/tablet/span_jni.cpp" "$c"/document/*.cpp "$c"/input/*.cpp "$c/stroke/spline.cpp" -o "$t/libip_tablet.so"
${CXX:-c++} -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -fPIC -shared -Wl,--no-undefined \
    -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" diagnostics/m04_sqlite_java_shim.cpp -lsqlite3 -o "$t/libip_sqlite_test.so"
cp diagnostics/m04_span_jni_test.java "$t/SpanJniHostTest.java"
cp diagnostics/m04_span_sqlite_host_test.java "$t/SpanSqliteHostTest.java"
cp diagnostics/m04_viewport_coordinator_test.java "$t/ViewportCoordinatorTest.java"
cp diagnostics/m04_paged_sqlite_host_test.java "$t/PagedSqliteHostTest.java"
"$JAVA_HOME/bin/javac" --release 17 -Xlint:all -Werror -d "$t" $(find diagnostics/test_support/android_sqlite -name '*.java') \
    app/src/main/java/com/infinipaint/storage/StorePort.java app/src/main/java/com/infinipaint/storage/SpanPort.java \
    app/src/main/java/com/infinipaint/storage/CanonicalSave.java app/src/main/java/com/infinipaint/storage/PagedPort.java app/src/main/java/com/infinipaint/storage/DocumentDatabase.java app/src/main/java/com/infinipaint/storage/VectorScenePort.java app/src/main/java/com/infinipaint/storage/ViewportCoordinator.java "$t/SpanJniHostTest.java" "$t/SpanSqliteHostTest.java" "$t/ViewportCoordinatorTest.java" "$t/PagedSqliteHostTest.java"
if [ "${IP_SPAN_SANITIZE:-0}" = 1 ]; then
    runtime=$($CXX -print-file-name=libclang_rt.asan-x86_64.so)
    # Instrument the native application library, not the JVM or SQLite shim.
    export LD_PRELOAD="$runtime${LD_PRELOAD:+:$LD_PRELOAD}"
    export LD_LIBRARY_PATH="$(dirname "$runtime")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    export ASAN_OPTIONS="detect_leaks=0:halt_on_error=1"
    export UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1"
fi
if [ "${1:-}" = large-vector ]; then
    "$JAVA_HOME/bin/java" -Xcheck:jni -Djava.library.path="$t" -cp "$t" com.infinipaint.storage.SpanSqliteHostTest large-vector
    exit 0
fi
"$JAVA_HOME/bin/java" -Xcheck:jni -Djava.library.path="$t" -cp "$t" com.infinipaint.storage.SpanSqliteHostTest

"$JAVA_HOME/bin/java" -Xcheck:jni -Djava.library.path="$t" -cp "$t" com.infinipaint.storage.ViewportCoordinatorTest

"$JAVA_HOME/bin/java" -Xcheck:jni -Djava.library.path="$t" -cp "$t" com.infinipaint.storage.PagedSqliteHostTest
