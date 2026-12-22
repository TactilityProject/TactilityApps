// SPDX-License-Identifier: GPL-3.0-only
/* Pause/settings menu shared by the Retro Lab emulator frontends. */
#include <retrolab/menu.h>

#include <retrolab/hal.h>
#include <retrolab/settings.h>
#include <retrolab/theme.h>

#include <gfx/Surface.h>
#include <gfx/Text.h>

#include <graphics/pixel_buffer.h>

#include <tactility/drivers/keyboard.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

namespace th = retrolab::theme;

uint8_t gVolume = 100;
uint8_t gGbPalette = 0;
uint8_t gNesPalette = 4;
bool gAudioMuted = false;
bool gSegaFm = true;
bool gSegaSpriteLimit = true;
uint8_t gVideoScaleMode = 0; // 0 fit, 1 integer
uint8_t gVideoSmoothMode = 0; // 0 auto, 1 on, 2 off
uint8_t gVideoFrameSkip = 0; // 0 auto, 1 off, 2 half
uint32_t gStateSlotMask = 0;
int gSelectedStateSlot = 0;

const char* const kScaleNames[2] = { "FIT", "INTEGER" };
const char* const kSmoothNames[3] = { "AUTO", "ON", "OFF" };
const char* const kFrameSkipNames[3] = { "AUTO", "OFF", "HALF" };

const char* const kGbPaletteNames[RG_MENU_GB_PALETTE_COUNT] = {
    "GREEN", "GRAY", "POCKET", "CONTRAST", "LIME", "BLUE", "AMBER", "MINT",
};

const char* const kNesPaletteNames[RG_MENU_NES_PALETTE_COUNT] = {
    "NOFRENDO", "COMPOSITE", "NESCLASSIC", "NTSC", "PVM", "SMOOTH",
};

const char* const kTouchModeNames[3] = { "AUTO", "ALWAYS", "OFF" };

void saveSettings() {
    rg_settings_t settings;
    rg_settings_load(&settings);
    settings.volume = gVolume;
    settings.gb_palette = gGbPalette;
    settings.nes_palette = gNesPalette;
    settings.audio_muted = gAudioMuted ? 1 : 0;
    settings.sega_fm = gSegaFm ? 1 : 0;
    settings.sega_sprite_limit = gSegaSpriteLimit ? 1 : 0;
    settings.touch_overlay = rg_hal_get_touch_overlay_mode();
    settings.touch_left_handed = rg_hal_get_touch_left_handed() ? 1 : 0;
    settings.video_scale_mode = gVideoScaleMode;
    settings.video_smooth = gVideoSmoothMode;
    settings.video_frame_skip = gVideoFrameSkip;
    for (int i = 0; i < RG_SETTINGS_KEYMAP_COUNT; i++) {
        settings.key_bindings[i] = rg_hal_get_key_binding(static_cast<rg_keymap_action_t>(i));
    }
    rg_settings_save(&settings);
}

int textWidth(const char* text, const gfx::Font& font, int scale) {
    int width = 0;
    for (const char* p = text; p != nullptr && *p != '\0'; p++) {
        width += font.advanceFor(*p) * scale;
    }
    return width;
}

std::string fitText(const std::string& text, const gfx::Font& font, int scale, int maxWidth) {
    if (text.empty() || textWidth(text.c_str(), font, scale) <= maxWidth) {
        return text;
    }
    if (maxWidth <= 0) {
        return {};
    }
    const char* suffix = "..";
    const int suffixWidth = textWidth(suffix, font, scale);
    if (suffixWidth > maxWidth) {
        return {};
    }
    int width = 0;
    std::string result;
    for (char c : text) {
        const int advance = font.advanceFor(c) * scale;
        if (width + advance + suffixWidth > maxWidth) {
            break;
        }
        result.push_back(c);
        width += advance;
    }
    result += suffix;
    return result;
}

void drawTextScaled(gfx::Surface& surface, int x, int y, const char* text, const gfx::Font& font,
                    uint16_t color, int scale) {
    gfx::TextStyle style;
    style.font = &font;
    style.foreground = color;
    style.opaque = false;
    style.scale = static_cast<uint8_t>(std::max(1, scale));
    surface.drawText(x, y, text, style);
}

struct MenuFrame {
    int width = 0;
    int height = 0;
    int u = 1;
    int margin = 4;
    int panelX = 0;
    int panelY = 0;
    int panelW = 0;
    int panelH = 0;
    int titleScale = 1;
    int bodyScale = 1;
    int titleY = 0;
    int ruleY = 0;
    int contentTop = 0;
    int contentBottom = 0;
    int footerY = 0;
};

MenuFrame computeFrame(int width, int height) {
    MenuFrame f {};
    f.width = width;
    f.height = height;
    f.u = (width >= 240 && height >= 192) ? 2 : 1;
    f.titleScale = f.u;
    f.bodyScale = f.u;
    if (f.u >= 2) {
        // 256x192 frames are tight for 9 menu rows; keep the larger body font while trimming
        // chrome margins so every row still gets a clear gap.
        f.margin = 4;
        f.panelX = f.margin;
        f.panelY = f.margin;
        f.panelW = width - 2 * f.margin;
        f.panelH = height - 2 * f.margin;
        f.titleY = f.panelY + f.u + 2;
        f.ruleY = f.titleY + gfx::FONT_DISPLAY.glyphHeight * f.titleScale + f.u;
        f.footerY = f.panelY + f.panelH - f.u - gfx::FONT_5X7.glyphHeight;
        f.contentTop = f.ruleY + f.u + 1;
        f.contentBottom = f.footerY - f.u - 1;
    } else {
        f.margin = 4;
        f.panelX = f.margin;
        f.panelY = f.margin;
        f.panelW = width - 2 * f.margin;
        f.panelH = height - 2 * f.margin;
        f.titleY = f.panelY + 3 * f.u;
        f.ruleY = f.titleY + gfx::FONT_DISPLAY.glyphHeight * f.titleScale + 2 * f.u;
        f.footerY = f.panelY + f.panelH - 3 * f.u - gfx::FONT_5X7.glyphHeight;
        f.contentTop = f.ruleY + 2 * f.u;
        f.contentBottom = f.footerY - 2 * f.u;
    }
    return f;
}

