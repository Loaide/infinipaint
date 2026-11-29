#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
c=app/src/main/cpp
${CXX:-c++} -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -pthread -I$c diagnostics/m04_durable_generation_test.cpp -lsqlite3 -o "$t/durable"
"$t/durable" "${1:-16}"
"$t/durable" faults
"$t/durable" scale
