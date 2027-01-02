// SPDX-License-Identifier: GPL-3.0-only
/* hal_input.cpp: part of the Retro Lab Tactility HAL. */
#include "hal_internal.h"

namespace retrolab_hal {

void pushRawKeyPress(uint32_t code) {
    if (code == 0) {
        return;
    }
    if (gRawKeyCount == RAW_KEY_QUEUE_SIZE) {
        gRawKeyHead = (gRawKeyHead + 1) % RAW_KEY_QUEUE_SIZE;
        gRawKeyCount--;
    }
    gRawKeyQueue[(gRawKeyHead + gRawKeyCount) % RAW_KEY_QUEUE_SIZE] = code;
    gRawKeyCount++;
}

bool keyMatchesBinding(uint32_t binding, uint32_t key) {
    if (binding == key) {
        return true;
    }
    if (binding >= 'a' && binding <= 'z') {
        return key == binding - 'a' + 'A';
    }
    if (binding >= 'A' && binding <= 'Z') {
        return key == binding - 'A' + 'a';
    }
    if (binding == 10 && key == '\r') {
        return true;
    }
    if (binding == '\r' && key == 10) {
        return true;
    }
    return false;
}

void loadInputOptions() {
    rg_settings_t settings;
    rg_settings_load(&settings);
    for (int i = 0; i < RG_SETTINGS_KEYMAP_COUNT; i++) {
        if (settings.key_bindings[i] != 0) {
            gKeyBindings[i] = settings.key_bindings[i];
        }
        if (settings.gamepad_bindings[i] < GAMEPAD_BUTTON_MAX &&
            settings.gamepad_bindings[i] != GAMEPAD_BUTTON_GUIDE) {
            gGamepadBindings[i] = settings.gamepad_bindings[i];
        }
    }
    gTouchOverlayMode = settings.touch_overlay <= 2 ? settings.touch_overlay : 0;
    gTouchLeftHanded = settings.touch_left_handed != 0;
    gVideoScaleMode = settings.video_scale_mode <= 1 ? settings.video_scale_mode : 0;
    gVideoSmoothMode = settings.video_smooth <= 2 ? settings.video_smooth : 0;
    gFrameSkipMode = settings.video_frame_skip <= 2 ? settings.video_frame_skip : 0;
}

uint32_t mapKeyToBit(uint32_t key) {
    /* Arrow keys are fixed secondary bindings for the d-pad. */
    if (key == CODEPOINT_ARROW_UP) return RG_KEY_UP;
    if (key == CODEPOINT_ARROW_DOWN) return RG_KEY_DOWN;
    if (key == CODEPOINT_ARROW_LEFT) return RG_KEY_LEFT;
    if (key == CODEPOINT_ARROW_RIGHT) return RG_KEY_RIGHT;
    if (keyMatchesBinding(gKeyBindings[RG_KEYMAP_UP], key)) return RG_KEY_UP;
    if (keyMatchesBinding(gKeyBindings[RG_KEYMAP_DOWN], key)) return RG_KEY_DOWN;
    if (keyMatchesBinding(gKeyBindings[RG_KEYMAP_LEFT], key)) return RG_KEY_LEFT;
    if (keyMatchesBinding(gKeyBindings[RG_KEYMAP_RIGHT], key)) return RG_KEY_RIGHT;
    if (keyMatchesBinding(gKeyBindings[RG_KEYMAP_A], key)) return RG_KEY_A;
    if (keyMatchesBinding(gKeyBindings[RG_KEYMAP_B], key)) return RG_KEY_B;
    if (keyMatchesBinding(gKeyBindings[RG_KEYMAP_X], key)) return RG_KEY_X;
    if (keyMatchesBinding(gKeyBindings[RG_KEYMAP_Y], key)) return RG_KEY_Y;
    if (keyMatchesBinding(gKeyBindings[RG_KEYMAP_L], key)) return RG_KEY_L;
    if (keyMatchesBinding(gKeyBindings[RG_KEYMAP_R], key)) return RG_KEY_R;
    if (keyMatchesBinding(gKeyBindings[RG_KEYMAP_START], key)) return RG_KEY_START;
    if (keyMatchesBinding(gKeyBindings[RG_KEYMAP_SELECT], key)) return RG_KEY_SELECT;
    if (key == CODEPOINT_ESCAPE || key == 'q' || key == 'Q') return RG_KEY_MENU;
    return 0;
}

uint32_t keyboardMask() {
    uint32_t mask = 0;
    for (int i = 0; i < gInput.heldKeyCount; i++) {
        if (gInput.heldKeys[i].pressed) {
            mask |= gInput.heldKeys[i].keyBit;
        }
    }
    return mask;
}

void hideTouchOverlay() {
    if (!gTouchOverlayVisible) {
        return;
    }
    gTouchOverlayVisible = false;
    if (gTouchPanelOverlay) {
        gOverlayErasePending = true;
        // Software/hardware flip targets alternate between two output buffers; erase both so
        // stale controls can't flash back on the next flipped frame.
        gOverlayEraseFrames = 2;
    }
}

void handleKeyboardKey(const KeyboardKeyData& data) {
    if (data.key == 0 && data.hid_keycode == 0) return;
    const uint32_t identity = data.hid_keycode != 0 ? (0x10000u | data.hid_keycode) : data.key;
    if (data.pressed) {
        pushRawKeyPress(data.key);
        // Any keyboard press means the player switched to physical controls.
        if (gTouchOverlayMode != 1) {
            hideTouchOverlay();
        }
        for (int i = 0; i < gInput.heldKeyCount; i++) {
            if (gInput.heldKeys[i].identity == identity) {
                auto& held = gInput.heldKeys[i];
                held.code = data.key;
                held.keyBit = mapKeyToBit(data.key);
                held.modifiers = data.modifiers;
                held.hidKeycode = data.hid_keycode;
                held.releaseFrames = 0;
                held.pressed = true;
                gInput.keyMask = keyboardMask();
                return; // some drivers repeat held keys
            }
        }
        if (gInput.heldKeyCount < 16) {
            gInput.heldKeys[gInput.heldKeyCount++] = {
                identity, data.key, mapKeyToBit(data.key), data.modifiers, data.hid_keycode, 0, true
            };
        }
    } else {
        for (int i = 0; i < gInput.heldKeyCount; i++) {
            auto& held = gInput.heldKeys[i];
            if (held.identity == identity) {
                held.pressed = false;
                held.keyBit = 0;
                held.releaseFrames = 3;
                break;
            }
        }
    }
    gInput.keyMask = keyboardMask();
}

int clampInt(int value, int low, int high) {
    return value < low ? low : (value > high ? high : value);
}

int textWidth(const char* text, int scale) {
    int width = 0;
    for (size_t i = 0; text[i] != '\0'; i++) {
        width += gfx::FONT_5X7.advanceFor(text[i]) * scale;
    }
    return width;
}

/**
 * Computes the on-screen touch control geometry in a view-space (landscape user orientation).
 * With a game rectangle and wide enough letterbox margins, the controls live in the margins so
 * they never cover gameplay; otherwise they overlay the corners with translucent fills.
 */
TouchLayout computeTouchLayout(int spaceW, int spaceH, const gfx::Rect* gameRect) {
    TouchLayout layout;
    layout.spaceW = spaceW;
    layout.spaceH = spaceH;
    const int unit = spaceW < spaceH ? spaceW : spaceH;
    layout.unit = unit;
    layout.margin = clampInt(unit / 30, 4, 40);
    layout.dpadCell = clampInt(unit * 70 / 1000, 14, 52);
    const int radius = clampInt(unit * 100 / 1000, 18, 76);
    layout.aR = radius;
    layout.bR = radius;
    layout.textScale = clampInt(unit / 170, 1, 6);
    layout.buttonTextScale = clampInt(unit / 140, 1, 6);

    const int labelH = gfx::FONT_5X7.glyphHeight * layout.textScale;
    const int padX = clampInt(unit / 55, 6, 24);
    const int padY = clampInt(unit / 100, 4, 12);
    const int controlH = clampInt(labelH + padY * 2, 20, 64);
    layout.selH = layout.startH = layout.exitH = controlH;
    layout.selW = std::max(controlH, textWidth("SEL", layout.textScale) + padX * 2);
    layout.startW = std::max(controlH, textWidth("STA", layout.textScale) + padX * 2);
    layout.exitW = std::max(controlH, textWidth("M", layout.textScale) + padX * 2);
    const int gap = clampInt(layout.margin / 3, 4, 12);

    const int dx = radius * 3 / 10;
    const int dy = radius * 135 / 100;
    const int dpadSize = layout.dpadCell * 3;

    // One consistent arrangement on every panel:
    //   SELECT / START form a centered pair along the top edge;
    //   D-pad on the left, A/B cluster on the right, M (menu) top-right.
    // Wide panels with enough side margin place the D-pad and A/B cluster outside gameplay;
    // compact panels anchor them over the frame corners. The SELECT/START pair and M stay in the
    // same top positions on both layouts.
    const int pairW = layout.selW + gap + layout.startW;
    int pairX = (spaceW - pairW) / 2;
    if (pairX < layout.margin) {
        pairX = layout.margin;
    }
    if (pairX + pairW > spaceW - layout.margin) {
        pairX = std::max(0, spaceW - layout.margin - pairW);
    }
    layout.selX = pairX;
    layout.selY = layout.margin;
    layout.startX = pairX + layout.selW + gap;
    layout.startY = layout.margin;
    layout.exitX = spaceW - layout.margin - layout.exitW;
    layout.exitY = layout.margin;

    bool side = false;
    if (gameRect != nullptr) {
        const int leftMargin = gameRect->x0;
        const int rightMargin = spaceW - gameRect->x1;
        const int abHalfWidth = radius + dx;
        const bool leftFits = leftMargin >= dpadSize + layout.margin;
        const bool rightFits = rightMargin >= abHalfWidth * 2 + layout.margin * 2;
        const bool verticalFits = spaceH >= (radius + dy) * 2 + layout.margin * 2 &&
            spaceH >= dpadSize + layout.margin * 2;
        side = leftFits && rightFits && verticalFits;
    }
    layout.sideMargins = side;

    if (side) {
        const int leftMargin = gameRect->x0;
        const int rightMargin = spaceW - gameRect->x1;
        layout.dpadX = (leftMargin - dpadSize) / 2;
        layout.dpadY = (spaceH - dpadSize) / 2;
        const int clusterX = gameRect->x1 + rightMargin / 2;
        const int clusterY = spaceH / 2;
        layout.aCx = clusterX + dx;
        layout.aCy = clusterY - dy;
        layout.bCx = clusterX - dx;
        layout.bCy = clusterY + dy;
    } else {
        layout.dpadX = layout.margin;
        layout.dpadY = spaceH - layout.margin - dpadSize;
        layout.aCx = spaceW - layout.margin - radius;
        layout.aCy = spaceH - layout.margin - radius - dy * 2;
        layout.bCx = layout.aCx - dx * 2;
        layout.bCy = spaceH - layout.margin - radius;
    }
    if (gTouchShoulders) {
        if (side) {
            const int w = clampInt(radius * 2, 44, 110);
            const int h = clampInt(radius * 7 / 10, 24, 56);
            const int y = layout.selY + layout.selH + gap * 2;
            const int leftCenter = gameRect->x0 / 2;
            const int rightCenter = gameRect->x1 + (spaceW - gameRect->x1) / 2;
            const int maxX = std::max(layout.margin, spaceW - layout.margin - w);
            layout.lX = clampInt(leftCenter - w / 2, layout.margin, maxX);
            layout.rX = clampInt(rightCenter - w / 2, layout.margin, maxX);
            layout.lY = layout.rY = y;
            layout.lW = layout.rW = w;
            layout.lH = layout.rH = h;
        } else {
            const int w = clampInt(layout.dpadCell * 2, 30, 88);
            const int h = clampInt(layout.dpadCell * 6 / 5, 18, 44);
            const int y = layout.selY + layout.selH + gap;
            layout.lX = layout.margin;
            layout.rX = spaceW - layout.margin - w;
            layout.lY = layout.rY = y;
            layout.lW = layout.rW = w;
            layout.lH = layout.rH = h;
        }
    }
    return layout;
}

void invalidateTouchOverlayCaches() {
    gDirectOverlayCacheValid = false;
    gDirectOverlayCachedMask = 0;
    gDirectOverlayCachedExit = false;
    gHwFbOverlayOn[0] = false;
    gHwFbOverlayOn[1] = false;
    gHwFbOverlayEraseAll[0] = true;
    gHwFbOverlayEraseAll[1] = true;
    if (gTouchPanelOverlay) {
        gOverlayErasePending = true;
        gOverlayEraseFrames = 2;
    }
}

void applyTouchLayout(int spaceW, int spaceH, const gfx::Rect* gameRect) {
    gTouchLayoutParams.spaceW = spaceW;
    gTouchLayoutParams.spaceH = spaceH;
    gTouchLayoutParams.hasGameRect = gameRect != nullptr;
    if (gameRect != nullptr) {
        gTouchLayoutParams.gameRect = *gameRect;
    }
    gTouchLayout = computeTouchLayout(spaceW, spaceH, gameRect);
    if (gTouchLeftHanded) {
        gTouchLayout.dpadX = spaceW - (gTouchLayout.dpadX + gTouchLayout.dpadCell * 3);
        gTouchLayout.aCx = spaceW - 1 - gTouchLayout.aCx;
        gTouchLayout.bCx = spaceW - 1 - gTouchLayout.bCx;
        gTouchLayout.selX = spaceW - (gTouchLayout.selX + gTouchLayout.selW);
        gTouchLayout.startX = spaceW - (gTouchLayout.startX + gTouchLayout.startW);
        gTouchLayout.exitX = spaceW - (gTouchLayout.exitX + gTouchLayout.exitW);
        gTouchLayout.lX = spaceW - (gTouchLayout.lX + gTouchLayout.lW);
        gTouchLayout.rX = spaceW - (gTouchLayout.rX + gTouchLayout.rW);
    }
    invalidateTouchOverlayCaches();
}

void rebuildTouchLayout() {
    if (gTouchLayoutParams.spaceW <= 0 || gTouchLayoutParams.spaceH <= 0) {
        return;
    }
    const gfx::Rect rect = gTouchLayoutParams.gameRect;
    applyTouchLayout(gTouchLayoutParams.spaceW, gTouchLayoutParams.spaceH,
                     gTouchLayoutParams.hasGameRect ? &rect : nullptr);
}

bool inRect(int px, int py, int x, int y, int w, int h) {
    return px >= x && py >= y && px < x + w && py < y + h;
}

bool inCircle(int px, int py, int cx, int cy, int radius) {
    const int dx = px - cx;
    const int dy = py - cy;
    return dx * dx + dy * dy <= radius * radius;
}

uint32_t touchMaskAtSpace(int px, int py, const TouchLayout& layout) {
    const int expand = std::max(4, layout.unit / 40);
    if (inRect(px, py, layout.exitX - expand, layout.exitY - expand,
            layout.exitW + expand * 2, layout.exitH + expand * 2)) {
        gInput.touchExit = true;
        return RG_KEY_MENU;
    }
    uint32_t mask = 0;
    const int reach = layout.aR * 115 / 100;
    if (inCircle(px, py, layout.aCx, layout.aCy, reach)) mask |= RG_KEY_A;
    if (inCircle(px, py, layout.bCx, layout.bCy, reach)) mask |= RG_KEY_B;
    if (inRect(px, py, layout.selX - expand, layout.selY - expand,
            layout.selW + expand * 2, layout.selH + expand * 2)) {
        mask |= RG_KEY_SELECT;
    }
    if (inRect(px, py, layout.startX - expand, layout.startY - expand,
            layout.startW + expand * 2, layout.startH + expand * 2)) {
        mask |= RG_KEY_START;
    }
    if (layout.lW > 0 && inRect(px, py, layout.lX - expand, layout.lY - expand,
            layout.lW + expand * 2, layout.lH + expand * 2)) {
        mask |= RG_KEY_L;
    }
    if (layout.rW > 0 && inRect(px, py, layout.rX - expand, layout.rY - expand,
            layout.rW + expand * 2, layout.rH + expand * 2)) {
        mask |= RG_KEY_R;
    }
    const int centerX = layout.dpadX + layout.dpadCell * 3 / 2;
    const int centerY = layout.dpadY + layout.dpadCell * 3 / 2;
    const int dx = px - centerX;
    const int dy = py - centerY;
    const int dpadReach = layout.dpadCell * 17 / 10;
    if (dx >= -dpadReach && dx <= dpadReach && dy >= -dpadReach && dy <= dpadReach) {
        if (dx == 0 && dy == 0) {
            // Dead centre: ignore so resting a thumb there does not press a direction.
        } else if (dx * dx + dy * dy <= dpadReach * dpadReach || std::abs(dx) <= layout.dpadCell ||
                   std::abs(dy) <= layout.dpadCell) {
            if (std::abs(dx) > std::abs(dy)) {
                mask |= dx < 0 ? RG_KEY_LEFT : RG_KEY_RIGHT;
            } else {
                mask |= dy < 0 ? RG_KEY_UP : RG_KEY_DOWN;
            }
        }
    }
    return mask;
}

bool mapTouchToFrame(uint16_t panelX, uint16_t panelY, int& outX, int& outY) {
    if (gPresentWidth == 0 || gPresentHeight == 0 || gFrameRect.width() <= 0 || gFrameRect.height() <= 0) {
        return false;
    }
    const float w = static_cast<float>(gPresentWidth);
    const float h = static_cast<float>(gPresentHeight);
    const float lx = static_cast<float>(panelX) - static_cast<float>(gFrameRect.x0);
    const float ly = static_cast<float>(panelY) - static_cast<float>(gFrameRect.y0);
    const float cw = static_cast<float>(gFrameRect.width());
    const float ch = static_cast<float>(gFrameRect.height());
    float x, y;
    switch (gRotationTurns) {
        case 1:
            x = (ch - 1.0f - ly) * w / ch;
            y = lx * h / cw;
            break;
        case 2:
            x = (cw - 1.0f - lx) * w / cw;
            y = (ch - 1.0f - ly) * h / ch;
            break;
        case 3:
            x = ly * w / ch;
            y = (cw - 1.0f - lx) * h / cw;
            break;
        default:
            x = lx * w / cw;
            y = ly * h / ch;
            break;
    }
    // Touches on the letterbox bars clamp to the nearest frame edge, like Hypersonic does.
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x > w - 1) x = w - 1;
    if (y > h - 1) y = h - 1;
    outX = static_cast<int>(x);
    outY = static_cast<int>(y);
    return true;
}

