#pragma once

// Shared internal helpers for the Hypersonic game translation units. This header is not part of
// the public app interface; it just keeps the small maths, random, tint and backdrop helpers in one
// place after Game.cpp was split into GamePlay/GameBoss/GameDraw/GameUi/GameMenu/GameSettings.

#include <gfx/Canvas.h>
#include <gfx/Text.h>
#include <tactility/log.h>
#include <tactility/time.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace {

constexpr auto* TAG = "HypersonicGame";

// Neon UI palette. The menus, HUD and loadout bar share these tokens so the shell reads as
// one display instead of a set of separate panels.
constexpr uint16_t UI_INK = 0x0008;           // near-black navy
constexpr uint16_t UI_PANEL = 0x0862;         // #0b0d1c panel body
constexpr uint16_t UI_LINE = 0x296A;          // #2a2f55 hairline
constexpr uint16_t UI_CYAN = 0x2FFF;          // #2ff3ff
constexpr uint16_t UI_CYAN_DIM = 0x0B7F;      // 50% cyan for rules and inactive accents
constexpr uint16_t UI_MAGENTA = 0xF95A;       // #ff2bd6
constexpr uint16_t UI_MAGENTA_DIM = 0x7010;   // dark magenta for washes
constexpr uint16_t UI_AMBER = 0xFD80;         // #ffb000
constexpr uint16_t UI_RED = 0xF9C7;           // #ff3b3b
constexpr uint16_t UI_GREEN = 0x5FF3;         // #5dff9a
constexpr uint16_t UI_DIM = 0x6352;           // #626a92
constexpr uint16_t UI_TEXT = 0xD6FE;          // #d7dcf5
constexpr uint16_t UI_LOGO = 0xDFFF;          // #dffcff near-white cyan for the wordmark

// Keep sprite centres out of the top HUD (score/boss bar) and the bottom loadout bar.
constexpr float PLAY_TOP = 26.0f;
constexpr float PLAY_BOTTOM_MARGIN = 30.0f;

// Enemies cannot be shot until they have had time to enter the playfield. The age grace covers
// future spawns that appear on-screen; the edge margin stops bullets from deleting a ship that is
// still outside the right edge.
constexpr float ENEMY_SPAWN_GRACE = 0.20f;
constexpr float ENEMY_EDGE_MARGIN = 8.0f;

struct ShipSpec {
    const char* name;
    const char* role;
    float speed;
    float hitbox;
    int guns;
    int extraLives;
};

constexpr ShipSpec SHIP_SPECS[3] = {
    { "KITE", "FAST / SMALL", 1.20f, 0.75f, 0, 0 },
    { "LUMEN", "BALANCED", 1.00f, 1.00f, 1, 0 },
    { "BULWARK", "HEAVY / TOUGH", 0.85f, 1.25f, 2, 1 },
};

constexpr const char* PREF_HIGH_SCORE = "high";
constexpr const char* PREF_SOUND = "sound";
constexpr const char* PREF_AUDIO = "audio";
constexpr const char* PREF_SCANLINES = "scanlines";
constexpr const char* PREF_SHOW_FPS = "fps";
constexpr const char* PREF_FLASHES = "flashes";
constexpr const char* PREF_DIFFICULTY = "difficulty";
constexpr const char* PREF_SHIP = "ship";
constexpr const char* PREF_MODE = "mode";

inline float random01() {
    return static_cast<float>(rand() & 0x7FFF) / 32767.0f;
}

inline float triangle(float phase) {
    // 0..1 -> -1..1..-1 without libm.
    phase -= static_cast<int>(phase);
    if (phase < 0) phase += 1.0f;
    return phase < 0.5f ? (phase * 4.0f - 1.0f) : (3.0f - phase * 4.0f);
}

inline float absf(float value) {
    return value < 0 ? -value : value;
}