void drawChrome(gfx::Surface& surface, const MenuFrame& f, const char* title, const char* footer) {
    surface.clear(th::BG);
    surface.fillRect(f.panelX, f.panelY, f.panelW, f.panelH, th::PANEL);
    surface.blendRect(f.panelX + 1, f.panelY + 1, f.panelW - 2, std::max(2, 2 * f.u), th::ACCENT, 20);
    surface.drawRect(f.panelX, f.panelY, f.panelW, f.panelH, th::ACCENT);
    surface.drawRect(f.panelX + 1, f.panelY + 1, f.panelW - 2, f.panelH - 2, th::LINE);

    const std::string titleText = fitText(title != nullptr ? title : "", gfx::FONT_DISPLAY, f.titleScale, f.panelW - 6 * f.u);
    const int titleWidth = textWidth(titleText.c_str(), gfx::FONT_DISPLAY, f.titleScale);
    const int titleX = f.panelX + std::max(0, (f.panelW - titleWidth) / 2);
    const int shadow = std::max(1, f.u);
    drawTextScaled(surface, titleX + shadow, f.titleY + shadow, titleText.c_str(), gfx::FONT_DISPLAY, th::BLACK, f.titleScale);
    drawTextScaled(surface, titleX, f.titleY, titleText.c_str(), gfx::FONT_DISPLAY, th::TEXT, f.titleScale);

    const int ruleX = f.panelX + 4 * f.u;
    const int ruleW = f.panelW - 8 * f.u;
    const int accentW = std::max(8, ruleW / 5);
    surface.hline(ruleX, f.ruleY, ruleW, th::LINE);
    surface.hline(ruleX, f.ruleY, accentW, th::ACCENT);
    surface.hline(ruleX + ruleW - accentW, f.ruleY, accentW, th::VALUE);

    if (footer != nullptr && footer[0] != '\0') {
        const std::string footerText = fitText(footer, gfx::FONT_5X7, 1, f.panelW - 8 * f.u);
        const int footerWidth = textWidth(footerText.c_str(), gfx::FONT_5X7, 1);
        drawTextScaled(surface, f.panelX + std::max(0, (f.panelW - footerWidth) / 2), f.footerY,
                       footerText.c_str(), gfx::FONT_5X7, th::MUTED, 1);
    }
}

int computeRowHeight(const MenuFrame& f, int count) {
    if (count <= 0) {
        return 1;
    }
    const int contentH = std::max(1, f.contentBottom - f.contentTop);
    int rowH = contentH / count;
    const int cap = 12 * f.u + 2;
    if (rowH > cap) {
        rowH = cap;
    }
    return std::max(1, rowH);
}

int pickRowTextScale(const MenuFrame& f, int count) {
    const int rowH = computeRowHeight(f, count);
    int scale = f.bodyScale;
    if (rowH < gfx::FONT_5X7_PROPORTIONAL.glyphHeight * scale + 1) {
        scale = 1;
    }
    return scale;
}

void computeRowRects(const MenuFrame& f, int count, gfx::Rect* rects) {
    if (count <= 0) {
        return;
    }
    const int contentH = std::max(1, f.contentBottom - f.contentTop);
    const int rowH = computeRowHeight(f, count);
    const int total = rowH * count;
    const int top = f.contentTop + std::max(0, (contentH - total) / 2);
    const int x = f.panelX + 2 * f.u;
    const int w = f.panelW - 4 * f.u;
    for (int i = 0; i < count; i++) {
        const int y = top + i * rowH;
        rects[i] = { x, y, x + w, y + rowH };
    }
}

struct MenuRow {
    const char* label = "";
    const char* value = nullptr; // nullptr = centered action row
    bool enabled = true;
    bool arrows = true; // false for key-binding values (A rebinds, left/right do nothing)
};

