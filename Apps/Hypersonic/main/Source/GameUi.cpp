#include "Game.h"
#include "GameUtil.h"

namespace {

const char* const STAGE_NAMES[5] = {
    "ORBITFALL",
    "SHARD REACH",
    "CINDER EXPANSE",
    "STATIC FRONT",
    "NULL CITADEL",
};

uint16_t stageAccent(int sector) {
    switch ((sector - 1) % 5) {
        case 1: return UI_MAGENTA;
        case 2: return UI_AMBER;
        case 3: return 0x9CFF;
        case 4: return UI_RED;
        default: return UI_CYAN;
    }
}

} // namespace

// ---------------------------------------------------------------------------
// layoutMenus
// ---------------------------------------------------------------------------

void Game::layoutMenus() {
    // Title: four centered action rows in a compact panel. On taller 4:3 frames the panel sits a
    // little lower, which gives the wordmark, sector and subtitle room to breathe.
    const int menuW = std::min(168, width_ - 24);
    const int menuX = (width_ - menuW) / 2;
    const int menuY = std::max(82, static_cast<int>(height_ * 0.42f) + 6);
    for (int i = 0; i < static_cast<int>(MenuRow::Count); i++) {
        menuRects_[i] = { menuX, menuY + i * 15, menuW, 14 };
    }
    const int logoWidth = gfx::measureText("HYPERSONIC", gfx::FONT_DISPLAY, 2);
    const int logoX = (width_ - logoWidth) / 2;
    const int logoY = std::max(10, static_cast<int>(height_ * 0.07f));
    cheatRect_ = { logoX - 4, logoY - 2, logoWidth + 8, 26 };

    // Ship select: three cards, then launch/back.
    shipPanel_.w = std::min(304, width_ - 12);
    shipPanel_.h = std::min(160, height_ - 10);
    shipPanel_.x = (width_ - shipPanel_.w) / 2;
    shipPanel_.y = (height_ - shipPanel_.h) / 2;
    const int cardGap = 6;
    const int cardW = (shipPanel_.w - 24 - 12) / 3;
    const int cardY = shipPanel_.y + 42;
    const int cardH = 84;
    for (int i = 0; i < 3; i++) {
        shipRects_[i] = {
            shipPanel_.x + 12 + i * (cardW + cardGap),
            cardY,
            cardW,
            cardH,
        };
    }
    shipRects_[static_cast<int>(ShipRow::Launch)] = {
        shipPanel_.x + 40,
        shipPanel_.y + shipPanel_.h - 24,
        100,
        16,
    };
    shipRects_[static_cast<int>(ShipRow::Back)] = {
        shipPanel_.x + shipPanel_.w - 40 - 100,
        shipPanel_.y + shipPanel_.h - 24,
        100,
        16,
    };

    // Stage select: five stage rows, a ship chooser and launch/back.
    stagePanel_.w = std::min(304, width_ - 12);
    stagePanel_.h = std::min(176, height_ - 10);
    stagePanel_.x = (width_ - stagePanel_.w) / 2;
    stagePanel_.y = (height_ - stagePanel_.h) / 2;
    for (int i = 0; i < 5; i++) {
        stageRects_[i] = {
            stagePanel_.x + 18,
            stagePanel_.y + 34 + i * 18,
            stagePanel_.w - 36,
            15,
        };
    }
    stageShipRect_ = {
        stagePanel_.x + 18,
        stagePanel_.y + 124,
        stagePanel_.w - 36,
        14,
    };
    stageLaunchRect_ = {
        stagePanel_.x + 30,
        stagePanel_.y + stagePanel_.h - 26,
        110,
        16,
    };
    stageBackRect_ = {
        stagePanel_.x + stagePanel_.w - 30 - 110,
        stagePanel_.y + stagePanel_.h - 26,
        110,
        16,
    };

    // Pause: title rail, four action rows.
    pausePanel_.w = std::min(170, width_ - 24);
    pausePanel_.h = std::min(112, height_ - 16);
    pausePanel_.x = (width_ - pausePanel_.w) / 2;
    pausePanel_.y = (height_ - pausePanel_.h) / 2;
    for (int i = 0; i < static_cast<int>(PauseRow::Count); i++) {
        pauseRects_[i] = {
            pausePanel_.x + 20,
            pausePanel_.y + 36 + i * 17,
            pausePanel_.w - 40,
            15,
        };
    }

    // Settings: label/value rows with the same selected-row treatment.
    settingsPanel_.w = std::min(208, width_ - 16);
    settingsPanel_.h = std::min(178, height_ - 8);
    settingsPanel_.x = (width_ - settingsPanel_.w) / 2;
    settingsPanel_.y = (height_ - settingsPanel_.h) / 2;
    for (int i = 0; i < static_cast<int>(SettingsRow::Count); i++) {
        settingsRects_[i] = {
            settingsPanel_.x + 14,
            settingsPanel_.y + 36 + i * 16,
            settingsPanel_.w - 28,
            14,
        };
    }

    // Game over: score block, run summary and two action rows.
    overPanel_.w = std::min(200, width_ - 16);
    overPanel_.h = std::min(158, height_ - 10);
    overPanel_.x = (width_ - overPanel_.w) / 2;
    overPanel_.y = (height_ - overPanel_.h) / 2;
    for (int i = 0; i < static_cast<int>(OverRow::Count); i++) {
        overRects_[i] = {
            overPanel_.x + 24,
            overPanel_.y + 112 + i * 17,
            overPanel_.w - 48,
            15,
        };
    }

    // Controls: six left/right rows and a centered back action.
    controlsPanel_.w = std::min(236, width_ - 12);
    controlsPanel_.h = std::min(132, height_ - 10);
    controlsPanel_.x = (width_ - controlsPanel_.w) / 2;
    controlsPanel_.y = (height_ - controlsPanel_.h) / 2;
    backRect_ = {
        controlsPanel_.x + (controlsPanel_.w - 112) / 2,
        controlsPanel_.y + controlsPanel_.h - 20,
        112,
        16,
    };
}