bool mapPanelToCore(uint16_t panelX, uint16_t panelY, int& outX, int& outY) {
    if (gWidth == 0 || gHeight == 0 || gFrameRect.width() <= 0 || gFrameRect.height() <= 0) {
        return false;
    }
    const float w = static_cast<float>(gWidth);
    const float h = static_cast<float>(gHeight);
    const float lx = static_cast<float>(panelX) - static_cast<float>(gFrameRect.x0);
    const float ly = static_cast<float>(panelY) - static_cast<float>(gFrameRect.y0);
    const float cw = static_cast<float>(gFrameRect.width());
    const float ch = static_cast<float>(gFrameRect.height());
    float x = 0.0f;
    float y = 0.0f;
    switch (gRotationTurns & 3) {
        case 1:
            x = (ch - 1.0f - ly) * w / ch;
            y = lx * h / cw;
            break;
        case 2:
            x = (cw - 1.0f - lx) * w / cw;
            y = (ch - 1.0f - ly) * h / ch;
            break;
        case 3:
            x = ly * w / ch;
            y = (cw - 1.0f - lx) * h / cw;
            break;
        default:
            x = lx * w / cw;
            y = ly * h / ch;
            break;
    }
    if (x < 0.0f || y < 0.0f || x >= w || y >= h) {
        return false;
    }
    int ix = static_cast<int>(x);
    int iy = static_cast<int>(y);
    if (ix < 0) ix = 0;
    if (iy < 0) iy = 0;
    if (ix >= gWidth) ix = gWidth - 1;
    if (iy >= gHeight) iy = gHeight - 1;
    outX = ix;
    outY = iy;
    return true;
}

