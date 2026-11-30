#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
${CXX:-c++} -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -pthread -Iapp/src/main/cpp diagnostics/m04_native_page_backing_test.cpp -o "$t/native"
"$t/native"
"$t/native" scale
"$t/native" dense

"$t/native" above-legacy