// ---------------------------------------------------------------------------
// captureFrozenWorld / drawFrozenWorld
// ---------------------------------------------------------------------------

void Game::captureFrozenWorld() {
    if (width_ <= 0 || height_ <= 0) {
        return;
    }
    if (frozenWorld_ == nullptr ||
        frozenWorld_->width() != width_ ||
        frozenWorld_->height() != height_) {
        frozenWorld_ = std::make_unique<gfx::Canvas>(
            width_,
            height_,
            DISPLAY_COLOR_FORMAT_RGB565
        );
    }
    if (frozenWorld_ == nullptr || !frozenWorld_->valid()) {
        frozenWorld_.reset();
        return;
    }

    gfx::Surface surface(frozenWorld_->buffer());
    drawWorld(surface);
    surface.blendRect(0, 0, width_, height_, UI_INK, 128);
    if (screen_ == Screen::GameOver) {
        surface.blendRect(0, 0, width_, height_, UI_RED, 14);
    }
}

bool Game::drawFrozenWorld(gfx::Surface& surface) const {
    if (frozenWorld_ == nullptr || !frozenWorld_->valid()) {
        return false;
    }
    surface.blit(*frozenWorld_->buffer(), 0, 0, width_, height_, 0, 0);
    return true;
}

// ---------------------------------------------------------------------------
// drawPanel
// ---------------------------------------------------------------------------

void Game::drawPanel(gfx::Surface& surface, int x, int y, int w, int h, uint16_t border) const {
    // Dark glass with a soft outer shadow, one bright border and a hairline inner frame. The faint
    // top wash is what keeps the flat fill from looking like a plain rectangle.
    surface.blendRect(x - 1, y - 1, w + 2, h + 2, 0x0000, 70);
    surface.blendRect(x, y, w, h, UI_PANEL, 224);
    surface.blendRect(x + 1, y + 1, w - 2, 3, border, 26);
    surface.drawRect(x, y, w, h, border);
    surface.drawRect(x + 2, y + 2, w - 4, h - 4, UI_LINE);
}

// ---------------------------------------------------------------------------
// drawPanelHeader
// ---------------------------------------------------------------------------

void Game::drawPanelHeader(gfx::Surface& surface, const Rect& panel, const char* title, uint16_t accent) const {
    drawTextCentered(surface, panel.y + 7, title, gfx::FONT_DISPLAY, accent, 2);

    const int ruleY = panel.y + 27;
    const int ruleX = panel.x + 14;
    const int ruleW = panel.w - 28;
    const int accentW = std::max(10, ruleW / 4);
    surface.hline(ruleX, ruleY, ruleW, UI_LINE);
    surface.hline(ruleX, ruleY, accentW, UI_MAGENTA);
    surface.hline(ruleX + ruleW - accentW, ruleY, accentW, UI_CYAN);
}

// ---------------------------------------------------------------------------
// drawTextCentered
// ---------------------------------------------------------------------------