bool readFirstTouchPoint(uint16_t& outX, uint16_t& outY) {
    struct Context {
        uint16_t x = 0;
        uint16_t y = 0;
        bool found = false;
    } context;
    device_for_each_of_type(&TOUCH_TYPE, &context, [](Device* device, void* raw) -> bool {
        auto* ctx = static_cast<Context*>(raw);
        if (!device_is_ready(device)) {
            return true;
        }
        touch_read_data(device, 0);
        uint16_t xs[1] = {};
        uint16_t ys[1] = {};
        uint16_t strengths[1] = {};
        uint8_t count = 0;
        if (touch_get_touched_points(device, xs, ys, strengths, &count, 1) && count > 0) {
            ctx->x = xs[0];
            ctx->y = ys[0];
            ctx->found = true;
            return false;
        }
        return true;
    });
    if (!context.found) {
        return false;
    }
    outX = context.x;
    outY = context.y;
    return true;
}

void panelPointToView(int panelX, int panelY, int panelW, int panelH, int rotation, int& viewX, int& viewY) {
    switch (rotation & 3) {
        case 1:
            viewX = panelH - 1 - panelY;
            viewY = panelX;
            break;
        case 2:
            viewX = panelW - 1 - panelX;
            viewY = panelH - 1 - panelY;
            break;
        case 3:
            viewX = panelY;
            viewY = panelW - 1 - panelX;
            break;
        default:
            viewX = panelX;
            viewY = panelY;
            break;
    }
}

