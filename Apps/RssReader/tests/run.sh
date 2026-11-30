#!/bin/sh
# Builds and runs the tests of the parts that don't need a device
set -e
cd "$(dirname "$0")"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
${CXX:-g++} -std=c++20 -g -Wall -Wextra -Werror -D_GLIBCXX_ASSERTIONS ${SANITIZE:+-fsanitize=address,undefined} -I../main/Source/core ../main/Source/core/*.cpp test_core.cpp -o "$out/tests"
"$out/tests"