void Game::drawTextCentered(
    gfx::Surface& surface,
    int y,
    const char* text,
    const gfx::Font& font,
    uint16_t color,
    uint8_t scale
) const {
    const int width = gfx::measureText(text, font, scale);
    const int x = (width_ - width) / 2;

    gfx::TextStyle shadow;
    shadow.font = &font;
    shadow.foreground = 0x0008;
    shadow.scale = scale;
    surface.drawText(x + 1, y + 1, text, shadow);

    gfx::TextStyle style;
    style.font = &font;
    style.foreground = color;
    style.opaque = false;
    style.scale = scale;
    surface.drawText(x, y, text, style);
}

// ---------------------------------------------------------------------------
// drawTextShadowed
// ---------------------------------------------------------------------------

void Game::drawTextShadowed(
    gfx::Surface& surface,
    int x,
    int y,
    const char* text,
    const gfx::Font& font,
    uint16_t color,
    uint8_t scale
) const {
    gfx::TextStyle shadow;
    shadow.font = &font;
    shadow.foreground = 0x0008;
    shadow.scale = scale;
    surface.drawText(x + 1, y + 1, text, shadow);

    gfx::TextStyle style;
    style.font = &font;
    style.foreground = color;
    style.scale = scale;
    surface.drawText(x, y, text, style);
}

// ---------------------------------------------------------------------------
// drawMenuRow
// ---------------------------------------------------------------------------

void Game::drawMenuRow(
    gfx::Surface& surface,
    const Rect& rect,
    const char* label,
    bool selected,
    const char* value
) const {
    const bool action = value == nullptr;

    if (selected) {
        // Selection: magenta wash, white outline, magenta index edge. The wash breathes
        // very slightly so the row never looks like a static bitmap.
        const uint8_t wash = static_cast<uint8_t>(36.0f + (triangle(time_ * 2.2f) + 1.0f) * 7.0f);
        surface.blendRect(rect.x + 2, rect.y, rect.w - 4, rect.h - 1, UI_MAGENTA, wash);
        surface.drawRect(rect.x, rect.y, rect.w, rect.h, 0xFFFF);
        surface.fillRect(rect.x + 2, rect.y + 2, 2, rect.h - 4, UI_MAGENTA);
    }

    const gfx::Font& font = gfx::FONT_5X7_PROPORTIONAL;
    const int textY = rect.y + (rect.h - font.glyphHeight) / 2;
    const uint16_t labelColor = selected ? 0xFFFF : (action ? UI_TEXT : UI_DIM);

    if (action) {
        const int labelWidth = gfx::measureText(label, font);
        drawTextShadowed(surface, rect.x + (rect.w - labelWidth) / 2, textY, label, font, labelColor);
        return;
    }

    drawTextShadowed(surface, rect.x + 12, textY, label, font, labelColor);

    if (value != nullptr) {
        const uint16_t valueColor = selected ? UI_MAGENTA : UI_AMBER;
        const int valueWidth = gfx::measureText(value, font);
        const int valueRight = rect.x + rect.w - 11;
        const int valueX = valueRight - valueWidth;
        drawTextShadowed(surface, valueX, textY, value, font, valueColor);

        const uint16_t arrowColor = selected ? UI_MAGENTA : UI_DIM;
        drawTextShadowed(surface, valueX - 9, textY, "<", gfx::FONT_5X7, arrowColor);
        drawTextShadowed(surface, valueRight + 1, textY, ">", gfx::FONT_5X7, arrowColor);
    }
}

// ---------------------------------------------------------------------------
// drawInfoRow
// ---------------------------------------------------------------------------

void Game::drawInfoRow(
    gfx::Surface& surface,
    const Rect& rect,
    const char* label,
    const char* value,
    uint16_t valueColor
) const {
    const gfx::Font& font = gfx::FONT_5X7_PROPORTIONAL;
    const int textY = rect.y + (rect.h - font.glyphHeight) / 2;
    drawTextShadowed(surface, rect.x + 8, textY, label, font, UI_DIM);
    const int valueWidth = gfx::measureText(value, font);
    drawTextShadowed(surface, rect.x + rect.w - 8 - valueWidth, textY, value, font, valueColor);
}

// ---------------------------------------------------------------------------
// drawTitle
// ---------------------------------------------------------------------------

