#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds and runs the host tests of the event editor.
set -e
dir=$(cd "$(dirname "$0")" && pwd)
source=$dir/../main/Source
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
"${CXX:-c++}" -std=c++17 -Wall -I"$dir/stubs" -I"$source" -o "$out/tests" \
    "$dir/CalendarIcsEditorTest.cpp" \
    "$source/CalendarIcsEditor.cpp" "$source/CalendarIcsWriter.cpp" \
    "$source/CalendarIcs.cpp" "$source/CalendarDate.cpp"
"$out/tests"