void drawRows(gfx::Surface& surface, const MenuFrame& f, const MenuRow* rows, int count, int selected) {
    if (count <= 0) {
        return;
    }
    gfx::Rect rects[12];
    computeRowRects(f, count, rects);
    const int textScale = pickRowTextScale(f, count);
    const gfx::Font& prop = gfx::FONT_5X7_PROPORTIONAL;

    for (int index = 0; index < count; index++) {
        const gfx::Rect rect = rects[index];
        const bool isSelected = index == selected;
        if (isSelected) {
            surface.blendRect(rect.x0 + 1, rect.y0, rect.width() - 2, rect.height(), th::SELECTION, th::SELECTION_ALPHA);
            surface.drawRect(rect.x0, rect.y0, rect.width(), rect.height(), th::WHITE);
            const int barW = std::max(2, f.u);
            const int barInset = std::max(2, f.u);
            surface.fillRect(rect.x0 + 1, rect.y0 + barInset, barW, std::max(1, rect.height() - barInset * 2), th::ACCENT);
        }

        if (rows[index].value == nullptr) {
            const std::string label = fitText(rows[index].label, prop, textScale, rect.width() - 6 * f.u);
            const int labelW = textWidth(label.c_str(), prop, textScale);
            const int labelY = rect.y0 + std::max(0, (rect.height() - prop.glyphHeight * textScale) / 2);
            const uint16_t color = isSelected ? th::WHITE : (rows[index].enabled ? th::TEXT : th::MUTED);
            drawTextScaled(surface, rect.x0 + std::max(0, (rect.width() - labelW) / 2), labelY, label.c_str(), prop, color, textScale);
            continue;
        }

        const int leftPad = (isSelected ? 5 : 4) * f.u;
        const int rightPad = 4 * f.u;
        const int inner = std::max(1, rect.width() - leftPad - rightPad);
        const bool showArrows = rows[index].arrows;
        const int arrowW = std::max(3, 2 * f.u);
        const int arrowGap = std::max(2, f.u + 1);
        const int arrowArea = showArrows ? 2 * (arrowW + arrowGap) : 0;
        const int arrowHalfH = std::max(2, f.u + 1);

        int valueScale = textScale;
        int labelScale = textScale;
        std::string valueText = rows[index].value;
        for (;;) {
            const int vw = textWidth(valueText.c_str(), prop, valueScale);
            const int lw = textWidth(rows[index].label, prop, labelScale);
            if (lw + vw + arrowArea + 2 * f.u <= inner) {
                break;
            }
            if (valueScale > 1) {
                valueScale = 1;
                continue;
            }
            if (labelScale > 1) {
                labelScale = 1;
                continue;
            }
            break;
        }
        int valueW = textWidth(valueText.c_str(), prop, valueScale);
        const int maxValueW = std::max(4, inner - arrowArea - 4 * f.u);
        if (valueW > maxValueW) {
            valueText = fitText(valueText, prop, valueScale, maxValueW);
            valueW = textWidth(valueText.c_str(), prop, valueScale);
        }
        const int maxLabelW = std::max(4, inner - valueW - arrowArea - 2 * f.u);
        const std::string label = fitText(rows[index].label, prop, labelScale, maxLabelW);

        const uint16_t labelColor = isSelected ? th::WHITE : th::MUTED;
        const int labelY = rect.y0 + std::max(0, (rect.height() - prop.glyphHeight * labelScale) / 2);
        drawTextScaled(surface, rect.x0 + leftPad, labelY, label.c_str(), prop, labelColor, labelScale);

        const int rightEdge = rect.x1 - rightPad;
        int valueX = 0;
        const int valueY = rect.y0 + std::max(0, (rect.height() - prop.glyphHeight * valueScale) / 2);
        if (showArrows) {
            const int rightArrowX = rightEdge - arrowW;
            const int valueRight = rightArrowX - arrowGap;
            valueX = valueRight - valueW;
            const int leftArrowX = valueX - arrowGap - arrowW;
            const int arrowY = rect.y0 + rect.height() / 2;
            const uint16_t arrowColor = isSelected ? th::WHITE : th::MUTED;
            surface.fillTriangle(leftArrowX, arrowY, leftArrowX + arrowW, arrowY - arrowHalfH, leftArrowX + arrowW, arrowY + arrowHalfH, arrowColor);
            surface.fillTriangle(rightArrowX + arrowW, arrowY, rightArrowX, arrowY - arrowHalfH, rightArrowX, arrowY + arrowHalfH, arrowColor);
        } else {
            valueX = rightEdge - valueW;
        }
        const uint16_t valueColor = rows[index].enabled ? th::VALUE : th::MUTED;
        drawTextScaled(surface, valueX, valueY, valueText.c_str(), prop, valueColor, valueScale);
    }
}

void drawListPage(gfx::Surface& surface, const MenuFrame& f, const char* title, const MenuRow* rows, int count, int selected, const char* footer) {
    drawChrome(surface, f, title, footer);
    drawRows(surface, f, rows, count, selected);
}

constexpr int STATE_BACK_INDEX = RG_MENU_STATE_SLOTS;

struct StateLayout {
    gfx::Rect cards[RG_MENU_STATE_SLOTS] {};
    gfx::Rect back {};
};

StateLayout computeStateLayout(const MenuFrame& f) {
    StateLayout layout {};
    const int x = f.panelX + 3 * f.u;
    const int w = f.panelW - 6 * f.u;
    const int totalH = std::max(1, f.contentBottom - f.contentTop);
    int backH = std::min(12 * f.u + 2, std::max(1, totalH / 3));
    if (backH < 7 * f.u + 1) {
        backH = std::min(totalH, 7 * f.u + 1);
    }
    const int gap = std::max(3, 2 * f.u);
    const int cardsH = std::max(1, totalH - backH - gap);
    const int cardW = std::max(1, (w - gap) / 2);
    const int cardH = std::max(1, (cardsH - gap) / 2);
    const int y = f.contentTop;
    layout.cards[0] = { x, y, x + cardW, y + cardH };
    layout.cards[1] = { x + cardW + gap, y, x + cardW + gap + cardW, y + cardH };
    layout.cards[2] = { x, y + cardH + gap, x + cardW, y + cardH + gap + cardH };
    layout.cards[3] = { x + cardW + gap, y + cardH + gap, x + cardW + gap + cardW, y + cardH + gap + cardH };
    layout.back = { x, f.contentBottom - backH, x + w, f.contentBottom };
    return layout;
}