void Game::drawTitle(gfx::Surface& surface) const {
    // The wordmark is the display face rather than the old logo sprite: cleaner at both frame sizes
    // and closer to the UI mockups. A dim cyan shadow and a magenta underline give it the neon sign
    // feel without needing a second pass or a blur.
    const int logoScale = 2;
    const char* wordmark = "HYPERSONIC";
    const int logoWidth = gfx::measureText(wordmark, gfx::FONT_DISPLAY, logoScale);
    const int logoX = (width_ - logoWidth) / 2;
    const int logoY = std::max(10, static_cast<int>(height_ * 0.07f));

    gfx::TextStyle glow;
    glow.font = &gfx::FONT_DISPLAY;
    glow.foreground = UI_CYAN_DIM;
    glow.scale = logoScale;
    surface.drawText(logoX + 1, logoY + 2, wordmark, glow);

    gfx::TextStyle wordmarkStyle;
    wordmarkStyle.font = &gfx::FONT_DISPLAY;
    wordmarkStyle.foreground = UI_LOGO;
    wordmarkStyle.scale = logoScale;
    surface.drawText(logoX, logoY, wordmark, wordmarkStyle);

    const int centerX = width_ / 2;
    const int ruleY = logoY + 20;
    surface.hline(centerX - 52, ruleY, 104, UI_MAGENTA_DIM);
    surface.hline(centerX - 30, ruleY, 60, UI_MAGENTA);

    const int sectorY = ruleY + 7;
    drawTextCentered(surface, sectorY, "SECTOR ZERO", gfx::FONT_DISPLAY, UI_MAGENTA, 1);
    drawTextCentered(
        surface,
        sectorY + 12,
        godMode_ ? "GOD MODE ACTIVE" : "A NEON SHOOT-'EM-UP",
        gfx::FONT_5X7_PROPORTIONAL,
        godMode_ ? UI_AMBER : UI_DIM
    );

    // Menu panel: one step lighter than the backdrop, with the same border language as the other
    // screens. Rows keep the action treatment from the mockups.
    const Rect& firstRow = menuRects_[0];
    const Rect& lastRow = menuRects_[static_cast<int>(MenuRow::Count) - 1];
    const Rect menuPanel {
        firstRow.x - 7,
        firstRow.y - 7,
        firstRow.w + 14,
        lastRow.y + lastRow.h - firstRow.y + 14,
    };
    drawPanel(surface, menuPanel.x, menuPanel.y, menuPanel.w, menuPanel.h, UI_CYAN);

    for (int i = 0; i < static_cast<int>(MenuRow::Count); i++) {
        const char* label = "START";
        switch (static_cast<MenuRow>(i)) {
            case MenuRow::Start: label = "START"; break;
            case MenuRow::StageSelect: label = "STAGE SELECT"; break;
            case MenuRow::Settings: label = "SETTINGS"; break;
            case MenuRow::Quit: label = "QUIT"; break;
            default: break;
        }
        drawMenuRow(surface, menuRects_[i], label, menuRow_ == i, nullptr);
    }

    // A little life around the menu: a drifting interceptor and two drones, all on the right edge
    // so the wordmark and panel stay clear.
    const int shipX = width_ - 36;
    const int shipY = height_ - 44 + static_cast<int>(triangle(time_ * 0.35f) * 3.0f);
    const SpriteId playerSpriteId = playerSprite();
    const int playerHalfW = sprites_.width(playerSpriteId) / 2;
    const SpriteId flame = (static_cast<int>(time_ * 18.0f) & 1) ? SpriteId::Flame1 : SpriteId::Flame2;
    sprites_.draw(surface, flame, shipX - playerHalfW - 6, shipY + 2);
    sprites_.draw(surface, playerSpriteId, shipX, shipY);

    for (int i = 0; i < 2; i++) {
        const float phase = time_ * 0.28f + i * 2.1f;
        const int droneX = width_ - 26 - i * 30 + static_cast<int>(triangle(phase) * 4.0f);
        const int droneY = 56 + i * 20 + static_cast<int>(triangle(phase * 1.3f) * 3.0f);
        sprites_.draw(surface, SpriteId::Drone, droneX, droneY);
    }

    char text[48];
    std::snprintf(text, sizeof(text), "BEST %06d", highScore_);
    drawTextCentered(surface, height_ - 28, text, gfx::FONT_5X7_PROPORTIONAL, UI_AMBER);
    drawTextCentered(surface, height_ - 14, "ARROWS + ENTER / TAP", gfx::FONT_5X7_PROPORTIONAL, UI_DIM);
}

// ---------------------------------------------------------------------------
// shipSprite
// ---------------------------------------------------------------------------

SpriteId Game::shipSprite(int index) const {
    switch (index) {
        case 0: return SpriteId::PlayerKite;
        case 2: return SpriteId::PlayerBulwark;
        default: return SpriteId::Player;
    }
}

SpriteId Game::playerSprite() const {
    return shipSprite(selectedShip_);
}

// ---------------------------------------------------------------------------
// drawShipSelect
// ---------------------------------------------------------------------------