gfx::Rect panelRectToView(const gfx::Rect& rect, int panelW, int panelH, int rotation) {
    if (rect.empty()) {
        return {};
    }
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    panelPointToView(rect.x0, rect.y0, panelW, panelH, rotation, x0, y0);
    panelPointToView(rect.x1 - 1, rect.y1 - 1, panelW, panelH, rotation, x1, y1);
    if (x0 > x1) std::swap(x0, x1);
    if (y0 > y1) std::swap(y0, y1);
    return { x0, y0, x1 + 1, y1 + 1 };
}

gfx::Rect viewRectToPanel(const gfx::Rect& rect, int panelW, int panelH, int rotation) {
    switch (rotation & 3) {
        case 1:
            return { rect.y0, panelH - rect.x1, rect.y1, panelH - rect.x0 };
        case 2:
            return { panelW - rect.x1, panelH - rect.y1, panelW - rect.x0, panelH - rect.y0 };
        case 3:
            return { panelW - rect.y1, rect.x0, panelW - rect.y0, rect.x1 };
        default:
            return rect;
    }
}

bool mapTouchToSpace(uint16_t panelX, uint16_t panelY, int& outX, int& outY) {
    if (gTouchPanelOverlay) {
        panelPointToView(panelX, panelY, gPanelWidth, gPanelHeight, gRotationTurns, outX, outY);
        return outX >= 0 && outY >= 0 && outX < gViewWidth && outY < gViewHeight;
    }
    return mapTouchToFrame(panelX, panelY, outX, outY);
}

