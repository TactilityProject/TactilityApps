#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds and runs the host tests with the address and undefined behaviour sanitizers.
set -e
cd "$(dirname "$0")/.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
flags="-fsanitize=address,undefined -fno-sanitize-recover=all -g -I main/Source -I main/third_party/monocypher -I main/third_party/quirc"
for file in main/third_party/monocypher/*.c main/third_party/quirc/*.c; do
    gcc $flags -c "$file" -o "$out/$(basename "$file" .c).o"
done
g++ -std=c++17 -Wall -Wextra $flags -I tests/stubs tests/CodeTests.cpp main/Source/Base32.cpp main/Source/Totp.cpp main/Source/Import.cpp "$out/monocypher.o" "$out/monocypher-ed25519.o" -lcrypto -o "$out/code"
"$out/code"
g++ -std=c++17 -Wall -Wextra $flags -I tests/stubs tests/VaultTests.cpp main/Source/Base32.cpp main/Source/Import.cpp main/Source/Vault.cpp main/Source/Storage.cpp "$out/monocypher.o" -o "$out/vault"
"$out/vault"
g++ -std=c++17 -Wall -Wextra $flags tests/QrTests.cpp main/Source/QrDecoder.cpp "$out/quirc.o" "$out/decode.o" "$out/identify.o" "$out/version_db.o" "$out/monocypher.o" -lm -o "$out/qr"
"$out/qr"
g++ -std=c++17 -Wall -Wextra $flags -I tests/stubs tests/InboxTests.cpp main/Source/Base32.cpp main/Source/Import.cpp main/Source/Inbox.cpp "$out/monocypher.o" -o "$out/inbox"
"$out/inbox"
