#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Compiles and runs the host unit tests with ASan and UBSan.
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
flags=(-g -fsanitize=address,undefined -fno-sanitize-recover=undefined)
tp=shared/third_party
inc=(-Ishared -Issh/main/Source -I$tp/monocypher)
objects=()
for c in $tp/monocypher/*.c; do
    o="$out/$(basename "$c" .c).o"
    gcc "${flags[@]}" "${inc[@]}" -c "$c" -o "$o"
    objects+=("$o")
done
sources=(shared/Wire.cpp shared/Keys.cpp shared/Console.cpp shared/Storage.cpp ssh/main/Source/Cipher.cpp ssh/main/Source/KnownHosts.cpp ssh/main/Source/TerminalFilter.cpp)
failed=0
for test in tests/*Tests.cpp; do
    name=$(basename "$test" .cpp)
    g++ -std=c++20 "${flags[@]}" -Itests/host "${inc[@]}" "$test" "${sources[@]}" "${objects[@]}" -lcrypto -o "$out/$name"
    "$out/$name" </dev/null || failed=1
done
exit $failed