void pollEvents() {
    if (!gEventSubscribed) {
        return;
    }
    AppEvent event {};
    while (app_event_poll(&gEventSubscription, &event) == ERROR_NONE) {
        if (event.type == APP_EVENT_CLOSE) {
            gExitRequested = true;
        }
    }
}

uint32_t pollGamepads() {
    constexpr int STICK_THRESHOLD = 12000;
    struct CombinedState {
        uint32_t mask = 0;
        bool start = false;
        bool back = false;
        bool guide = false;
        bool menuCombo = false;
    } combined;
    device_for_each_of_type(&GAMEPAD_TYPE, &combined, [](Device* device, void* context) -> bool {
        auto* result = static_cast<CombinedState*>(context);
        GamepadState pad {};
        if (!device_is_ready(device) || gamepad_get_state(device, &pad) != ERROR_NONE) {
            return true;
        }
        const auto pressed = [&pad](GamepadButton button) { return gamepad_state_is_pressed(&pad, button); };
        const uint32_t buttons = pad.buttons;
        if (buttons == 0 && pad.axes[GAMEPAD_AXIS_LEFT_X] == 0 && pad.axes[GAMEPAD_AXIS_LEFT_Y] == 0) {
            return true;
        }
        const auto buttonDown = [&pad, buttons](uint8_t button) {
            return button < GAMEPAD_BUTTON_MAX && (buttons & (1UL << button)) != 0 &&
                gamepad_state_is_pressed(&pad, static_cast<GamepadButton>(button));
        };
        uint32_t mask = 0;
        if (buttonDown(gGamepadBindings[RG_KEYMAP_UP])) mask |= RG_KEY_UP;
        if (buttonDown(gGamepadBindings[RG_KEYMAP_DOWN])) mask |= RG_KEY_DOWN;
        if (buttonDown(gGamepadBindings[RG_KEYMAP_LEFT])) mask |= RG_KEY_LEFT;
        if (buttonDown(gGamepadBindings[RG_KEYMAP_RIGHT])) mask |= RG_KEY_RIGHT;
        if (buttonDown(gGamepadBindings[RG_KEYMAP_A])) mask |= RG_KEY_A;
        if (buttonDown(gGamepadBindings[RG_KEYMAP_B])) mask |= RG_KEY_B;
        if (buttonDown(gGamepadBindings[RG_KEYMAP_X])) mask |= RG_KEY_X;
        if (buttonDown(gGamepadBindings[RG_KEYMAP_Y])) mask |= RG_KEY_Y;
        if (buttonDown(gGamepadBindings[RG_KEYMAP_L])) mask |= RG_KEY_L;
        if (buttonDown(gGamepadBindings[RG_KEYMAP_R])) mask |= RG_KEY_R;
        if (buttonDown(gGamepadBindings[RG_KEYMAP_START])) mask |= RG_KEY_START;
        if (buttonDown(gGamepadBindings[RG_KEYMAP_SELECT])) mask |= RG_KEY_SELECT;
        // Left stick stays a fixed secondary d-pad input.
        const int leftX = pad.axes[GAMEPAD_AXIS_LEFT_X];
        const int leftY = pad.axes[GAMEPAD_AXIS_LEFT_Y];
        if (leftX < -STICK_THRESHOLD) mask |= RG_KEY_LEFT;
        else if (leftX > STICK_THRESHOLD) mask |= RG_KEY_RIGHT;
        if (leftY < -STICK_THRESHOLD) mask |= RG_KEY_UP;
        else if (leftY > STICK_THRESHOLD) mask |= RG_KEY_DOWN;
        result->mask |= mask;

        const bool start = pressed(GAMEPAD_BUTTON_START);
        const bool back = pressed(GAMEPAD_BUTTON_BACK);
        if (start && back) {
            result->menuCombo = true;
        } else {
            result->start |= start;
            result->back |= back;
        }
        result->guide |= pressed(GAMEPAD_BUTTON_GUIDE);
        return true;
    });

    uint32_t mask = combined.mask;
    // Start+Back is the menu shortcut for pads without a usable Guide button. Once it is
    // recognized, swallow whichever button is released first until both are up: otherwise
    // releasing one side turns the other into a fresh Start/Select press, and the menu treats
    // that as a confirm (closing it immediately on RESUME).
    static bool menuComboLatched = false;
    if (combined.menuCombo) {
        mask = (mask & ~(RG_KEY_START | RG_KEY_SELECT)) | RG_KEY_MENU;
        menuComboLatched = true;
    } else if (menuComboLatched) {
        mask &= ~(RG_KEY_START | RG_KEY_SELECT);
        if (!combined.start && !combined.back) {
            menuComboLatched = false;
        }
    } else if (combined.guide) {
        mask = (mask & ~(RG_KEY_START | RG_KEY_SELECT)) | RG_KEY_MENU;
    }
    return mask;
}

