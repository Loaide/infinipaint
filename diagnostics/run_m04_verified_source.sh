#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
c=app/src/main/cpp
${CXX:-c++} -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -pthread -I$c diagnostics/m04_verified_source_test.cpp "$c/document/document.cpp" "$c/document/codec.cpp" "$c"/input/*.cpp "$c/stroke/spline.cpp" -lsqlite3 -o "$t/verified"
"$t/verified" "${1:-64}"
"$t/verified" inline
"$t/verified" faults
"$t/verified" scale
"$t/verified" large-cache
"$t/verified" pipeline