void drawSlotCards(gfx::Surface& surface, const MenuFrame& f, int selected) {
    const StateLayout layout = computeStateLayout(f);
    const gfx::Font& prop = gfx::FONT_5X7_PROPORTIONAL;
    const int scale = f.bodyScale;
    const int inset = std::max(2, f.u);
    for (int i = 0; i < RG_MENU_STATE_SLOTS; i++) {
        const gfx::Rect rect = layout.cards[i];
        const bool isSelected = i == selected;
        const bool used = ((gStateSlotMask >> i) & 1u) != 0;
        surface.fillRect(rect.x0, rect.y0, rect.width(), rect.height(), th::PANEL_HI);
        if (isSelected) {
            surface.blendRect(rect.x0 + 1, rect.y0, rect.width() - 2, rect.height(), th::SELECTION, th::SELECTION_ALPHA);
            surface.drawRect(rect.x0, rect.y0, rect.width(), rect.height(), th::WHITE);
            surface.fillRect(rect.x0 + 2, rect.y0 + 3 * inset, std::max(2, f.u), std::max(1, rect.height() - 6 * inset), th::ACCENT);
        } else {
            surface.drawRect(rect.x0, rect.y0, rect.width(), rect.height(), th::LINE);
        }
        char name[16] = {};
        std::snprintf(name, sizeof(name), "SLOT %d", i + 1);
        const std::string nameText = fitText(name, prop, scale, std::max(4, rect.width() - 9 * f.u));
        drawTextScaled(surface, rect.x0 + 5 * f.u, rect.y0 + 3 * f.u, nameText.c_str(), prop,
                       isSelected ? th::WHITE : th::TEXT, scale);
        const char* status = used ? "USED" : "EMPTY";
        const int statusY = rect.y1 - 3 * f.u - prop.glyphHeight * scale;
        drawTextScaled(surface, rect.x0 + 5 * f.u, statusY, status, prop, used ? th::VALUE : th::MUTED, scale);
    }

    const gfx::Rect& back = layout.back;
    const bool backSelected = selected == STATE_BACK_INDEX;
    if (backSelected) {
        surface.blendRect(back.x0 + 1, back.y0, back.width() - 2, back.height(), th::SELECTION, th::SELECTION_ALPHA);
        surface.drawRect(back.x0, back.y0, back.width(), back.height(), th::WHITE);
        const int barW = std::max(2, f.u);
        const int barInset = std::max(2, f.u);
        surface.fillRect(back.x0 + 1, back.y0 + barInset, barW, std::max(1, back.height() - barInset * 2), th::ACCENT);
    }
    const std::string backText = fitText("BACK", prop, scale, std::max(4, back.width() - 6 * f.u));
    const int backTextW = textWidth(backText.c_str(), prop, scale);
    const int backTextY = back.y0 + std::max(0, (back.height() - prop.glyphHeight * scale) / 2);
    drawTextScaled(surface, back.x0 + std::max(0, (back.width() - backTextW) / 2), backTextY, backText.c_str(), prop,
                   backSelected ? th::WHITE : th::TEXT, scale);
}

struct MenuInput {
    uint32_t prevKeys = 0;
    uint32_t pressed = 0;
    bool first = true;
    bool tap = false;
    int tapX = 0;
    int tapY = 0;

    void poll() {
        const uint32_t keys = rg_hal_input();
        pressed = first ? 0 : (keys & ~prevKeys);
        prevKeys = keys;
        bool down = false;
        int tx = 0;
        int ty = 0;
        bool tapped = false;
        const bool haveTouch = rg_hal_menu_touch(&down, &tx, &ty, &tapped);
        tap = !first && haveTouch && tapped;
        if (tap) {
            tapX = tx;
            tapY = ty;
        }
        if (first) {
            first = false;
        }
    }
};

constexpr uint32_t MENU_KEY_GUARD =
    RG_KEY_UP | RG_KEY_DOWN | RG_KEY_LEFT | RG_KEY_RIGHT |
    RG_KEY_A | RG_KEY_B | RG_KEY_START | RG_KEY_SELECT | RG_KEY_MENU;

void waitInputIdle(MenuInput& input, uint32_t timeoutMs) {
    const uint64_t start = rg_hal_micros();
    uint32_t lastKeys = 0;
    while (!rg_hal_exit_requested()) {
        lastKeys = rg_hal_input();
        if ((lastKeys & MENU_KEY_GUARD) == 0) {
            break;
        }
        if (rg_hal_micros() - start >= static_cast<uint64_t>(timeoutMs) * 1000ULL) {
            break;
        }
        rg_hal_delay_us(8000);
    }
    uint32_t discard = 0;
    while (rg_hal_pop_key_press(&discard)) {
    }
    input.prevKeys = lastKeys;
    input.pressed = 0;
    input.tap = false;
}

template <typename DrawFn>
void renderMenu(int width, int height, DrawFn&& draw) {
    uint16_t* pixels = rg_hal_acquire_frame();
    if (pixels == nullptr) {
        pixels = rg_hal_framebuffer();
    }
    if (pixels == nullptr) {
        return;
    }
    PixelBuffer* view = pixel_buffer_wrap(pixels, DISPLAY_COLOR_FORMAT_RGB565, width, height, 0);
    if (view == nullptr) {
        return;
    }
    {
        gfx::Surface surface(view);
        draw(surface);
    }
    pixel_buffer_free(view);
    rg_hal_present();
}

void adjustVolume(int direction) {
    int value = static_cast<int>(gVolume) + direction * 10;
    value = std::clamp(value, 0, 100);
    if (value != static_cast<int>(gVolume)) {
        gVolume = static_cast<uint8_t>(value);
        rg_hal_set_audio_volume(gVolume);
        saveSettings();
    }
}

void adjustGbPalette(int direction) {
    int value = (static_cast<int>(gGbPalette) + direction + RG_MENU_GB_PALETTE_COUNT) % RG_MENU_GB_PALETTE_COUNT;
    if (value != static_cast<int>(gGbPalette)) {
        gGbPalette = static_cast<uint8_t>(value);
        saveSettings();
    }
}

void adjustNesPalette(int direction) {
    int value = (static_cast<int>(gNesPalette) + direction + RG_MENU_NES_PALETTE_COUNT) % RG_MENU_NES_PALETTE_COUNT;
    if (value != static_cast<int>(gNesPalette)) {
        gNesPalette = static_cast<uint8_t>(value);
        saveSettings();
    }
}

void toggleMute() {
    gAudioMuted = !gAudioMuted;
    rg_hal_set_audio_muted(gAudioMuted);
    saveSettings();
}

void toggleSegaFm() {
    gSegaFm = !gSegaFm;
    saveSettings();
}

void toggleSegaSpriteLimit() {
    gSegaSpriteLimit = !gSegaSpriteLimit;
    saveSettings();
}

void adjustTouchMode(int direction) {
    int mode = static_cast<int>(rg_hal_get_touch_overlay_mode());
    mode = (mode + direction + 3) % 3;
    rg_hal_set_touch_overlay_mode(static_cast<uint8_t>(mode));
    saveSettings();
}

void toggleTouchLeftHanded() {
    const bool value = !rg_hal_get_touch_left_handed();
    rg_hal_set_touch_left_handed(value);
    saveSettings();
}

void cycleVideoScaleMode(int direction) {
    gVideoScaleMode = static_cast<uint8_t>((static_cast<int>(gVideoScaleMode) + direction + 2) % 2);
    saveSettings();
}

