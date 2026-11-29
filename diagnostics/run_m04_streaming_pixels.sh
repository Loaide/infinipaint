#!/bin/sh
# End-to-end desktop fixture: real JNI canonical callback -> bounded ordered
# packet batch -> actual v1 shader coverage with the resident oracle retired.
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
sh diagnostics/run_m04_span_jni.sh "$t/frames"
IP_VIEWPORT_FIXTURE="$t/frames" sh diagnostics/run_m04_host_pixels.sh