void Game::drawShipSelect(gfx::Surface& surface) const {
    drawPanel(
        surface,
        shipPanel_.x,
        shipPanel_.y,
        shipPanel_.w,
        shipPanel_.h,
        UI_CYAN
    );
    drawPanelHeader(surface, shipPanel_, "SELECT SHIP", 0xFFFF);

    for (int i = 0; i < 3; i++) {
        const Rect& card = shipRects_[i];
        const ShipSpec& ship = SHIP_SPECS[i];
        const bool chosen = selectedShip_ == i;
        const bool focus = chosen && shipFocus_;

        surface.fillRect(card.x + 1, card.y + 1, card.w - 2, card.h - 2, 0x0801);
        if (chosen) {
            const uint8_t wash = focus ? 42 : 24;
            surface.blendRect(card.x + 2, card.y + 1, card.w - 4, card.h - 2, UI_MAGENTA, wash);
            surface.drawRect(card.x, card.y, card.w, card.h, focus ? 0xFFFF : UI_MAGENTA);
            if (focus) {
                surface.fillRect(card.x + 2, card.y + 3, 2, card.h - 6, UI_MAGENTA);
            }
        } else {
            surface.drawRect(card.x, card.y, card.w, card.h, UI_LINE);
        }

        sprites_.draw(surface, shipSprite(i), card.x + card.w / 2, card.y + 13);

        auto centered = [&](int y, const char* text, const gfx::Font& font, uint16_t color) {
            const int width = gfx::measureText(text, font);
            surface.drawText(card.x + (card.w - width) / 2, y, text, font, color);
        };
        centered(card.y + 26, ship.name, gfx::FONT_5X7, chosen ? 0xFFFF : UI_TEXT);
        centered(card.y + 35, ship.role, gfx::FONT_5X7_PROPORTIONAL, chosen ? UI_MAGENTA : UI_DIM);

        auto stat = [&](int y, const char* label, const char* value) {
            surface.drawText(card.x + 8, y, label, gfx::FONT_5X7, UI_DIM);
            const int valueWidth = gfx::measureText(value, gfx::FONT_5X7);
            surface.drawText(card.x + card.w - 8 - valueWidth, y, value, gfx::FONT_5X7, UI_AMBER);
        };
        char text[16];
        std::snprintf(text, sizeof(text), "%.2f", ship.speed);
        stat(card.y + 48, "SPD", text);
        std::snprintf(text, sizeof(text), "%.2f", ship.hitbox);
        stat(card.y + 56, "HIT", text);
        std::snprintf(text, sizeof(text), "%d", ship.guns + 1);
        stat(card.y + 64, "PWR", text);
        int lives = static_cast<int>(difficultyBaseLives()) + ship.extraLives;
        lives = std::min(lives, MAX_LIVES);
        std::snprintf(text, sizeof(text), "%d", lives);
        stat(card.y + 72, "LIVES", text);
    }

    auto action = [&](const Rect& rect, const char* label, bool selected) {
        if (selected) {
            surface.blendRect(rect.x + 2, rect.y, rect.w - 4, rect.h - 1, UI_MAGENTA, 36);
            surface.drawRect(rect.x, rect.y, rect.w, rect.h, 0xFFFF);
            surface.fillRect(rect.x + 2, rect.y + 2, 2, rect.h - 4, UI_MAGENTA);
        }
        const int width = gfx::measureText(label, gfx::FONT_5X7);
        surface.drawText(
            rect.x + (rect.w - width) / 2,
            rect.y + (rect.h - 7) / 2,
            label,
            gfx::FONT_5X7,
            selected ? 0xFFFF : UI_TEXT
        );
    };
    action(shipRects_[static_cast<int>(ShipRow::Launch)], "LAUNCH", !shipFocus_ && shipAction_ == 0);
    action(shipRects_[static_cast<int>(ShipRow::Back)], "BACK", !shipFocus_ && shipAction_ == 1);
}

// ---------------------------------------------------------------------------
// drawStageSelect
// ---------------------------------------------------------------------------