void cycleVideoSmooth(int direction) {
    gVideoSmoothMode = static_cast<uint8_t>((static_cast<int>(gVideoSmoothMode) + direction + 3) % 3);
    saveSettings();
}

void cycleVideoFrameSkip(int direction) {
    gVideoFrameSkip = static_cast<uint8_t>((static_cast<int>(gVideoFrameSkip) + direction + 3) % 3);
    rg_hal_set_frame_skip_mode(gVideoFrameSkip);
    saveSettings();
}

int runSlotMenu(MenuInput& input, const MenuFrame& f, int slot) {
    enum SlotAction { SLOT_SAVE = 0, SLOT_LOAD, SLOT_BACK };
    const bool used = ((gStateSlotMask >> slot) & 1u) != 0;
    int actions[3] = {};
    int count = 0;
    actions[count++] = SLOT_SAVE;
    if (used) {
        actions[count++] = SLOT_LOAD;
    }
    actions[count++] = SLOT_BACK;
    int selected = 0;
    bool dirty = true;
    while (!rg_hal_exit_requested()) {
        input.poll();
        const uint32_t pressed = input.pressed;
        if (pressed & RG_KEY_DOWN) {
            selected = (selected + 1) % count;
            dirty = true;
        }
        if (pressed & RG_KEY_UP) {
            selected = (selected + count - 1) % count;
            dirty = true;
        }
        if (pressed & (RG_KEY_B | RG_KEY_MENU)) {
            return 0;
        }
        bool activate = (pressed & (RG_KEY_A | RG_KEY_START | RG_KEY_SELECT)) != 0;
        if (input.tap) {
            gfx::Rect rects[3];
            computeRowRects(f, count, rects);
            for (int i = 0; i < count; i++) {
                if (rects[i].contains(input.tapX, input.tapY)) {
                    selected = i;
                    dirty = true;
                    activate = true;
                    break;
                }
            }
        }
        if (activate) {
            switch (actions[selected]) {
                case SLOT_SAVE:
                    gSelectedStateSlot = slot;
                    return static_cast<int>(RG_MENU_SAVE_STATE);
                case SLOT_LOAD:
                    gSelectedStateSlot = slot;
                    return static_cast<int>(RG_MENU_LOAD_STATE);
                default:
                    return 0;
            }
        }
        if (dirty) {
            char title[32] = {};
            std::snprintf(title, sizeof(title), "SLOT %d", slot + 1);
            MenuRow rows[3];
            for (int i = 0; i < count; i++) {
                switch (actions[i]) {
                    case SLOT_SAVE: rows[i] = { used ? "OVERWRITE" : "SAVE", nullptr, true }; break;
                    case SLOT_LOAD: rows[i] = { "LOAD", nullptr, true }; break;
                    default: rows[i] = { "BACK", nullptr, true }; break;
                }
            }
            renderMenu(f.width, f.height, [&](gfx::Surface& surface) {
                drawListPage(surface, f, title, rows, count, selected, "UP/DN MOVE  A OK  B BACK");
            });
            dirty = false;
        }
        rg_hal_delay_us(16000);
    }
    return 0;
}

int runStateMenu(MenuInput& input, const MenuFrame& f) {
    const StateLayout stateLayout = computeStateLayout(f);
    int selected = 0;
    int lastCard = 0;
    bool dirty = true;
    while (!rg_hal_exit_requested()) {
        input.poll();
        const uint32_t pressed = input.pressed;
        if (pressed & (RG_KEY_B | RG_KEY_MENU)) {
            return 0;
        }
        bool open = false;
        if (pressed & RG_KEY_UP) {
            if (selected == STATE_BACK_INDEX) {
                selected = lastCard;
                dirty = true;
            } else if (selected >= 2) {
                selected -= 2;
                dirty = true;
            }
        }
        if (pressed & RG_KEY_DOWN) {
            if (selected == STATE_BACK_INDEX) {
                // Already on BACK.
            } else if (selected >= 2) {
                selected = STATE_BACK_INDEX;
                dirty = true;
            } else {
                selected += 2;
                dirty = true;
            }
        }
        if (pressed & RG_KEY_LEFT) {
            if (selected != STATE_BACK_INDEX && (selected & 1) != 0) {
                selected--;
                dirty = true;
            }
        }
        if (pressed & RG_KEY_RIGHT) {
            if (selected != STATE_BACK_INDEX && (selected & 1) == 0) {
                selected++;
                dirty = true;
            }
        }
        if (pressed & (RG_KEY_A | RG_KEY_START | RG_KEY_SELECT)) {
            open = true;
        }
        if (input.tap) {
            if (stateLayout.back.contains(input.tapX, input.tapY)) {
                selected = STATE_BACK_INDEX;
                dirty = true;
                open = true;
            } else {
                for (int i = 0; i < RG_MENU_STATE_SLOTS; i++) {
                    if (stateLayout.cards[i].contains(input.tapX, input.tapY)) {
                        selected = i;
                        dirty = true;
                        open = true;
                        break;
                    }
                }
            }
        }
        if (open) {
            if (selected == STATE_BACK_INDEX) {
                return 0;
            }
            lastCard = selected;
            const int result = runSlotMenu(input, f, selected);
            if (result != 0) {
                return result;
            }
            dirty = true;
            continue;
        }
        if (dirty) {
            renderMenu(f.width, f.height, [&](gfx::Surface& surface) {
                drawChrome(surface, f, "STATE", "ARROWS  A OPEN  B BACK");
                drawSlotCards(surface, f, selected);
            });
            dirty = false;
        }
        rg_hal_delay_us(16000);
    }
    return 0;
}

