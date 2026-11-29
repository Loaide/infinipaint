#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
c=app/src/main/cpp
${CXX:-c++} ${IP_CXXFLAGS:-} -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -pthread -I"$c" diagnostics/m04_viewport_exchange_test.cpp "$c"/document/codec.cpp "$c"/document/document.cpp "$c"/input/*.cpp "$c"/stroke/spline.cpp -o "$t/exchange"
"$t/exchange"