// 32-step sine table (plus the wraparound entry) for smooth orbits and spirals without libm.
constexpr float SIN_TABLE[33] = {
    0.0000f, 0.1951f, 0.3827f, 0.5556f, 0.7071f, 0.8315f, 0.9239f, 0.9808f,
    1.0000f, 0.9808f, 0.9239f, 0.8315f, 0.7071f, 0.5556f, 0.3827f, 0.1951f,
    0.0000f, -0.1951f, -0.3827f, -0.5556f, -0.7071f, -0.8315f, -0.9239f, -0.9808f,
    -1.0000f, -0.9808f, -0.9239f, -0.8315f, -0.7071f, -0.5556f, -0.3827f, -0.1951f,
    0.0000f,
};

/** Sine of a phase in turns (0..1), linearly interpolated between 32 table steps. */
inline float sinApprox(float turns) {
    turns -= static_cast<int>(turns);
    if (turns < 0) turns += 1.0f;
    const float scaled = turns * 32.0f;
    const int index = static_cast<int>(scaled);
    const float fraction = scaled - static_cast<float>(index);
    return SIN_TABLE[index] + (SIN_TABLE[index + 1] - SIN_TABLE[index]) * fraction;
}

inline float cosApprox(float turns) {
    return sinApprox(turns + 0.25f);
}

inline float clampf(float value, float low, float high) {
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

inline int clampi(int value, int low, int high) {
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

/** Blends a sector tint into an RGB565 pixel. */
inline uint16_t blendTint(uint16_t pixel, uint16_t tint, int weight) {
    const int inverse = 256 - weight;
    const int r = ((((pixel >> 11) & 0x1F) * inverse) + (((tint >> 11) & 0x1F) * weight)) >> 8;
    const int g = ((((pixel >> 5) & 0x3F) * inverse) + (((tint >> 5) & 0x3F) * weight)) >> 8;
    const int b = (((pixel & 0x1F) * inverse) + ((tint & 0x1F) * weight)) >> 8;
    return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

// 16 directions around a circle, so radial patterns can avoid sin/cos entirely.
constexpr float DIRECTIONS[16][2] = {
    { 1.0000f, 0.0000f },  { 0.9239f, 0.3827f },  { 0.7071f, 0.7071f },  { 0.3827f, 0.9239f },
    { 0.0000f, 1.0000f },  { -0.3827f, 0.9239f }, { -0.7071f, 0.7071f }, { -0.9239f, 0.3827f },
    { -1.0000f, 0.0000f }, { -0.9239f, -0.3827f }, { -0.7071f, -0.7071f }, { -0.3827f, -0.9239f },
    { 0.0000f, -1.0000f }, { 0.3827f, -0.9239f }, { 0.7071f, -0.7071f }, { 0.9239f, -0.3827f },
};

/**
 * Scale the backdrop to the logical frame height with nearest-neighbour sampling. The frame grows
 * vertically on 4:3 panels, and scaling the art by the same factor keeps its shapes (the ringed
 * planet) round instead of stretching only one axis.
 */
inline std::unique_ptr<gfx::Canvas> scaleBackground(gfx::Canvas& source, int height) {
    if (height <= 0 || source.height() <= 0 || source.height() == height) {
        return nullptr;
    }
    const int width = static_cast<int>(
        (static_cast<int64_t>(source.width()) * height + source.height() / 2) / source.height()
    );
    auto scaled = std::make_unique<gfx::Canvas>(width, height, DISPLAY_COLOR_FORMAT_RGB565);
    if (!scaled->valid()) {
        return nullptr;
    }

    const int sourceStride = static_cast<int>(pixel_buffer_get_stride_bytes(source.buffer()) / 2);
    const int destStride = static_cast<int>(pixel_buffer_get_stride_bytes(scaled->buffer()) / 2);
    const auto* sourcePixels = static_cast<const uint16_t*>(pixel_buffer_get_data(source.buffer()));
    auto* destPixels = static_cast<uint16_t*>(pixel_buffer_get_data(scaled->buffer()));
    for (int y = 0; y < height; y++) {
        const int sourceY = y * source.height() / height;
        const auto* sourceRow = sourcePixels + static_cast<std::size_t>(sourceY) * sourceStride;
        auto* destRow = destPixels + static_cast<std::size_t>(y) * destStride;
        for (int x = 0; x < width; x++) {
            destRow[x] = sourceRow[x * source.width() / width];
        }
    }
    return scaled;
}

} // namespace