void Game::drawStageSelect(gfx::Surface& surface) const {
    drawPanel(
        surface,
        stagePanel_.x,
        stagePanel_.y,
        stagePanel_.w,
        stagePanel_.h,
        UI_CYAN
    );
    drawPanelHeader(surface, stagePanel_, "STAGE SELECT", 0xFFFF);

    for (int i = 0; i < 5; i++) {
        const Rect& row = stageRects_[i];
        const bool chosen = stageSelect_ == i;
        const uint16_t accent = stageAccent(i + 1);

        if (chosen) {
            const uint8_t wash = static_cast<uint8_t>(34.0f + (triangle(time_ * 2.2f) + 1.0f) * 6.0f);
            surface.blendRect(row.x + 2, row.y, row.w - 4, row.h - 1, accent, wash);
            surface.drawRect(row.x, row.y, row.w, row.h, 0xFFFF);
            surface.fillRect(row.x + 2, row.y + 2, 2, row.h - 4, accent);
        } else {
            surface.hline(row.x, row.y + row.h - 1, row.w, UI_LINE);
        }

        char number[8];
        std::snprintf(number, sizeof(number), "%02d", i + 1);
        surface.drawText(row.x + 10, row.y + 4, number, gfx::FONT_5X7, chosen ? 0xFFFF : accent);
        surface.drawText(
            row.x + 32,
            row.y + 4,
            STAGE_NAMES[i],
            gfx::FONT_5X7_PROPORTIONAL,
            chosen ? 0xFFFF : UI_TEXT
        );
        surface.fillRect(row.x + row.w - 10, row.y + 5, 4, 4, accent);
    }

    const Rect& shipRow = stageShipRect_;
    surface.fillRect(shipRow.x + 1, shipRow.y, shipRow.w - 2, shipRow.h, 0x0801);
    surface.drawRect(shipRow.x, shipRow.y, shipRow.w, shipRow.h, UI_LINE);
    surface.drawText(shipRow.x + 16, shipRow.y + 3, "SHIP", gfx::FONT_5X7, UI_DIM);
    const char* shipName = SHIP_SPECS[selectedShip_].name;
    const int shipNameWidth = gfx::measureText(shipName, gfx::FONT_5X7);
    surface.drawText(
        shipRow.x + (shipRow.w - shipNameWidth) / 2,
        shipRow.y + 3,
        shipName,
        gfx::FONT_5X7,
        UI_MAGENTA
    );
    surface.drawText(shipRow.x + 4, shipRow.y + 3, "<", gfx::FONT_5X7, UI_CYAN);
    surface.drawText(shipRow.x + shipRow.w - 11, shipRow.y + 3, ">", gfx::FONT_5X7, UI_CYAN);

    drawMenuRow(surface, stageLaunchRect_, "LAUNCH", stageCursor_ == 5, nullptr);
    drawMenuRow(surface, stageBackRect_, "BACK", stageCursor_ == 6, nullptr);
}

// ---------------------------------------------------------------------------
// drawSettings
// ---------------------------------------------------------------------------

void Game::drawSettings(gfx::Surface& surface) const {
    drawPanel(
        surface,
        settingsPanel_.x,
        settingsPanel_.y,
        settingsPanel_.w,
        settingsPanel_.h,
        UI_CYAN
    );
    drawPanelHeader(surface, settingsPanel_, "SETTINGS", 0xFFFF);

    static const char* const labels[] = {
        "AUDIO", "DIFFICULTY", "MODE", "SHOW FPS", "SCANLINES", "FLASH FX", "CONTROLS", "BACK",
    };
    for (int i = 0; i < static_cast<int>(SettingsRow::Count); i++) {
        const char* value = nullptr;
        switch (static_cast<SettingsRow>(i)) {
            case SettingsRow::Sound: value = audioModeName(); break;
            case SettingsRow::Difficulty: value = difficultyName(); break;
            case SettingsRow::Mode: value = endlessMode_ ? "ENDLESS" : "CAMPAIGN"; break;
            case SettingsRow::ShowFps: value = showFps_ ? "ON" : "OFF"; break;
            case SettingsRow::Scanlines: value = scanlines_ ? "ON" : "OFF"; break;
            case SettingsRow::FlashFx: value = flashes_ ? "ON" : "OFF"; break;
            default: break;
        }
        drawMenuRow(surface, settingsRects_[i], labels[i], settingsRow_ == i, value);
    }
}

// ---------------------------------------------------------------------------
// drawControls
// ---------------------------------------------------------------------------