void runVideoMenu(MenuInput& input, const MenuFrame& f, uint32_t flags) {
    enum VideoAction { VIDEO_SCALE = 0, VIDEO_SMOOTH, VIDEO_FRAMESKIP, VIDEO_GB, VIDEO_NES, VIDEO_BACK };
    const bool gbPalette = (flags & RG_MENU_FLAG_GB_PALETTE) != 0;
    const bool nesPalette = (flags & RG_MENU_FLAG_NES_PALETTE) != 0;
    int actions[6] = {};
    int count = 0;
    actions[count++] = VIDEO_SCALE;
    actions[count++] = VIDEO_SMOOTH;
    actions[count++] = VIDEO_FRAMESKIP;
    if (gbPalette) actions[count++] = VIDEO_GB;
    if (nesPalette) actions[count++] = VIDEO_NES;
    actions[count++] = VIDEO_BACK;
    int selected = 0;
    bool dirty = true;
    while (!rg_hal_exit_requested()) {
        input.poll();
        const uint32_t pressed = input.pressed;
        if (pressed & RG_KEY_DOWN) {
            selected = (selected + 1) % count;
            dirty = true;
        }
        if (pressed & RG_KEY_UP) {
            selected = (selected + count - 1) % count;
            dirty = true;
        }
        if (pressed & (RG_KEY_B | RG_KEY_MENU)) {
            return;
        }
        int direction = 0;
        if (pressed & RG_KEY_LEFT) direction = -1;
        if (pressed & RG_KEY_RIGHT) direction = 1;
        bool activate = (pressed & (RG_KEY_A | RG_KEY_START | RG_KEY_SELECT)) != 0;
        if (input.tap) {
            gfx::Rect rects[6];
            computeRowRects(f, count, rects);
            for (int i = 0; i < count; i++) {
                if (rects[i].contains(input.tapX, input.tapY)) {
                    selected = i;
                    dirty = true;
                    if (actions[i] == VIDEO_BACK) {
                        activate = false;
                        return;
                    }
                    direction = input.tapX < rects[i].x0 + rects[i].width() / 2 ? -1 : 1;
                    activate = false;
                    break;
                }
            }
        }
        if (activate) {
            if (actions[selected] == VIDEO_BACK) {
                return;
            }
            direction = 1;
        }
        if (direction != 0) {
            switch (actions[selected]) {
                case VIDEO_SCALE: cycleVideoScaleMode(direction); dirty = true; break;
                case VIDEO_SMOOTH: cycleVideoSmooth(direction); dirty = true; break;
                case VIDEO_FRAMESKIP: cycleVideoFrameSkip(direction); dirty = true; break;
                case VIDEO_GB: adjustGbPalette(direction); dirty = true; break;
                case VIDEO_NES: adjustNesPalette(direction); dirty = true; break;
                default: return;
            }
        }
        if (dirty) {
            MenuRow rows[6];
            char values[6][24] = {};
            for (int i = 0; i < count; i++) {
                switch (actions[i]) {
                    case VIDEO_SCALE: rows[i] = { "SCALE", kScaleNames[gVideoScaleMode % 2], true }; break;
                    case VIDEO_SMOOTH: rows[i] = { "SMOOTHING", kSmoothNames[gVideoSmoothMode % 3], true }; break;
                    case VIDEO_FRAMESKIP:
                        std::snprintf(values[i], sizeof(values[i]), "%s",
                                      kFrameSkipNames[gVideoFrameSkip % 3]);
                        rows[i] = { "FRAME SKIP", values[i], true };
                        break;
                    case VIDEO_GB: rows[i] = { "GB PALETTE", kGbPaletteNames[gGbPalette % RG_MENU_GB_PALETTE_COUNT], true }; break;
                    case VIDEO_NES: rows[i] = { "NES PALETTE", kNesPaletteNames[gNesPalette % RG_MENU_NES_PALETTE_COUNT], true }; break;
                    default: rows[i] = { "BACK", nullptr, true }; break;
                }
            }
            renderMenu(f.width, f.height, [&](gfx::Surface& surface) {
                drawListPage(surface, f, "VIDEO", rows, count, selected, "UP/DN  L/R  A OK  B BACK");
            });
            dirty = false;
        }
        rg_hal_delay_us(16000);
    }
}

void runSegaMenu(MenuInput& input, const MenuFrame& f) {
    enum SegaAction { SEGA_FM = 0, SEGA_SPRITE, SEGA_BACK };
    int actions[3] = { SEGA_FM, SEGA_SPRITE, SEGA_BACK };
    constexpr int count = 3;
    int selected = 0;
    bool dirty = true;
    while (!rg_hal_exit_requested()) {
        input.poll();
        const uint32_t pressed = input.pressed;
        if (pressed & RG_KEY_DOWN) {
            selected = (selected + 1) % count;
            dirty = true;
        }
        if (pressed & RG_KEY_UP) {
            selected = (selected + count - 1) % count;
            dirty = true;
        }
        if (pressed & (RG_KEY_B | RG_KEY_MENU)) {
            return;
        }
        int direction = 0;
        if (pressed & RG_KEY_LEFT) direction = -1;
        if (pressed & RG_KEY_RIGHT) direction = 1;
        bool activate = (pressed & (RG_KEY_A | RG_KEY_START | RG_KEY_SELECT)) != 0;
        if (input.tap) {
            gfx::Rect rects[3];
            computeRowRects(f, count, rects);
            for (int i = 0; i < count; i++) {
                if (rects[i].contains(input.tapX, input.tapY)) {
                    selected = i;
                    dirty = true;
                    if (actions[i] == SEGA_BACK) {
                        return;
                    }
                    activate = true;
                    break;
                }
            }
        }
        if (activate) {
            if (actions[selected] == SEGA_BACK) {
                return;
            }
            if (actions[selected] == SEGA_FM) toggleSegaFm();
            else toggleSegaSpriteLimit();
            dirty = true;
            continue;
        }
        if (direction != 0) {
            if (actions[selected] == SEGA_FM) toggleSegaFm();
            else if (actions[selected] == SEGA_SPRITE) toggleSegaSpriteLimit();
            else return;
            dirty = true;
        }
        if (dirty) {
            MenuRow rows[3];
            for (int i = 0; i < count; i++) {
                switch (actions[i]) {
                    case SEGA_FM: rows[i] = { "FM SOUND", gSegaFm ? "ON" : "OFF", true }; break;
                    case SEGA_SPRITE: rows[i] = { "SPRITE LIMIT", gSegaSpriteLimit ? "ON" : "OFF", true }; break;
                    default: rows[i] = { "BACK", nullptr, true }; break;
                }
            }
            renderMenu(f.width, f.height, [&](gfx::Surface& surface) {
                drawListPage(surface, f, "SEGA", rows, count, selected, "UP/DN  L/R  A OK  B BACK");
            });
            dirty = false;
        }
        rg_hal_delay_us(16000);
    }
}

