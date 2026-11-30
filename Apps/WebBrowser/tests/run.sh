#!/bin/sh
# Builds and runs the tests of the parts that don't need a device
set -e
cd "$(dirname "$0")"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
lexbor=../../../Libraries/Lexbor/source
flags="-g -DLEXBOR_STATIC -I$lexbor ${SANITIZE:+-fsanitize=address,undefined}"
for file in $(find $lexbor/lexbor/core $lexbor/lexbor/dom $lexbor/lexbor/html $lexbor/lexbor/tag $lexbor/lexbor/ns -name '*.c') \
    $lexbor/lexbor/ports/posix/lexbor/core/memory.c; do
    ${CC:-gcc} $flags -w -c "$file" -o "$out/$(echo "${file#$lexbor/}" | tr / _).o"
done
${CXX:-g++} -std=c++20 -Wall -Wextra -Werror -D_GLIBCXX_ASSERTIONS $flags -Istubs -I../main/Source/core ../main/Source/core/*.cpp test_core.cpp "$out"/*.o -o "$out/tests"
"$out/tests"
