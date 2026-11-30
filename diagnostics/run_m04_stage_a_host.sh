#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
c=app/src/main/cpp
j=app/src/main/java/com/infinipaint
JAVA_HOME=${JAVA_HOME:-/usr/lib/jvm/java-21-openjdk-amd64}
san=""
if [ "${IP_STAGE_A_SANITIZE:-0}" = 1 ]; then CXX=${CXX:-clang++};san="-fsanitize=address,undefined -shared-libasan -fno-omit-frame-pointer -g";fi
${CXX:-c++} $san -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -DIP_ORDERED_FRAME_TEST -pthread -fPIC -shared -Wl,--no-undefined -Wl,--wrap=glBufferData,--wrap=glBufferSubData,--wrap=glDrawArrays,--wrap=glDrawElements -Idiagnostics/test_support -I$c -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" diagnostics/m04_stage_a_gl_jni.cpp diagnostics/navigation_calls.cpp "$c/native_bridge.cpp" "$c/tablet/store_jni.cpp" "$c/tablet/span_jni.cpp" "$c"/document/*.cpp "$c"/input/*.cpp "$c/stroke/spline.cpp" -l:libEGL.so.1 -l:libGL.so.1 -o "$t/libip_tablet.so"
${CXX:-c++} -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -fPIC -shared -Wl,--no-undefined -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" diagnostics/m04_sqlite_java_shim.cpp -lsqlite3 -o "$t/libip_sqlite_test.so"
cp diagnostics/m04_stage_a_host_test.java "$t/StageAHostTest.java"
cp diagnostics/m04_editor_store_host_test.java "$t/EditorStoreHostTest.java"
cp diagnostics/m04_stage_b_host_test.java "$t/StageBHostTest.java"
cp diagnostics/NavigationHostTest.java "$t/"
"$JAVA_HOME/bin/javac" --release 17 -Xlint:all -Werror -d "$t" $(find diagnostics/test_support/android_sqlite diagnostics/test_support/android_editor -name '*.java') "$j"/storage/StorePort.java "$j"/storage/SpanPort.java "$j"/storage/CanonicalSave.java "$j"/storage/PagedPort.java "$j"/storage/DocumentDatabase.java "$j"/storage/VectorScenePort.java "$j"/storage/ViewportCoordinator.java "$j"/storage/PagedSession.java "$j/demo/NativeBridge.java" "$j/storage/EditorStore.java" "$t/StageAHostTest.java" "$t/EditorStoreHostTest.java" "$t/StageBHostTest.java"
if [ "${IP_STAGE_A_SANITIZE:-0}" = 1 ]; then runtime=$($CXX -print-file-name=libclang_rt.asan-x86_64.so);export LD_PRELOAD="$runtime${LD_PRELOAD:+:$LD_PRELOAD}" LD_LIBRARY_PATH="$(dirname "$runtime")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1;fi
export EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 MESA_GLES_VERSION_OVERRIDE=2.0
"$JAVA_HOME/bin/javac" --release 17 -Xlint:all -Werror -cp "$t" -d "$t" "$t/NavigationHostTest.java" app/src/androidTest/java/com/infinipaint/storage/NavigationScenario.java
case "${1:-}" in navigation|navigation-suite)
    ${CXX:-c++} -std=c++20 -Wall -Wextra -Wpedantic -Werror -shared -fPIC diagnostics/m04_stage_c_vbo_guard.cpp -ldl -o "$t/vbo_guard.so"
    export LD_PRELOAD="${LD_PRELOAD:+$LD_PRELOAD:}$t/vbo_guard.so"
    ;;
esac
if [ "$#" -gt 0 ]; then
    for mode in ${IP_STAGE_B_MODES:-1 0}; do
        if [ "$mode" = 0 ]; then export MESA_EXTENSION_OVERRIDE=-GL_EXT_blend_minmax;else unset MESA_EXTENSION_OVERRIDE;fi
        if [ "$1" = navigation-suite ]; then
            check(){ IP_EXPECT_MAX=$mode "$JAVA_HOME/bin/java" -Xcheck:jni -Djava.library.path="$t" -Djava.io.tmpdir="$t" -cp "$t" "com.infinipaint.storage.$@"; }
            check NavigationHostTest
            check StageAHostTest
            check EditorStoreHostTest
            check EditorStoreHostTest dense
            check StageBHostTest ordered-split
            check StageBHostTest ordered-production 40961
            check StageBHostTest ordered-mixed-overflow
            check StageBHostTest combined-upload
            check StageBHostTest mixed 1000
            check StageBHostTest ordered-budget
        elif [ "$1" = vector-foundation ] || [ "$1" = vector-foundation-regression ]; then
            IP_EXPECT_MAX=$mode "$JAVA_HOME/bin/java" -Xcheck:jni -Djava.library.path="$t" -Djava.io.tmpdir="$t" -cp "$t" com.infinipaint.storage.StageAHostTest vector-foundation
            if [ "$1" = vector-foundation-regression ]; then
                IP_EXPECT_MAX=$mode "$JAVA_HOME/bin/java" -Xcheck:jni -Djava.library.path="$t" -Djava.io.tmpdir="$t" -cp "$t" com.infinipaint.storage.StageAHostTest
                IP_EXPECT_MAX=$mode "$JAVA_HOME/bin/java" -Xcheck:jni -Djava.library.path="$t" -Djava.io.tmpdir="$t" -cp "$t" com.infinipaint.storage.EditorStoreHostTest
            fi
        elif [ "$1" = navigation ]; then
            IP_EXPECT_MAX=$mode "$JAVA_HOME/bin/java" -Xcheck:jni -Djava.library.path="$t" -Djava.io.tmpdir="$t" -cp "$t" com.infinipaint.storage.NavigationHostTest
        elif [ "$1" = editor-dense ]; then
            IP_EXPECT_MAX=$mode "$JAVA_HOME/bin/java" -Xcheck:jni -Djava.library.path="$t" -Djava.io.tmpdir="$t" -cp "$t" com.infinipaint.storage.EditorStoreHostTest dense
        else
            IP_EXPECT_MAX=$mode "$JAVA_HOME/bin/java" -Xcheck:jni -Djava.library.path="$t" -Djava.io.tmpdir="$t" -cp "$t" com.infinipaint.storage.StageBHostTest "$@"
        fi
    done
    exit 0
fi
IP_EXPECT_MAX=1 "$JAVA_HOME/bin/java" -Xcheck:jni -Djava.library.path="$t" -Djava.io.tmpdir="$t" -cp "$t" com.infinipaint.storage.StageAHostTest
IP_EXPECT_MAX=0 MESA_EXTENSION_OVERRIDE=-GL_EXT_blend_minmax "$JAVA_HOME/bin/java" -Xcheck:jni -Djava.library.path="$t" -Djava.io.tmpdir="$t" -cp "$t" com.infinipaint.storage.StageAHostTest

IP_EXPECT_MAX=1 "$JAVA_HOME/bin/java" -Xcheck:jni -Djava.library.path="$t" -Djava.io.tmpdir="$t" -cp "$t" com.infinipaint.storage.EditorStoreHostTest