void runInputMenu(MenuInput& input, const MenuFrame& f) {
    enum InputAction { INPUT_TOUCH = 0, INPUT_HANDED, INPUT_BACK };
    int actions[3] = { INPUT_TOUCH, INPUT_HANDED, INPUT_BACK };
    constexpr int count = 3;
    int selected = 0;
    bool dirty = true;
    while (!rg_hal_exit_requested()) {
        input.poll();
        const uint32_t pressed = input.pressed;
        if (pressed & RG_KEY_DOWN) {
            selected = (selected + 1) % count;
            dirty = true;
        }
        if (pressed & RG_KEY_UP) {
            selected = (selected + count - 1) % count;
            dirty = true;
        }
        if (pressed & (RG_KEY_B | RG_KEY_MENU)) {
            return;
        }
        if (pressed & RG_KEY_LEFT) {
            if (actions[selected] == INPUT_TOUCH) {
                adjustTouchMode(-1);
                dirty = true;
            } else if (actions[selected] == INPUT_HANDED) {
                toggleTouchLeftHanded();
                dirty = true;
            }
        }
        if (pressed & RG_KEY_RIGHT) {
            if (actions[selected] == INPUT_TOUCH) {
                adjustTouchMode(1);
                dirty = true;
            } else if (actions[selected] == INPUT_HANDED) {
                toggleTouchLeftHanded();
                dirty = true;
            }
        }
        bool activate = (pressed & (RG_KEY_A | RG_KEY_START | RG_KEY_SELECT)) != 0;
        if (input.tap) {
            gfx::Rect rects[3];
            computeRowRects(f, count, rects);
            for (int i = 0; i < count; i++) {
                if (rects[i].contains(input.tapX, input.tapY)) {
                    selected = i;
                    dirty = true;
                    const int action = actions[i];
                    if (action == INPUT_TOUCH) {
                        adjustTouchMode(input.tapX < rects[i].x0 + rects[i].width() / 2 ? -1 : 1);
                    } else if (action == INPUT_HANDED) {
                        toggleTouchLeftHanded();
                    } else {
                        return;
                    }
                    activate = false;
                    break;
                }
            }
        }
        if (activate) {
            switch (actions[selected]) {
                case INPUT_TOUCH: adjustTouchMode(1); dirty = true; break;
                case INPUT_HANDED: toggleTouchLeftHanded(); dirty = true; break;
                default:
                    return;
            }
        }
        if (dirty) {
            MenuRow rows[3] = {
                { "TOUCH", kTouchModeNames[rg_hal_get_touch_overlay_mode() % 3], true },
                { "LEFT HANDED", rg_hal_get_touch_left_handed() ? "ON" : "OFF", true },
                { "BACK", nullptr, true },
            };
            renderMenu(f.width, f.height, [&](gfx::Surface& surface) {
                drawListPage(surface, f, "INPUT", rows, count, selected, "UP/DN  L/R  A OK  B BACK");
            });
            dirty = false;
        }
        rg_hal_delay_us(16000);
    }
}

} // namespace