void pollInput() {
    pollEvents();

    // Release latches must expire even when the active app never asks for raw matrix keys.
    // Keep the release frame plus two following input frames for ZX's frame-based scanner.
    for (int i = 0; i < gInput.heldKeyCount;) {
        auto& held = gInput.heldKeys[i];
        if (held.pressed) {
            i++;
            continue;
        }
        if (held.releaseFrames > 0) held.releaseFrames--;
        if (held.releaseFrames == 0) {
            gInput.heldKeys[i] = gInput.heldKeys[--gInput.heldKeyCount];
            continue;
        }
        i++;
    }

    uint32_t mask = keyboardMask();

    // While a finger is actually holding a touch control, skip keyboard polling on alternate
    // frames. The touchscreen read is already ~1.2 ms/frame while the overlay is visible, and a
    // keyboard press is detected on the next frame (the held key mask stays valid either way).
    static uint32_t inputFrame;
    inputFrame++;
    const bool touchHeld = gInput.touch != nullptr && gTouchOverlayVisible && gInput.touchPointCount > 0;
    const bool skipKeyboardPoll = touchHeld && (inputFrame & 1u) != 0;
    if (!skipKeyboardPoll) {
        device_for_each_of_type(&KEYBOARD_TYPE, nullptr, [](Device* device, void*) -> bool {
            if (!device_is_ready(device)) {
                return true;
            }
            KeyboardKeyData data {};
            int guard = 0;
            while (keyboard_read_key(device, &data) == ERROR_NONE && guard++ < 32) {
                handleKeyboardKey(data);
                if (!data.continue_reading) {
                    break;
                }
                data = {};
            }
            return true;
        });
        mask |= keyboardMask();
    }

    const uint32_t now = get_millis();
    bool trackballClick = false;
    device_for_each_of_type(&TRACKBALL_TYPE, &trackballClick, [](Device* device, void* context) -> bool {
        if (!device_is_ready(device)) {
            return true;
        }
        int32_t dx = 0;
        int32_t dy = 0;
        if (trackball_read_delta(device, &dx, &dy) == ERROR_NONE) {
            if (dx != 0 || dy != 0) {
                hideTouchOverlay();
            }
            const uint32_t until = get_millis() + TRACKBALL_HOLD_MS;
            if (dx < 0) gInput.trackballLeftUntil = until;
            if (dx > 0) gInput.trackballRightUntil = until;
            if (dy < 0) gInput.trackballUpUntil = until;
            if (dy > 0) gInput.trackballDownUntil = until;
        }
        bool pressed = false;
        if (trackball_get_button_pressed(device, &pressed) == ERROR_NONE) {
            if (pressed) {
                // Trackball click acts as A (and confirms menus).
                *static_cast<bool*>(context) = true;
            }
        }
        return true;
    });
    if (trackballClick && !gInput.trackballButton) {
        hideTouchOverlay();
    }
    gInput.trackballButton = trackballClick;

    if (static_cast<int32_t>(gInput.trackballLeftUntil - now) > 0) mask |= RG_KEY_LEFT;
    if (static_cast<int32_t>(gInput.trackballRightUntil - now) > 0) mask |= RG_KEY_RIGHT;
    if (static_cast<int32_t>(gInput.trackballUpUntil - now) > 0) mask |= RG_KEY_UP;
    if (static_cast<int32_t>(gInput.trackballDownUntil - now) > 0) mask |= RG_KEY_DOWN;
    if (gInput.trackballButton) mask |= RG_KEY_A;

    static uint32_t gamepadLastMask = 0;
    const uint32_t gamepadMask = pollGamepads();
    gInput.controllerMask = gamepadMask;
    if (gamepadMask != gamepadLastMask && gamepadMask != 0 && !gMenuMode) {
        hideTouchOverlay();
    }
    gamepadLastMask = gamepadMask;
    mask |= gamepadMask;

    if (!gMenuMode && gInput.touch != nullptr) {
        if (gTouchOverlayMode == 1) {
            if (!gTouchOverlayVisible) {
                gTouchOverlayVisible = true;
                gOverlayErasePending = false;
                gOverlayEraseFrames = 0;
            }
        } else if (gTouchOverlayMode == 2) {
            if (gTouchOverlayVisible) {
                hideTouchOverlay();
            }
            gInput.touchMask = 0;
            gInput.touchExit = false;
            gInput.touchPointCount = 0;
            gInput.keyMask = mask;
            return;
        }
    }

    // Touch controllers on some boards are slow to poll. When the touch overlay is hidden,
    // sample only every fourth frame; reveal latency stays small while gameplay frames are not
    // paying the I2C read cost. Once visible, poll every frame for responsive buttons.
    // While the pause menu is open the game overlay is suppressed and menu touch is read
    // separately through rg_hal_menu_touch().
    static uint32_t touchFrame;
    const bool pollTouch = !gMenuMode && gInput.touch != nullptr && (gTouchOverlayVisible || ((touchFrame++ & 3u) == 0));
    if (pollTouch) {
        const uint32_t now = get_millis();
        gInput.touchMask = 0;
        gInput.touchExit = false;
        gInput.touchPointCount = 0;
        constexpr int MAX_TOUCH_DEVICES = 4;
        struct TouchCollector {
            Device* devices[MAX_TOUCH_DEVICES] = {};
            int count = 0;
        };
        TouchCollector collector;
        device_for_each_of_type(&TOUCH_TYPE, &collector, [](Device* device, void* context) -> bool {
            if (!device_is_ready(device)) {
                return true;
            }
            auto* found = static_cast<TouchCollector*>(context);
            if (found->count < MAX_TOUCH_DEVICES && device_get(device) == ERROR_NONE) {
                found->devices[found->count++] = device;
            }
            return true;
        });
        uint16_t rawXs[MAX_POINTS] = {};
        uint16_t rawYs[MAX_POINTS] = {};
        uint16_t strengths[MAX_POINTS] = {};
        int rawCount = 0;
        for (int deviceIndex = 0; deviceIndex < collector.count && rawCount < MAX_POINTS; deviceIndex++) {
            touch_read_data(collector.devices[deviceIndex], 0);
            uint8_t count = 0;
            if (!touch_get_touched_points(collector.devices[deviceIndex], rawXs + rawCount, rawYs + rawCount,
                        strengths + rawCount, &count, static_cast<uint8_t>(MAX_POINTS - rawCount)) || count == 0) {
                continue;
            }
            rawCount += count;
        }
        for (int i = 0; i < collector.count; i++) {
            device_put(collector.devices[i]);
        }
        if (rawCount > 0) {
            if (!gTouchOverlayVisible) {
                // Touch is also the gesture that reveals the on-screen controls; don't press a
                // button on the reveal frame so a tap just shows them.
                gTouchOverlayVisible = true;
                gOverlayErasePending = false;
                gOverlayEraseFrames = 0;
                gLastTouchMs = now;
            } else {
                gLastTouchMs = now;
                for (int i = 0; i < rawCount && gInput.touchPointCount < MAX_POINTS; i++) {
                    int x = 0;
                    int y = 0;
                    if (!mapTouchToSpace(rawXs[i], rawYs[i], x, y)) {
                        continue;
                    }
                    gInput.touchPoints[gInput.touchPointCount][0] = x;
                    gInput.touchPoints[gInput.touchPointCount][1] = y;
                    gInput.touchPointCount++;
                    gInput.touchMask |= touchMaskAtSpace(x, y, gTouchLayout);
                }
            }
        } else if (gTouchOverlayMode == 0 && gTouchOverlayVisible && (now - gLastTouchMs) > TOUCH_OVERLAY_HIDE_MS) {
            hideTouchOverlay();
        }
    }
    gInput.controllerMask |= gInput.touchMask;
    mask |= gInput.touchMask;
    gInput.keyMask = mask;
}

} // namespace retrolab_hal
