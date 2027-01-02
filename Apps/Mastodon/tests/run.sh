#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds and runs the host tests. They need the json-stream and kernel libraries of the Linux SDK:
# TACTILITY_SDK_PATH is the SDK root (with sdk/<version>/), ~/.tactility by default.
set -e
cd "$(dirname "$0")/.."
version=${TACTILITY_SDK_VERSION:-0.12.0-dev}
sdk="${TACTILITY_SDK_PATH:-$HOME/.tactility}/sdk/$version/platform-linux-$(uname -m)/TactilitySDK"
json="$sdk/Modules/json-stream-module"
http="$sdk/Modules/http-module/include"
kernel="$sdk/Libraries/TactilityKernel/include"
cpp="$sdk/Libraries/TactilityKernel/include-cpp"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
flags="-std=c++17 -I tests/l10n -Wall -Wextra -Werror -g -fsanitize=address,undefined"

c++ $flags tests/PkceTests.cpp main/Source/Pkce.cpp -o "$out/pkce"
c++ $flags -I tests/stubs tests/RandomTests.cpp main/Source/Random.cpp -o "$out/random"
c++ $flags tests/TextTests.cpp main/Source/Text.cpp -o "$out/text"
c++ $flags tests/DitherTests.cpp main/Source/Dither.cpp -o "$out/dither"
c++ $flags -I "$json/include" -I "$kernel" -I "$cpp" tests/StatusTests.cpp main/Source/Status.cpp main/Source/Text.cpp \
    "$json/binary/libjson-stream-module.a" "$sdk/Libraries/TactilityKernel/binary/libTactilityKernel.a" -o "$out/status"
c++ $flags -I "$json/include" -I "$http" -I "$kernel" -I "$cpp" tests/ApiTests.cpp main/Source/Api.cpp \
    main/Source/Status.cpp main/Source/Text.cpp "$json/binary/libjson-stream-module.a" \
    "$sdk/Libraries/TactilityKernel/binary/libTactilityKernel.a" -o "$out/api"
for test in pkce random text dither status api; do
    "$out/$test"
    echo "$test: passed"
done
