#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
c=app/src/main/cpp
${CXX:-c++} ${IP_CXXFLAGS:-} -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -I"$c" diagnostics/m04_paged_document_test.cpp "$c"/document/*.cpp -o "$t/paged"
"$t/paged"
