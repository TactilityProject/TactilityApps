// SPDX-License-Identifier: GPL-3.0-only
/* Shared Retro Lab UI palette (RGB565): retro dusk — deep navy, vivid cobalt selection, amber accent,
 * soft emerald values. Handheld-arcade flavor without Hypersonic's neon cyan/magenta palette. */
#pragma once

#include <stdint.h>

namespace retrolab::theme {

constexpr uint16_t BG         = 0x0862; // #0A0C16 near-black navy
constexpr uint16_t PANEL      = 0x10C5; // #141A2E deep navy panel
constexpr uint16_t PANEL_HI   = 0x1948; // #1F2945 navy highlight
constexpr uint16_t LINE       = 0x322D; // #35456E slate blue line
constexpr uint16_t ACCENT     = 0xFDA8; // #FFB445 warm amber
constexpr uint16_t ACCENT_DIM = 0xBBA5; // #B97728 dim amber
constexpr uint16_t SELECTION  = 0x12BA; // #1555D6 vivid cobalt selection
constexpr uint8_t SELECTION_ALPHA     = 150; // menu rows/cards/buttons fill blend
constexpr uint8_t LIST_SELECTION_ALPHA = 140; // launcher list rows & focused buttons
constexpr uint8_t TAB_SELECTION_ALPHA  = 190; // launcher selected tab fill
constexpr uint16_t VALUE      = 0x4EB1; // #4AD58A soft emerald value/secondary
constexpr uint16_t TEXT       = 0xF79D; // #F5F2E8 warm white text
constexpr uint16_t MUTED      = 0x9518; // #93A0C0 blue-gray muted text
constexpr uint16_t DANGER     = 0xFAEA; // #FF5F56 red
constexpr uint16_t SUCCESS    = 0x6F13; // #6FE39A light green
constexpr uint16_t WHITE      = 0xFFFF;
constexpr uint16_t BLACK      = 0x0000;

} // namespace retrolab::theme