void Game::drawControls(gfx::Surface& surface) const {
    drawPanel(
        surface,
        controlsPanel_.x,
        controlsPanel_.y,
        controlsPanel_.w,
        controlsPanel_.h,
        UI_CYAN
    );
    drawPanelHeader(surface, controlsPanel_, "CONTROLS", 0xFFFF);

    static const char* const labels[] = {
        "ARROWS / WASD",
        "AUTO-FIRE",
        "B / 2-FINGER TAP",
        "ENTER / SPACE",
        "TOUCH DRAG",
        "UNIT JOYSTICK",
    };
    static const char* const values[] = {
        "MOVE",
        "ALWAYS ON",
        "SMART BOMB",
        "SPEND TOKEN",
        "STEER + FIRE",
        "",
    };

    for (int i = 0; i < 6; i++) {
        const char* value = values[i];
        uint16_t valueColor = UI_AMBER;
        if (i == 5) {
            value = joystickPresent_ ? "DETECTED" : "NOT FOUND";
            valueColor = joystickPresent_ ? UI_GREEN : UI_RED;
        }
        const Rect row {
            controlsPanel_.x + 14,
            controlsPanel_.y + 36 + i * 12,
            controlsPanel_.w - 28,
            11,
        };
        drawInfoRow(surface, row, labels[i], value, valueColor);
    }

    drawMenuRow(surface, backRect_, "BACK", true, nullptr);
}

// ---------------------------------------------------------------------------
// drawPaused
// ---------------------------------------------------------------------------

void Game::drawPaused(gfx::Surface& surface) const {
    // Freeze-frame: dim the whole playfield first so the panel clearly belongs to a paused game.
    if (frozenWorld_ == nullptr || !frozenWorld_->valid()) {
        surface.blendRect(0, 0, width_, height_, UI_INK, 118);
    }

    drawPanel(
        surface,
        pausePanel_.x,
        pausePanel_.y,
        pausePanel_.w,
        pausePanel_.h,
        UI_CYAN
    );
    drawPanelHeader(surface, pausePanel_, "PAUSED", 0xFFFF);

    static const char* const labels[] = { "RESUME", "RESTART STAGE", "SETTINGS", "TITLE" };
    for (int i = 0; i < static_cast<int>(PauseRow::Count); i++) {
        drawMenuRow(surface, pauseRects_[i], labels[i], pauseRow_ == i, nullptr);
    }
}

// ---------------------------------------------------------------------------
// drawStageIntro
// ---------------------------------------------------------------------------

const char* Game::stageName() const {
    return STAGE_NAMES[(sector_ - 1) % 5];
}

void Game::drawStageIntro(gfx::Surface& surface) const {
    const int boxW = std::min(width_ - 24, 232);
    const int boxH = 62;
    const int boxX = (width_ - boxW) / 2;
    const int boxY = static_cast<int>(height_ * 0.30f) - boxH / 2;

    drawPanel(surface, boxX, boxY, boxW, boxH, UI_CYAN);

    char text[24];
    std::snprintf(text, sizeof(text), "STAGE %02d", sector_);
    drawTextCentered(surface, boxY + 8, text, gfx::FONT_DISPLAY, UI_LOGO, 2);
    drawTextCentered(surface, boxY + 28, stageName(), gfx::FONT_5X7_PROPORTIONAL, UI_MAGENTA);
    drawTextCentered(surface, boxY + 43, "GET READY", gfx::FONT_5X7, UI_CYAN);
    if (endlessMode_ && endlessLoop_ > 0) {
        std::snprintf(text, sizeof(text), "LOOP %d", endlessLoop_ + 1);
        drawTextCentered(surface, boxY + 53, text, gfx::FONT_5X7_PROPORTIONAL, UI_MAGENTA);
    }
}

// ---------------------------------------------------------------------------
// drawVictory
// ---------------------------------------------------------------------------

void Game::drawVictory(gfx::Surface& surface) const {
    const int panelW = std::min(300, width_ - 16);
    const int panelH = std::min(142, height_ - 12);
    const int panelX = (width_ - panelW) / 2;
    const int panelY = (height_ - panelH) / 2;
    const Rect panel { panelX, panelY, panelW, panelH };

    drawPanel(surface, panelX, panelY, panelW, panelH, UI_CYAN);
    drawPanelHeader(surface, panel, "CITADEL CLEARED", 0xFFFF);

    char text[64];
    drawTextCentered(surface, panelY + 36, "MISSION COMPLETE", gfx::FONT_5X7_PROPORTIONAL, UI_DIM);
    std::snprintf(text, sizeof(text), "SCORE %06d", score_);
    drawTextCentered(surface, panelY + 48, text, gfx::FONT_5X7, UI_CYAN, 2);
    std::snprintf(text, sizeof(text), "BEST  %06d", highScore_);
    drawTextCentered(surface, panelY + 66, text, gfx::FONT_5X7_PROPORTIONAL, UI_AMBER);
    std::snprintf(text, sizeof(text), "STAGE %02d  %s", sector_, stageName());
    drawTextCentered(surface, panelY + 80, text, gfx::FONT_5X7, UI_MAGENTA);

    if (newHighScore_) {
        drawTextCentered(surface, panelY + 92, "NEW HIGH SCORE", gfx::FONT_5X7_PROPORTIONAL, UI_MAGENTA);
    } else {
        drawTextCentered(surface, panelY + 92, "THANKS FOR PLAYING", gfx::FONT_5X7_PROPORTIONAL, UI_DIM);
    }

    if (victoryDelay_ <= 0) {
        drawTextCentered(surface, panelY + 110, "PRESS ENTER / TAP", gfx::FONT_5X7_PROPORTIONAL, UI_TEXT);
    }
}