extern "C" {

void rg_menu_load_settings(void) {
    rg_settings_t settings;
    rg_settings_load(&settings);
    gVolume = settings.volume;
    gGbPalette = settings.gb_palette;
    gNesPalette = settings.nes_palette;
    gAudioMuted = settings.audio_muted != 0;
    gSegaFm = settings.sega_fm != 0;
    gSegaSpriteLimit = settings.sega_sprite_limit != 0;
    gVideoScaleMode = settings.video_scale_mode;
    gVideoSmoothMode = settings.video_smooth;
    gVideoFrameSkip = settings.video_frame_skip;
    rg_hal_set_audio_volume(gVolume);
    rg_hal_set_audio_muted(gAudioMuted);
    rg_hal_set_frame_skip_mode(gVideoFrameSkip);
    for (int i = 0; i < RG_SETTINGS_KEYMAP_COUNT; i++) {
        rg_hal_set_key_binding(static_cast<rg_keymap_action_t>(i), settings.key_bindings[i]);
    }
    rg_hal_set_touch_overlay_mode(settings.touch_overlay);
    rg_hal_set_touch_left_handed(settings.touch_left_handed != 0);
    rg_hal_log(RG_LOG_INFO, "settings loaded: volume=%u muted=%d gb_palette=%u nes_palette=%u sega(fm=%d sprites=%d) touch=%u handed=%d scale=%u",
               static_cast<unsigned>(gVolume), gAudioMuted ? 1 : 0, static_cast<unsigned>(gGbPalette),
               static_cast<unsigned>(gNesPalette), gSegaFm ? 1 : 0, gSegaSpriteLimit ? 1 : 0,
               static_cast<unsigned>(settings.touch_overlay), static_cast<unsigned>(settings.touch_left_handed),
               static_cast<unsigned>(gVideoScaleMode));
}

uint8_t rg_menu_get_volume(void) {
    return gVolume;
}

uint8_t rg_menu_get_gb_palette(void) {
    return gGbPalette;
}

uint8_t rg_menu_get_nes_palette(void) {
    return gNesPalette;
}

bool rg_menu_get_sega_fm(void) {
    return gSegaFm;
}

bool rg_menu_get_sega_sprite_limit(void) {
    return gSegaSpriteLimit;
}

uint8_t rg_menu_get_scale_mode(void) {
    return gVideoScaleMode;
}

void rg_menu_set_state_slots(uint32_t slot_mask) {
    gStateSlotMask = slot_mask;
}

int rg_menu_get_state_slot(void) {
    return gSelectedStateSlot;
}

rg_menu_result_t rg_menu_run(int frame_width, int frame_height, const char* title, uint32_t flags) {
    enum MainAction {
        ACT_RESUME = 0, ACT_VOLUME, ACT_MUTE, ACT_VIDEO, ACT_INPUT, ACT_SEGA, ACT_STATE, ACT_QUIT
    };
    const bool segaOptions = (flags & RG_MENU_FLAG_SEGA) != 0;
    const bool stateOptions = (flags & RG_MENU_FLAG_STATES) != 0;
    int actions[8] = {};
    int itemCount = 0;
    actions[itemCount++] = ACT_RESUME;
    actions[itemCount++] = ACT_VOLUME;
    actions[itemCount++] = ACT_MUTE;
    actions[itemCount++] = ACT_VIDEO;
    if (segaOptions) actions[itemCount++] = ACT_SEGA;
    actions[itemCount++] = ACT_INPUT;
    if (stateOptions) actions[itemCount++] = ACT_STATE;
    actions[itemCount++] = ACT_QUIT;

    const MenuFrame f = computeFrame(frame_width, frame_height);
    const char* menuTitle = (title != nullptr && title[0] != '\0') ? title : "PAUSED";
    int selected = 0;
    MenuInput input;
    bool dirty = true;
    gSelectedStateSlot = 0;
    rg_hal_set_menu_mode(true);
    rg_hal_log(RG_LOG_INFO, "menu opened: %s", menuTitle);

    while (!rg_hal_exit_requested()) {
        input.poll();
        const uint32_t pressed = input.pressed;
        int direction = 0;
        bool doAction = false;

        if (pressed & RG_KEY_DOWN) {
            selected = (selected + 1) % itemCount;
            dirty = true;
        }
        if (pressed & RG_KEY_UP) {
            selected = (selected + itemCount - 1) % itemCount;
            dirty = true;
        }
        const int currentAction = actions[selected];
        if (pressed & RG_KEY_LEFT) {
            if (currentAction == ACT_VOLUME) {
                adjustVolume(-1);
                dirty = true;
            }
        }
        if (pressed & RG_KEY_RIGHT) {
            if (currentAction == ACT_VOLUME) {
                adjustVolume(1);
                dirty = true;
            }
        }
        if (pressed & (RG_KEY_A | RG_KEY_START | RG_KEY_SELECT)) {
            if (currentAction == ACT_VOLUME) {
                adjustVolume(1);
                dirty = true;
            } else {
                doAction = true;
            }
        }
        if (pressed & (RG_KEY_B | RG_KEY_MENU)) {
            waitInputIdle(input, 1200);
            rg_hal_set_menu_mode(false);
            return RG_MENU_RESUME;
        }
        if (input.tap) {
            gfx::Rect rects[8];
            computeRowRects(f, itemCount, rects);
            for (int i = 0; i < itemCount; i++) {
                if (!rects[i].contains(input.tapX, input.tapY)) {
                    continue;
                }
                selected = i;
                dirty = true;
                const int action = actions[selected];
                if (action == ACT_VOLUME) {
                    direction = input.tapX < rects[i].x0 + rects[i].width() / 2 ? -1 : 1;
                } else if (action == ACT_MUTE) {
                    toggleMute();
                } else {
                    doAction = true;
                }
                break;
            }
        }
        if (direction != 0) {
            adjustVolume(direction);
        }
        if (doAction) {
            const int action = actions[selected];
            if (action == ACT_RESUME) {
                waitInputIdle(input, 1200);
                rg_hal_set_menu_mode(false);
                return RG_MENU_RESUME;
            }
            if (action == ACT_QUIT) {
                rg_hal_set_menu_mode(false);
                return RG_MENU_QUIT;
            }
            if (action == ACT_MUTE) {
                toggleMute();
                dirty = true;
            } else if (action == ACT_VIDEO) {
                runVideoMenu(input, f, flags);
                dirty = true;
                continue;
            } else if (action == ACT_SEGA) {
                runSegaMenu(input, f);
                dirty = true;
                continue;
            } else if (action == ACT_INPUT) {
                runInputMenu(input, f);
                dirty = true;
                continue;
            } else if (action == ACT_STATE) {
                const int stateResult = runStateMenu(input, f);
                if (stateResult != 0) {
                    waitInputIdle(input, 1200);
                    rg_hal_set_menu_mode(false);
                    return static_cast<rg_menu_result_t>(stateResult);
                }
                dirty = true;
                continue;
            }
        }

        if (dirty) {
            MenuRow rows[8];
            char valueText[8][16] = {};
            for (int i = 0; i < itemCount; i++) {
                switch (actions[i]) {
                    case ACT_RESUME: rows[i] = { "RESUME", nullptr, true }; break;
                    case ACT_VOLUME:
                        std::snprintf(valueText[i], sizeof(valueText[i]), "%u%%", static_cast<unsigned>(gVolume));
                        rows[i] = { "VOLUME", valueText[i], true };
                        break;
                    case ACT_MUTE: rows[i] = { "MUTE", gAudioMuted ? "ON" : "OFF", true }; break;
                    case ACT_VIDEO: rows[i] = { "VIDEO", nullptr, true }; break;
                    case ACT_SEGA: rows[i] = { "SEGA", nullptr, true }; break;
                    case ACT_INPUT: rows[i] = { "INPUT", nullptr, true }; break;
                    case ACT_STATE: rows[i] = { "STATE", nullptr, true }; break;
                    case ACT_QUIT: rows[i] = { "QUIT", nullptr, true }; break;
                    default: break;
                }
            }
            renderMenu(f.width, f.height, [&](gfx::Surface& surface) {
                drawListPage(surface, f, menuTitle, rows, itemCount, selected, "UP/DN  L/R  A OK  B BACK");
            });
            dirty = false;
        }
        rg_hal_delay_us(16000);
    }
    rg_hal_set_menu_mode(false);
    return RG_MENU_QUIT;
}

} // extern "C"
