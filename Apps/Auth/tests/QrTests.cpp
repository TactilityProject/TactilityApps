// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
#include <quirc.h>
}

#include "QrDecoder.h"

using namespace auth;

// otpauth://totp/bob?secret=MZXW6YTBOI
static const char* const CODE[] = {
    "#######..#..###.#..#..#######",
    "#.....#...#..###....#.#.....#",
    "#.###.#...##.#..####..#.###.#",
    "#.###.#..##.###...##..#.###.#",
    "#.###.#..#.#.##.#.#...#.###.#",
    "#.....#.#.#######.##..#.....#",
    "#######.#.#.#.#.#.#.#.#######",
    "..........###.#..##.#........",
    "#..#.##.####...##....#.#.....",
    "#.#.#...####..#####.#.#..#.##",
    "....#.#..####......#.#.#..##.",
    "........###.#.#.....##.##.##.",
    "#..##.#.........###..##..#..#",
    "#....#.###.##..#..###....#...",
    ".##..##.##..#...##..#.####.##",
    "#.#.#..###..#######.##.....#.",
    "##..###......##.#......#...#.",
    "..###..#.#.#...###..####..#.#",
    "#.#.#.#.##.###......##.#..###",
    "...###.#.#####.#####....##...",
    "#.#####.###...##.#..#####.##.",
    "........#.##.#.##.###...#####",
    "#######...#..##..##.#.#.####.",
    "#.....#.######..#...#...####.",
    "#.###.#..#..#.#.....######.##",
    "#.###.#.#.##.##.#.###.###.##.",
    "#.###.#...#..#...####..##.#.#",
    "#.....#..##...#.##.###..##.#.",
    "#######.#..#....#...#.##.#.#.",
};

// otpauth://totp/a?secret=MZXW6YTBOI, a zero byte and an x
static const char* const CODE_WITH_ZERO[] = {
    "#######.#.....####....#######",
    "#.....#.#.##.......#..#.....#",
    "#.###.#.#..##..##.###.#.###.#",
    "#.###.#..#.#...#.##.#.#.###.#",
    "#.###.#.#.##..#.#..#..#.###.#",
    "#.....#..##.....##....#.....#",
    "#######.#.#.#.#.#.#.#.#######",
    "...........###......#........",
    "#..######.##.#.##..###..#.###",
    "###.#..##.#.##..####.#.##.#..",
    ".#.##.#.#.##.#.###.......##..",
    "...#.....###.#..##.#..#..#..#",
    "###..###..#.##..##.##.##...##",
    ".#..#..##.#.###.##...####.###",
    "#.##..#.#.#..#.#.######.#...#",
    "##..##...#.#...#..#...#####.#",
    "##.#.##.#.#...#..#..##...#...",
    "#.#.#......#.##....##...##.#.",
    "##....#........#####.....##.#",
    "###....##.#...##..#.####..###",
    "##.##.#.##..#####..########..",
    "........##.##.#....##...#....",
    "#######.##....##...##.#.#.#..",
    "#.....#.#.#...#..#.##...#...#",
    "#.###.#.#.######..#######...#",
    "#.###.#.####.#..#....#...#..#",
    "#.###.#..##.####.#..##..#####",
    "#.....#..#.#..#.#.##..##..#.#",
    "#######.###..##.##..#........",
};

static void collect(const char* text, void* context) {
    snprintf(static_cast<char*>(context), 128, "%s", text);
}

constexpr int MODULES = sizeof(CODE) / sizeof(CODE[0]);
constexpr int SCALE = 4;
constexpr int QUIET = 4;
constexpr int SIZE = (MODULES + 2 * QUIET) * SCALE;
static_assert(sizeof(CODE_WITH_ZERO) == sizeof(CODE));

static void draw(uint8_t* image, const char* const* code, uint8_t dark, uint8_t light, bool mirrored) {
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            const int column = x / SCALE - QUIET;
            const int row = y / SCALE - QUIET;
            const bool set = column >= 0 && column < MODULES && row >= 0 && row < MODULES && code[row][column] == '#';
            image[y * SIZE + (mirrored ? SIZE - 1 - x : x)] = set ? dark : light;
        }
    }
}

/** An index past the codes of the latest picture must not return an earlier one. */
static void testExtractRange() {
    quirc* decoder = quirc_new();
    assert(decoder != nullptr && quirc_resize(decoder, SIZE, SIZE) == 0);
    quirc_code code;
    draw(quirc_begin(decoder, nullptr, nullptr), CODE, 0, 255, false);
    quirc_end(decoder);
    assert(quirc_count(decoder) == 1);
    memset(quirc_begin(decoder, nullptr, nullptr), 255, SIZE * SIZE);
    quirc_end(decoder);
    assert(quirc_count(decoder) == 0);
    quirc_extract(decoder, 0, &code);
    assert(code.size == 0);
    quirc_destroy(decoder);
}

int main() {
    testExtractRange();

    QrDecoder decoder;
    char text[128] = {};
    uint8_t* image = decoder.begin(SIZE, SIZE);
    assert(image != nullptr);
    memset(image, 255, SIZE * SIZE);
    assert(decoder.scan(collect, text) == 0);

    for (int mirrored = 0; mirrored < 2; mirrored++) {
        draw(decoder.begin(SIZE, SIZE), CODE, 0, 255, mirrored != 0);
        text[0] = '\0';
        assert(decoder.scan(collect, text) == 1);
        assert(strcmp(text, "otpauth://totp/bob?secret=MZXW6YTBOI") == 0);
    }

    // Two gray levels next to each other
    draw(decoder.begin(SIZE, SIZE), CODE, 100, 101, false);
    assert(decoder.scan(collect, text) == 1);

    // Text after a zero byte would be dropped silently
    draw(decoder.begin(SIZE, SIZE), CODE_WITH_ZERO, 0, 255, false);
    text[0] = '\0';
    assert(decoder.scan(collect, text) == 0 && text[0] == '\0');

    // RGB565: white, black, pure green and pure red, keeping every second pixel
    const uint8_t pixels[] = { 0xff, 0xff, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                               0xe0, 0x07, 0, 0, 0x00, 0xf8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    uint8_t gray[4] = {};
    rgb565ToGray(pixels, 4, 4, 2, gray);
    assert(gray[0] >= 250 && gray[1] == 0);
    assert(gray[2] > 130 && gray[2] < 170);
    assert(gray[3] > 60 && gray[3] < 90);

    puts("QrTests passed");
    return 0;
}