void Game::drawGameOver(gfx::Surface& surface) const {
    // Dim and tint the run behind the panel; red is reserved for the title and the best-score line.
    if (frozenWorld_ == nullptr || !frozenWorld_->valid()) {
        surface.blendRect(0, 0, width_, height_, UI_INK, 132);
        surface.blendRect(0, 0, width_, height_, UI_RED, 14);
    }

    drawPanel(
        surface,
        overPanel_.x,
        overPanel_.y,
        overPanel_.w,
        overPanel_.h,
        UI_CYAN
    );
    drawPanelHeader(surface, overPanel_, "GAME OVER", UI_RED);

    char text[48];
    std::snprintf(text, sizeof(text), "%06d", score_);
    drawTextShadowed(
        surface,
        overPanel_.x + 20,
        overPanel_.y + 32,
        "SCORE",
        gfx::FONT_5X7_PROPORTIONAL,
        UI_DIM
    );
    const int scoreWidth = gfx::measureText(text, gfx::FONT_5X7, 2);
    drawTextShadowed(
        surface,
        overPanel_.x + overPanel_.w - 20 - scoreWidth,
        overPanel_.y + 30,
        text,
        gfx::FONT_5X7,
        UI_CYAN,
        2
    );

    std::snprintf(text, sizeof(text), "%06d", highScore_);
    drawTextShadowed(
        surface,
        overPanel_.x + 20,
        overPanel_.y + 51,
        "BEST",
        gfx::FONT_5X7_PROPORTIONAL,
        UI_DIM
    );
    int valueWidth = gfx::measureText(text, gfx::FONT_5X7_PROPORTIONAL);
    drawTextShadowed(
        surface,
        overPanel_.x + overPanel_.w - 20 - valueWidth,
        overPanel_.y + 51,
        text,
        gfx::FONT_5X7_PROPORTIONAL,
        UI_AMBER
    );

    std::snprintf(text, sizeof(text), "%02d", sector_);
    drawTextShadowed(
        surface,
        overPanel_.x + 20,
        overPanel_.y + 62,
        "STAGE",
        gfx::FONT_5X7_PROPORTIONAL,
        UI_DIM
    );
    valueWidth = gfx::measureText(text, gfx::FONT_5X7_PROPORTIONAL);
    drawTextShadowed(
        surface,
        overPanel_.x + overPanel_.w - 20 - valueWidth,
        overPanel_.y + 62,
        text,
        gfx::FONT_5X7_PROPORTIONAL,
        UI_MAGENTA
    );

    if (newHighScore_ && (static_cast<int>(time_ * 4.0f) & 1) == 0) {
        drawTextCentered(
            surface,
            overPanel_.y + 73,
            "NEW HIGH SCORE",
            gfx::FONT_5X7_PROPORTIONAL,
            UI_MAGENTA
        );
    } else {
        drawTextCentered(
            surface,
            overPanel_.y + 73,
            "RUN SUMMARY",
            gfx::FONT_5X7_PROPORTIONAL,
            UI_DIM
        );
    }

    std::snprintf(text, sizeof(text), "STAGES %02d   KILLS %d", runStagesCleared_, runKills_);
    drawTextCentered(surface, overPanel_.y + 85, text, gfx::FONT_5X7_PROPORTIONAL, UI_TEXT);
    const int minutes = static_cast<int>(runTime_) / 60;
    const int seconds = static_cast<int>(runTime_) % 60;
    std::snprintf(text, sizeof(text), "TIME %02d:%02d   BOMBS %d", minutes, seconds, runBombsUsed_);
    drawTextCentered(surface, overPanel_.y + 94, text, gfx::FONT_5X7_PROPORTIONAL, UI_DIM);

    const int ruleY = overPanel_.y + 106;
    surface.hline(overPanel_.x + 20, ruleY, overPanel_.w - 40, UI_LINE);

    static const char* const labels[] = { "RETRY STAGE", "TITLE" };
    for (int i = 0; i < static_cast<int>(OverRow::Count); i++) {
        drawMenuRow(surface, overRects_[i], labels[i], overRow_ == i, nullptr);
    }
}
