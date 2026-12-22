// SPDX-License-Identifier: GPL-3.0-only
/* hal_overlay.cpp: part of the Retro Lab Tactility HAL. */
#include "hal_internal.h"

namespace retrolab_hal {

struct OverlayCanvas {
    gfx::Surface* surface;
    int rotation;
    int panelW;
    int panelH;
    bool opaque;
};

void mapOverlayPoint(const OverlayCanvas& canvas, int x, int y, int& outX, int& outY) {
    switch (canvas.rotation & 3) {
        case 1:
            outX = y;
            outY = canvas.panelH - 1 - x;
            break;
        case 2:
            outX = canvas.panelW - 1 - x;
            outY = canvas.panelH - 1 - y;
            break;
        case 3:
            outX = canvas.panelW - 1 - y;
            outY = x;
            break;
        default:
            outX = x;
            outY = y;
            break;
    }
}

void mapOverlayRect(const OverlayCanvas& canvas, int x, int y, int w, int h, int& outX, int& outY, int& outW, int& outH) {
    switch (canvas.rotation & 3) {
        case 1:
            outX = y;
            outY = canvas.panelH - (x + w);
            outW = h;
            outH = w;
            break;
        case 2:
            outX = canvas.panelW - (x + w);
            outY = canvas.panelH - (y + h);
            outW = w;
            outH = h;
            break;
        case 3:
            outX = canvas.panelW - (y + h);
            outY = x;
            outW = h;
            outH = w;
            break;
        default:
            outX = x;
            outY = y;
            outW = w;
            outH = h;
            break;
    }
}

void fillRectOverlay(const OverlayCanvas& canvas, int x, int y, int w, int h, uint16_t color) {
    if (w <= 0 || h <= 0) {
        return;
    }
    int rx, ry, rw, rh;
    mapOverlayRect(canvas, x, y, w, h, rx, ry, rw, rh);
    canvas.surface->fillRect(rx, ry, rw, rh, color);
}

void blendRectOverlay(const OverlayCanvas& canvas, int x, int y, int w, int h, uint16_t color, uint8_t alpha) {
    if (w <= 0 || h <= 0) {
        return;
    }
    int rx, ry, rw, rh;
    mapOverlayRect(canvas, x, y, w, h, rx, ry, rw, rh);
    canvas.surface->blendRect(rx, ry, rw, rh, color, alpha);
}

void fillCircleOverlay(const OverlayCanvas& canvas, int cx, int cy, int radius, uint16_t color) {
    int rx, ry;
    mapOverlayPoint(canvas, cx, cy, rx, ry);
    canvas.surface->fillCircle(rx, ry, radius, color);
}

void pixelOverlay(const OverlayCanvas& canvas, int x, int y, uint16_t color) {
    int rx, ry;
    mapOverlayPoint(canvas, x, y, rx, ry);
    canvas.surface->pixel(rx, ry, color);
}

void drawTextOverlay(const OverlayCanvas& canvas, const char* text, int centerX, int centerY, int scale, uint16_t color) {
    const gfx::Font& font = gfx::FONT_5X7;
    const int width = textWidth(text, scale);
    int x = centerX - width / 2;
    int y = centerY - font.glyphHeight * scale / 2;
    for (size_t index = 0; text[index] != '\0'; index++) {
        const uint8_t* glyph = font.glyph(text[index]);
        if (glyph != nullptr) {
            for (int col = 0; col < font.glyphWidth; col++) {
                const uint8_t bits = glyph[col];
                for (int row = 0; row < font.glyphHeight; row++) {
                    if ((bits & (1u << row)) != 0) {
                        fillRectOverlay(canvas, x + col * scale, y + row * scale, scale, scale, color);
                    }
                }
            }
        }
        x += font.advanceFor(text[index]) * scale;
    }
}

void fillTriangleOverlay(const OverlayCanvas& canvas, int x0, int y0, int x1, int y1, int x2, int y2, uint16_t color) {
    const int minX = std::min(x0, std::min(x1, x2));
    const int maxX = std::max(x0, std::max(x1, x2));
    const int minY = std::min(y0, std::min(y1, y2));
    const int maxY = std::max(y0, std::max(y1, y2));
    auto edge = [](int ax, int ay, int bx, int by, float px, float py) {
        return (px - static_cast<float>(ax)) * static_cast<float>(by - ay) -
               (py - static_cast<float>(ay)) * static_cast<float>(bx - ax);
    };
    const float area = edge(x0, y0, x1, y1, static_cast<float>(x2), static_cast<float>(y2));
    if (area == 0.0f) {
        return;
    }
    for (int y = minY; y <= maxY; y++) {
        for (int x = minX; x <= maxX; x++) {
            const float px = static_cast<float>(x) + 0.5f;
            const float py = static_cast<float>(y) + 0.5f;
            const float e0 = edge(x0, y0, x1, y1, px, py);
            const float e1 = edge(x1, y1, x2, y2, px, py);
            const float e2 = edge(x2, y2, x0, y0, px, py);
            const bool inside = area > 0.0f
                ? (e0 >= 0.0f && e1 >= 0.0f && e2 >= 0.0f)
                : (e0 <= 0.0f && e1 <= 0.0f && e2 <= 0.0f);
            if (inside) {
                pixelOverlay(canvas, x, y, color);
            }
        }
    }
}

void drawDpadOverlay(const OverlayCanvas& canvas, const TouchLayout& layout, uint32_t mask) {
    const int cell = layout.dpadCell;
    const int d = layout.dpadX;
    const int y = layout.dpadY;
    const int cx = d + cell * 3 / 2;
    const int cy = y + cell * 3 / 2;
    if (canvas.opaque) {
        const int t = clampInt(layout.unit / 260, 2, 4);
        fillRectOverlay(canvas, d, y + cell, cell * 3, cell, OVERLAY_WHITE);
        fillRectOverlay(canvas, d + cell, y, cell, cell * 3, OVERLAY_WHITE);
        fillRectOverlay(canvas, d + t, y + cell + t, cell * 3 - 2 * t, cell - 2 * t, 0x0000);
        fillRectOverlay(canvas, d + cell + t, y + t, cell - 2 * t, cell * 3 - 2 * t, 0x0000);
        if (mask & RG_KEY_UP) fillRectOverlay(canvas, d + cell + t, y + t, cell - 2 * t, cell - t, OVERLAY_PRESSED);
        if (mask & RG_KEY_DOWN) fillRectOverlay(canvas, d + cell + t, y + cell * 2, cell - 2 * t, cell - t, OVERLAY_PRESSED);
        if (mask & RG_KEY_LEFT) fillRectOverlay(canvas, d + t, y + cell + t, cell - t, cell - 2 * t, OVERLAY_PRESSED);
        if (mask & RG_KEY_RIGHT) fillRectOverlay(canvas, d + cell * 2, y + cell + t, cell - t, cell - 2 * t, OVERLAY_PRESSED);
    } else {
        blendRectOverlay(canvas, d, y + cell, cell * 3, cell, 0x0000, 70);
        blendRectOverlay(canvas, d + cell, y, cell, cell * 3, 0x0000, 70);
        if (mask & RG_KEY_UP) blendRectOverlay(canvas, d + cell, y, cell, cell, OVERLAY_RED, 120);
        if (mask & RG_KEY_DOWN) blendRectOverlay(canvas, d + cell, y + cell * 2, cell, cell, OVERLAY_RED, 120);
        if (mask & RG_KEY_LEFT) blendRectOverlay(canvas, d, y + cell, cell, cell, OVERLAY_RED, 120);
        if (mask & RG_KEY_RIGHT) blendRectOverlay(canvas, d + cell * 2, y + cell, cell, cell, OVERLAY_RED, 120);
        for (int py = 0; py < cell * 3; py++) {
            for (int px = 0; px < cell * 3; px++) {
                const bool inside = (px >= cell && px < cell * 2) || (py >= cell && py < cell * 2);
                if (!inside) {
                    continue;
                }
                const bool border = px == 0 || px == cell * 3 - 1 || py == 0 || py == cell * 3 - 1 ||
                    !((px - 1 >= cell && px - 1 < cell * 2) || (py >= cell && py < cell * 2)) ||
                    !((px + 1 >= cell && px + 1 < cell * 2) || (py >= cell && py < cell * 2)) ||
                    !((px >= cell && px < cell * 2) || (py - 1 >= cell && py - 1 < cell * 2)) ||
                    !((px >= cell && px < cell * 2) || (py + 1 >= cell && py + 1 < cell * 2));
                if (border) {
                    pixelOverlay(canvas, d + px, y + py, OVERLAY_WHITE);
                }
            }
        }
    }
    const int s = cell * 28 / 100;
    fillTriangleOverlay(canvas, cx, y + cell / 2 - s, cx - s, y + cell / 2 + s, cx + s, y + cell / 2 + s, OVERLAY_WHITE);
    fillTriangleOverlay(canvas, cx, y + cell * 5 / 2 + s, cx - s, y + cell * 5 / 2 - s, cx + s, y + cell * 5 / 2 - s, OVERLAY_WHITE);
    fillTriangleOverlay(canvas, d + cell / 2 - s, cy, d + cell / 2 + s, cy - s, d + cell / 2 + s, cy + s, OVERLAY_WHITE);
    fillTriangleOverlay(canvas, d + cell * 5 / 2 + s, cy, d + cell * 5 / 2 - s, cy - s, d + cell * 5 / 2 - s, cy + s, OVERLAY_WHITE);
}

void drawCircleButtonOverlay(const OverlayCanvas& canvas, int cx, int cy, int radius, const char* label,
    int textScale, bool pressed) {
    if (canvas.opaque) {
        const int t = clampInt(canvas.panelW > canvas.panelH ? canvas.panelW / 400 : canvas.panelH / 400, 2, 4);
        fillCircleOverlay(canvas, cx, cy, radius, OVERLAY_WHITE);
        fillCircleOverlay(canvas, cx, cy, radius - t, pressed ? OVERLAY_PRESSED : 0x0000);
    } else {
        const uint16_t fill = pressed ? OVERLAY_RED : 0x0000;
        const uint8_t alpha = pressed ? 120 : 70;
        for (int dy = -radius; dy <= radius; dy++) {
            const int half = static_cast<int>(std::sqrt(static_cast<float>(radius * radius - dy * dy)));
            canvas.surface->blendRect(cx - half, cy + dy, half * 2 + 1, 1, fill, alpha);
        }
        canvas.surface->drawCircle(cx, cy, radius, OVERLAY_WHITE);
    }
    drawTextOverlay(canvas, label, cx, cy, textScale, OVERLAY_WHITE);
}

void drawRectButtonOverlay(const OverlayCanvas& canvas, int x, int y, int w, int h, const char* label,
    int textScale, bool pressed, uint16_t normalLabelColor) {
    if (canvas.opaque) {
        const int t = clampInt((canvas.panelW > canvas.panelH ? canvas.panelW : canvas.panelH) / 400, 2, 4);
        fillRectOverlay(canvas, x, y, w, h, OVERLAY_WHITE);
        fillRectOverlay(canvas, x + t, y + t, w - 2 * t, h - 2 * t, pressed ? OVERLAY_PRESSED : 0x0000);
    } else {
        blendRectOverlay(canvas, x, y, w, h, pressed ? OVERLAY_RED : 0x0000, pressed ? 120 : 70);
        int rx, ry, rw, rh;
        mapOverlayRect(canvas, x, y, w, h, rx, ry, rw, rh);
        canvas.surface->drawRect(rx, ry, rw, rh, OVERLAY_WHITE);
    }
    drawTextOverlay(canvas, label, x + w / 2, y + h / 2, textScale, pressed ? OVERLAY_WHITE : normalLabelColor);
}

void drawShoulderButtonsOverlay(const OverlayCanvas& canvas, const TouchLayout& layout, uint32_t mask) {
    if (layout.lW <= 0 || layout.rW <= 0) {
        return;
    }
    drawRectButtonOverlay(canvas, layout.lX, layout.lY, layout.lW, layout.lH, "L", layout.textScale,
        (mask & RG_KEY_L) != 0, OVERLAY_WHITE);
    drawRectButtonOverlay(canvas, layout.rX, layout.rY, layout.rW, layout.rH, "R", layout.textScale,
        (mask & RG_KEY_R) != 0, OVERLAY_WHITE);
}

/** Panel-resolution overlay: opaque controls drawn into the margin bars of the presented frame. */
void drawTouchOverlayPanel(gfx::Surface& surface, uint32_t mask, bool exitPressed) {
    OverlayCanvas canvas { &surface, gRotationTurns, gPanelWidth, gPanelHeight, true };
    const TouchLayout& layout = gTouchLayout;
    drawDpadOverlay(canvas, layout, mask);
    drawCircleButtonOverlay(canvas, layout.aCx, layout.aCy, layout.aR, "A", layout.buttonTextScale, (mask & RG_KEY_A) != 0);
    drawCircleButtonOverlay(canvas, layout.bCx, layout.bCy, layout.bR, "B", layout.buttonTextScale, (mask & RG_KEY_B) != 0);
    drawShoulderButtonsOverlay(canvas, layout, mask);
    drawRectButtonOverlay(canvas, layout.selX, layout.selY, layout.selW, layout.selH, "SEL", layout.textScale,
        (mask & RG_KEY_SELECT) != 0, OVERLAY_WHITE);
    drawRectButtonOverlay(canvas, layout.startX, layout.startY, layout.startW, layout.startH, "STA", layout.textScale,
        (mask & RG_KEY_START) != 0, OVERLAY_WHITE);
    drawRectButtonOverlay(canvas, layout.exitX, layout.exitY, layout.exitW, layout.exitH, "M", layout.textScale,
        exitPressed, exitPressed ? OVERLAY_WHITE : OVERLAY_RED);
}

bool viewRectsOverlap(const gfx::Rect& a, const gfx::Rect& b) {
    return a.x0 < b.x1 && a.x1 > b.x0 && a.y0 < b.y1 && a.y1 > b.y0;
}

bool touchControlOverlapsGame(int x, int y, int w, int h) {
    return viewRectsOverlap(gfx::Rect { x, y, x + w, y + h }, gHwFbViewGameRect);
}

/** Hardware-framebuffer panel-res pass: draws only controls outside the game rectangle.
 * Controls that overlap the game rectangle are rendered into the core source frame before PPA,
 * where the hardware compositor overwrites the panel buffer every frame. */
void drawTouchOverlayPanelMargins(gfx::Surface& surface, uint32_t mask, bool exitPressed) {
    OverlayCanvas canvas { &surface, gRotationTurns, gPanelWidth, gPanelHeight, true };
    const TouchLayout& layout = gTouchLayout;
    drawDpadOverlay(canvas, layout, mask);
    drawCircleButtonOverlay(canvas, layout.aCx, layout.aCy, layout.aR, "A", layout.buttonTextScale, (mask & RG_KEY_A) != 0);
    drawCircleButtonOverlay(canvas, layout.bCx, layout.bCy, layout.bR, "B", layout.buttonTextScale, (mask & RG_KEY_B) != 0);
    drawShoulderButtonsOverlay(canvas, layout, mask);
    if (!touchControlOverlapsGame(layout.selX, layout.selY, layout.selW, layout.selH)) {
        drawRectButtonOverlay(canvas, layout.selX, layout.selY, layout.selW, layout.selH, "SEL", layout.textScale,
            (mask & RG_KEY_SELECT) != 0, OVERLAY_WHITE);
    }
    if (!touchControlOverlapsGame(layout.startX, layout.startY, layout.startW, layout.startH)) {
        drawRectButtonOverlay(canvas, layout.startX, layout.startY, layout.startW, layout.startH, "STA", layout.textScale,
            (mask & RG_KEY_START) != 0, OVERLAY_WHITE);
    }
    drawRectButtonOverlay(canvas, layout.exitX, layout.exitY, layout.exitW, layout.exitH, "M", layout.textScale,
        exitPressed, exitPressed ? OVERLAY_WHITE : OVERLAY_RED);
}

/** Restores the black panel margins after a hardware-framebuffer overlay was hidden. Controls
 * inside the game rectangle are already replaced by the composited game/menu frame, so they must
 * not be blacked out here. */
void eraseTouchOverlayPanelMargins(gfx::Surface& surface) {
    OverlayCanvas canvas { &surface, gRotationTurns, gPanelWidth, gPanelHeight, true };
    const TouchLayout& l = gTouchLayout;
    const int cell = l.dpadCell;
    fillRectOverlay(canvas, l.dpadX - 2, l.dpadY + cell - 2, cell * 3 + 4, cell + 4, 0x0000);
    fillRectOverlay(canvas, l.dpadX + cell - 2, l.dpadY - 2, cell + 4, cell * 3 + 4, 0x0000);
    fillCircleOverlay(canvas, l.aCx, l.aCy, l.aR + 2, 0x0000);
    fillCircleOverlay(canvas, l.bCx, l.bCy, l.bR + 2, 0x0000);
    if (l.lW > 0 && !touchControlOverlapsGame(l.lX, l.lY, l.lW, l.lH)) {
        fillRectOverlay(canvas, l.lX - 2, l.lY - 2, l.lW + 4, l.lH + 4, 0x0000);
    }
    if (l.rW > 0 && !touchControlOverlapsGame(l.rX, l.rY, l.rW, l.rH)) {
        fillRectOverlay(canvas, l.rX - 2, l.rY - 2, l.rW + 4, l.rH + 4, 0x0000);
    }
    if (!touchControlOverlapsGame(l.selX, l.selY, l.selW, l.selH)) {
        fillRectOverlay(canvas, l.selX - 2, l.selY - 2, l.selW + 4, l.selH + 4, 0x0000);
    }
    if (!touchControlOverlapsGame(l.startX, l.startY, l.startW, l.startH)) {
        fillRectOverlay(canvas, l.startX - 2, l.startY - 2, l.startW + 4, l.startH + 4, 0x0000);
    }
    fillRectOverlay(canvas, l.exitX - 2, l.exitY - 2, l.exitW + 4, l.exitH + 4, 0x0000);
}

void drawSourceButton(gfx::Surface& surface, const gfx::Rect& rect, const char* label, int textScale, bool pressed) {
    constexpr int border = 1;
    surface.fillRect(rect.x0, rect.y0, rect.width(), rect.height(), OVERLAY_WHITE);
    surface.fillRect(rect.x0 + border, rect.y0 + border, rect.width() - border * 2, rect.height() - border * 2,
        pressed ? OVERLAY_PRESSED : 0x0000);
    const gfx::Font& font = gfx::FONT_5X7;
    const int textW = textWidth(label, textScale);
    const int tx = rect.x0 + (rect.width() - textW) / 2;
    const int ty = rect.y0 + (rect.height() - font.glyphHeight * textScale) / 2;
    int cursor = tx;
    for (size_t index = 0; label[index] != '\0'; index++) {
        const uint8_t* glyph = font.glyph(label[index]);
        if (glyph != nullptr) {
            for (int col = 0; col < font.glyphWidth; col++) {
                const uint8_t bits = glyph[col];
                for (int row = 0; row < font.glyphHeight; row++) {
                    if ((bits & (1u << row)) != 0) {
                        surface.fillRect(cursor + col * textScale, ty + row * textScale, textScale, textScale, OVERLAY_WHITE);
                    }
                }
            }
        }
        cursor += font.advanceFor(label[index]) * textScale;
    }
}

struct HwFbSourceButton {
    gfx::Rect rect {};
    int scale = 1;
    bool overlaps = false;
};

struct HwFbSourceButtons {
    HwFbSourceButton sel {};
    HwFbSourceButton start {};
};

HwFbSourceButtons layoutHwFbSourceButtons(const TouchLayout& l, const gfx::Rect& game, int srcW, int srcH) {
    HwFbSourceButtons result {};
    if (game.width() <= 0 || game.height() <= 0 || srcW <= 0 || srcH <= 0) {
        return result;
    }
    result.sel.overlaps = viewRectsOverlap(gfx::Rect { l.selX, l.selY, l.selX + l.selW, l.selY + l.selH }, game);
    result.start.overlaps = viewRectsOverlap(gfx::Rect { l.startX, l.startY, l.startX + l.startW, l.startY + l.startH }, game);
    if (!result.sel.overlaps && !result.start.overlaps) {
        return result;
    }
    constexpr int border = 1;
    constexpr int pad = 1;
    auto mapY = [&](int y) {
        return ((y - game.y0) * srcH + game.height() / 2) / game.height();
    };
    auto mapW = [&](int w) {
        return std::max(1, (w * srcW + game.width() / 2) / game.width());
    };
    auto mapH = [&](int h) {
        return std::max(1, (h * srcH + game.height() / 2) / game.height());
    };
    struct Spec {
        int viewX, viewY, viewW, viewH;
        const char* label;
        int srcW, srcH, scale;
    };
    Spec specs[2] = {
        { l.selX, l.selY, l.selW, l.selH, "SEL", 0, 0, 1 },
        { l.startX, l.startY, l.startW, l.startH, "STA", 0, 0, 1 },
    };
    for (Spec& s : specs) {
        const int targetW = mapW(s.viewW);
        const int targetH = mapH(s.viewH);
        int scale = 1;
        while (true) {
            const int next = scale + 1;
            const int needW = textWidth(s.label, next) + 2 * (border + pad);
            const int needH = gfx::FONT_5X7.glyphHeight * next + 2 * (border + pad);
            if (needW <= targetW && needH <= targetH) {
                scale = next;
            } else {
                break;
            }
        }
        s.scale = scale;
        const int minW = textWidth(s.label, scale) + 2 * (border + pad);
        const int minH = gfx::FONT_5X7.glyphHeight * scale + 2 * (border + pad);
        s.srcW = std::max(targetW, minW);
        s.srcH = std::max(targetH, minH);
    }
    const bool selLeft = l.selX <= l.startX;
    const int gapView = selLeft ? (l.startX - (l.selX + l.selW)) : (l.selX - (l.startX + l.startW));
    const int gap = std::max(1, mapW(std::max(0, gapView)));
    const int pairW = specs[0].srcW + gap + specs[1].srcW;
    int x = std::max(0, (srcW - pairW) / 2);
    const int top = std::clamp(mapY(l.selY), 0, std::max(0, srcH - std::max(specs[0].srcH, specs[1].srcH)));
    if (selLeft) {
        result.sel.rect = { x, top, x + specs[0].srcW, top + specs[0].srcH };
        result.sel.scale = specs[0].scale;
        x += specs[0].srcW + gap;
        result.start.rect = { x, top, x + specs[1].srcW, top + specs[1].srcH };
        result.start.scale = specs[1].scale;
    } else {
        result.start.rect = { x, top, x + specs[1].srcW, top + specs[1].srcH };
        result.start.scale = specs[1].scale;
        x += specs[1].srcW + gap;
        result.sel.rect = { x, top, x + specs[0].srcW, top + specs[0].srcH };
        result.sel.scale = specs[0].scale;
    }
    return result;
}

gfx::Rect sourceRectToViewRect(const gfx::Rect& rect, const gfx::Rect& game, int srcW, int srcH) {
    return {
        game.x0 + rect.x0 * game.width() / srcW,
        game.y0 + rect.y0 * game.height() / srcH,
        game.x0 + rect.x1 * game.width() / srcW,
        game.y0 + rect.y1 * game.height() / srcH,
    };
}

/** Aligns the touch hit rects of game-overlapping top-pair controls with the source-pixel button
 * bounds actually rendered into the core frame. */
void alignHwFbOverlappingControlsToSource(const gfx::Rect& game, int srcW, int srcH) {
    const HwFbSourceButtons buttons = layoutHwFbSourceButtons(gTouchLayout, game, srcW, srcH);
    if (buttons.sel.overlaps) {
        const gfx::Rect rect = sourceRectToViewRect(buttons.sel.rect, game, srcW, srcH);
        gTouchLayout.selX = rect.x0;
        gTouchLayout.selY = rect.y0;
        gTouchLayout.selW = rect.width();
        gTouchLayout.selH = rect.height();
    }
    if (buttons.start.overlaps) {
        const gfx::Rect rect = sourceRectToViewRect(buttons.start.rect, game, srcW, srcH);
        gTouchLayout.startX = rect.x0;
        gTouchLayout.startY = rect.y0;
        gTouchLayout.startW = rect.width();
        gTouchLayout.startH = rect.height();
    }
}

/** Draws the top-center SEL/STA buttons that overlap the game rectangle into the core source
 * frame, so they survive PPA composition on every hardware-framebuffer frame and vanish cleanly
 * when the overlay hides (including under the pause menu). */
void drawHwFbOverlayInSource(PixelBuffer* sourceView, uint32_t mask, bool exitPressed) {
    if (sourceView == nullptr) {
        return;
    }
    const HwFbSourceButtons buttons = layoutHwFbSourceButtons(gTouchLayout, gHwFbViewGameRect, gWidth, gHeight);
    if (!buttons.sel.overlaps && !buttons.start.overlaps) {
        return;
    }
    gfx::Surface surface(sourceView);
    int syncX0 = gWidth;
    int syncY0 = gHeight;
    int syncX1 = 0;
    int syncY1 = 0;
    if (buttons.sel.overlaps) {
        drawSourceButton(surface, buttons.sel.rect, "SEL", buttons.sel.scale, (mask & RG_KEY_SELECT) != 0);
        syncX0 = std::min(syncX0, buttons.sel.rect.x0);
        syncY0 = std::min(syncY0, buttons.sel.rect.y0);
        syncX1 = std::max(syncX1, buttons.sel.rect.x1);
        syncY1 = std::max(syncY1, buttons.sel.rect.y1);
    }
    if (buttons.start.overlaps) {
        drawSourceButton(surface, buttons.start.rect, "STA", buttons.start.scale, (mask & RG_KEY_START) != 0);
        syncX0 = std::min(syncX0, buttons.start.rect.x0);
        syncY0 = std::min(syncY0, buttons.start.rect.y0);
        syncX1 = std::max(syncX1, buttons.start.rect.x1);
        syncY1 = std::max(syncY1, buttons.start.rect.y1);
    }
    if (syncX1 > syncX0 && syncY1 > syncY0) {
        pixel_buffer_msync(sourceView, syncX0, syncY0, syncX1 - syncX0, syncY1 - syncY0);
    }
}

/** Fallback alpha-blended overlay in logical frame coordinates (small/4:3 panels and SPI). */
void drawTouchOverlayAlpha(gfx::Surface& surface, const TouchLayout& layout, uint32_t mask, bool exitPressed) {
    OverlayCanvas canvas { &surface, 0, layout.spaceW, layout.spaceH, false };
    drawDpadOverlay(canvas, layout, mask);
    drawCircleButtonOverlay(canvas, layout.aCx, layout.aCy, layout.aR, "A", layout.buttonTextScale, (mask & RG_KEY_A) != 0);
    drawCircleButtonOverlay(canvas, layout.bCx, layout.bCy, layout.bR, "B", layout.buttonTextScale, (mask & RG_KEY_B) != 0);
    drawShoulderButtonsOverlay(canvas, layout, mask);
    drawRectButtonOverlay(canvas, layout.selX, layout.selY, layout.selW, layout.selH, "SEL", layout.textScale,
        (mask & RG_KEY_SELECT) != 0, OVERLAY_WHITE);
    drawRectButtonOverlay(canvas, layout.startX, layout.startY, layout.startW, layout.startH, "STA", layout.textScale,
        (mask & RG_KEY_START) != 0, OVERLAY_WHITE);
    drawRectButtonOverlay(canvas, layout.exitX, layout.exitY, layout.exitW, layout.exitH, "M", layout.textScale,
        exitPressed, exitPressed ? OVERLAY_WHITE : OVERLAY_RED);
}

} // namespace retrolab_hal
