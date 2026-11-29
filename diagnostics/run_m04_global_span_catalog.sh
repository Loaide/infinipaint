#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
${CXX:-c++} -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -pthread -Iapp/src/main/cpp diagnostics/m04_global_span_catalog_test.cpp -lsqlite3 -o "$t/global"
"$t/global" "${1:-16}"
"$t/global" faults
"$t/global" scale
"$t/global" million
"$t/global" shuffled
"$t/global" dense
"$t/global" semantic
"$t/global" codec
"$t/global" proof
