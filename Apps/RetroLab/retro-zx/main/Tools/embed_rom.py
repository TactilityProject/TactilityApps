#!/usr/bin/env python3
"""Convert a binary ROM into a small private C++ header."""
import pathlib
import sys

source = pathlib.Path(sys.argv[1])
output = pathlib.Path(sys.argv[2])
data = source.read_bytes()
if len(data) != 16 * 1024:
    raise SystemExit(f"expected a 16 KiB ROM, got {len(data)} bytes")

lines = ["#pragma once", "#include <cstdint>", "", "inline constexpr uint8_t kOpenSeBasicRom[] = {"]
for start in range(0, len(data), 16):
    lines.append("    " + ", ".join(f"0x{byte:02X}" for byte in data[start : start + 16]) + ",")
lines.extend(["};", ""])
output.write_text("\n".join(lines), encoding="ascii")
