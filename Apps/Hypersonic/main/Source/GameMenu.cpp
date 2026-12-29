#include "Game.h"
#include "GameUtil.h"

// ---------------------------------------------------------------------------
// toggleGodMode
// ---------------------------------------------------------------------------

void Game::toggleGodMode() {
    godMode_ = !godMode_;
    audio_.play(godMode_ ? Audio::Sfx::PowerUp : Audio::Sfx::MenuBack);
    if (screen_ == Screen::Playing) {
        setBanner(godMode_ ? "GOD MODE" : "GOD MODE OFF", 1.6f, UI_AMBER, BannerStyle::Hud);
    }
}

// ---------------------------------------------------------------------------
// updateTitle
// ---------------------------------------------------------------------------

void Game::updateTitle(const GameInput& input) {
    // Hidden touch cheat: tap the wordmark four times in quick succession.
    if (input.tap && cheatRect_.contains(input.tapX, input.tapY)) {
        if (time_ - cheatTapLast_ > 1.0f) {
            cheatTaps_ = 0;
        }
        cheatTaps_++;
        cheatTapLast_ = time_;
        if (cheatTaps_ >= 4) {
            cheatTaps_ = 0;
            toggleGodMode();
        }
        return;
    }
    if (time_ - cheatTapLast_ > 1.0f) {
        cheatTaps_ = 0;
    }
    if (input.navUp) {
        menuRow_ = (menuRow_ + static_cast<int>(MenuRow::Count) - 1) % static_cast<int>(MenuRow::Count);
        audio_.play(Audio::Sfx::MenuMove);
    }
    if (input.navDown) {
        menuRow_ = (menuRow_ + 1) % static_cast<int>(MenuRow::Count);
        audio_.play(Audio::Sfx::MenuMove);
    }
    if (input.confirm) {
        activateMenuRow(menuRow_);
        return;
    }
    if (input.tap) {
        for (int i = 0; i < static_cast<int>(MenuRow::Count); i++) {
            if (menuRects_[i].contains(input.tapX, input.tapY)) {
                menuRow_ = i;
                activateMenuRow(i);
                return;
            }
        }
    }
}

// ---------------------------------------------------------------------------
// updateShipSelect
// ---------------------------------------------------------------------------

void Game::updateShipSelect(const GameInput& input) {
    if (input.pause) {
        audio_.play(Audio::Sfx::MenuBack);
        screen_ = Screen::Title;
        return;
    }

    if (input.navUp && !shipFocus_) {
        // Up always returns to the ship cards; Down always enters the Launch/Back row. Using
        // explicit directions instead of a toggle means a trackball roll can't bounce focus back.
        shipFocus_ = true;
        audio_.play(Audio::Sfx::MenuMove);
    }
    if (input.navDown && shipFocus_) {
        shipFocus_ = false;
        shipAction_ = 0;
        audio_.play(Audio::Sfx::MenuMove);
    }

    if (input.navLeft || input.navRight) {
        if (shipFocus_) {
            selectedShip_ = (selectedShip_ + (input.navRight ? 1 : 2)) % 3;
        } else {
            shipAction_ = input.navRight ? 1 : 0;
        }
        audio_.play(Audio::Sfx::MenuMove);
    }

    if (input.confirm) {
        if (shipFocus_) {
            audio_.play(Audio::Sfx::MenuSelect);
            startGame();
        } else {
            activateShipRow(shipAction_ == 0
                ? static_cast<int>(ShipRow::Launch)
                : static_cast<int>(ShipRow::Back));
        }
        return;
    }

    if (input.tap) {
        for (int i = 0; i < 3; i++) {
            if (shipRects_[i].contains(input.tapX, input.tapY)) {
                selectedShip_ = i;
                shipFocus_ = true;
                audio_.play(Audio::Sfx::MenuMove);
                return;
            }
        }
        if (shipRects_[static_cast<int>(ShipRow::Launch)].contains(input.tapX, input.tapY)) {
            activateShipRow(static_cast<int>(ShipRow::Launch));
            return;
        }
        if (shipRects_[static_cast<int>(ShipRow::Back)].contains(input.tapX, input.tapY)) {
            activateShipRow(static_cast<int>(ShipRow::Back));
            return;
        }
    }
}

// ---------------------------------------------------------------------------
// updateStageSelect
// ---------------------------------------------------------------------------

void Game::updateStageSelect(const GameInput& input) {
    constexpr int STAGE_COUNT = 5;
    constexpr int LAUNCH = 5;
    constexpr int BACK = 6;
    constexpr int CURSOR_COUNT = 7;

    if (input.pause) {
        audio_.play(Audio::Sfx::MenuBack);
        screen_ = Screen::Title;
        return;
    }

    if (input.navUp) {
        stageCursor_ = (stageCursor_ + CURSOR_COUNT - 1) % CURSOR_COUNT;
        if (stageCursor_ < STAGE_COUNT) {
            stageSelect_ = stageCursor_;
        }
        audio_.play(Audio::Sfx::MenuMove);
    }
    if (input.navDown) {
        stageCursor_ = (stageCursor_ + 1) % CURSOR_COUNT;
        if (stageCursor_ < STAGE_COUNT) {
            stageSelect_ = stageCursor_;
        }
        audio_.play(Audio::Sfx::MenuMove);
    }
    if (input.navLeft || input.navRight) {
        if (stageCursor_ < STAGE_COUNT) {
            selectedShip_ = (selectedShip_ + (input.navRight ? 1 : 2)) % 3;
        } else {
            stageCursor_ = input.navRight ? BACK : LAUNCH;
        }
        audio_.play(Audio::Sfx::MenuMove);
    }

    if (input.confirm) {
        if (stageCursor_ == BACK) {
            audio_.play(Audio::Sfx::MenuBack);
            screen_ = Screen::Title;
        } else {
            audio_.play(Audio::Sfx::MenuSelect);
            startGame(stageSelect_ + 1);
        }
        return;
    }

    if (input.tap) {
        for (int i = 0; i < STAGE_COUNT; i++) {
            if (stageRects_[i].contains(input.tapX, input.tapY)) {
                stageSelect_ = i;
                stageCursor_ = i;
                audio_.play(Audio::Sfx::MenuMove);
                return;
            }
        }
        if (stageShipRect_.contains(input.tapX, input.tapY)) {
            const int center = stageShipRect_.x + stageShipRect_.w / 2;
            selectedShip_ = (selectedShip_ + (input.tapX >= center ? 1 : 2)) % 3;
            audio_.play(Audio::Sfx::MenuMove);
            return;
        }
        if (stageLaunchRect_.contains(input.tapX, input.tapY)) {
            audio_.play(Audio::Sfx::MenuSelect);
            startGame(stageSelect_ + 1);
            return;
        }
        if (stageBackRect_.contains(input.tapX, input.tapY)) {
            audio_.play(Audio::Sfx::MenuBack);
            screen_ = Screen::Title;
            return;
        }
    }
}

// ---------------------------------------------------------------------------
// updateSettings
// ---------------------------------------------------------------------------

void Game::updateSettings(const GameInput& input) {
    if (input.pause) {
        audio_.play(Audio::Sfx::MenuBack);
        screen_ = settingsFromPause_ ? Screen::Paused : Screen::Title;
        return;
    }
    if (input.navUp) {
        settingsRow_ = (settingsRow_ + static_cast<int>(SettingsRow::Count) - 1) %
                       static_cast<int>(SettingsRow::Count);
        audio_.play(Audio::Sfx::MenuMove);
    }
    if (input.navDown) {
        settingsRow_ = (settingsRow_ + 1) % static_cast<int>(SettingsRow::Count);
        audio_.play(Audio::Sfx::MenuMove);
    }
    if (input.navLeft || input.navRight) {
        changeSetting(settingsRow_, input.navRight ? 1 : -1);
        return;
    }
    if (input.confirm) {
        activateSettingsRow(settingsRow_);
        return;
    }
    if (input.tap) {
        for (int i = 0; i < static_cast<int>(SettingsRow::Count); i++) {
            if (!settingsRects_[i].contains(input.tapX, input.tapY)) {
                continue;
            }
            settingsRow_ = i;
            const SettingsRow row = static_cast<SettingsRow>(i);
            if (row == SettingsRow::Controls || row == SettingsRow::Back) {
                activateSettingsRow(i);
            } else {
                const Rect& rect = settingsRects_[i];
                const char* value = settingsValue(i);
                int direction = 1;
                if (value != nullptr) {
                    const int valueRight = rect.x + rect.w - 11;
                    const int valueX = valueRight -
                        gfx::measureText(value, gfx::FONT_5X7_PROPORTIONAL);
                    direction = input.tapX < valueX ? -1 : 1;
                } else {
                    direction = input.tapX < rect.x + rect.w / 2 ? -1 : 1;
                }
                changeSetting(i, direction);
            }
            return;
        }
    }
}

// ---------------------------------------------------------------------------
// updateControls
// ---------------------------------------------------------------------------

void Game::updateControls(const GameInput& input) {
    if (input.confirm || input.tap || input.pause) {
        audio_.play(Audio::Sfx::MenuBack);
        screen_ = Screen::Settings;
    }
}

// ---------------------------------------------------------------------------
// updatePaused
// ---------------------------------------------------------------------------

void Game::updatePaused(const GameInput& input) {
    const Rect pauseButton { width_ - 42, 0, 42, 26 };
    if (input.pause || (input.tap && pauseButton.contains(input.tapX, input.tapY))) {
        audio_.play(Audio::Sfx::MenuBack);
        frozenWorld_.reset();
        screen_ = Screen::Playing;
        return;
    }
    if (input.navUp) {
        pauseRow_ = (pauseRow_ + static_cast<int>(PauseRow::Count) - 1) % static_cast<int>(PauseRow::Count);
        audio_.play(Audio::Sfx::MenuMove);
    }
    if (input.navDown) {
        pauseRow_ = (pauseRow_ + 1) % static_cast<int>(PauseRow::Count);
        audio_.play(Audio::Sfx::MenuMove);
    }
    if (input.confirm) {
        activatePauseRow(pauseRow_);
        return;
    }
    if (input.tap) {
        for (int i = 0; i < static_cast<int>(PauseRow::Count); i++) {
            if (pauseRects_[i].contains(input.tapX, input.tapY)) {
                pauseRow_ = i;
                activatePauseRow(i);
                return;
            }
        }
    }
}

// ---------------------------------------------------------------------------
// updateGameOver
// ---------------------------------------------------------------------------

void Game::updateGameOver(float dt, const GameInput& input) {
    if (gameOverDelay_ > 0) {
        gameOverDelay_ -= dt;
        return;
    }
    if (input.navUp || input.navDown) {
        overRow_ = (overRow_ + 1) % static_cast<int>(OverRow::Count);
        audio_.play(Audio::Sfx::MenuMove);
    }
    if (input.confirm) {
        activateOverRow(overRow_);
        return;
    }
    if (input.tap) {
        for (int i = 0; i < static_cast<int>(OverRow::Count); i++) {
            if (overRects_[i].contains(input.tapX, input.tapY)) {
                overRow_ = i;
                activateOverRow(i);
                return;
            }
        }
    }
}

// ---------------------------------------------------------------------------
// applyShipStats
// ---------------------------------------------------------------------------

void Game::applyShipStats(int index) {
    index = clampi(index, 0, 2);
    selectedShip_ = index;
    const ShipSpec& ship = SHIP_SPECS[index];
    shipSpeedScale_ = ship.speed;
    shipHitboxScale_ = ship.hitbox;
    shipGunTier_ = ship.guns;
    shipExtraLives_ = ship.extraLives;
}

// ---------------------------------------------------------------------------
// activateShipRow
// ---------------------------------------------------------------------------

void Game::activateShipRow(int row) {
    if (row >= 0 && row < 3) {
        selectedShip_ = row;
        shipFocus_ = true;
        audio_.play(Audio::Sfx::MenuSelect);
        return;
    }
    if (row == static_cast<int>(ShipRow::Launch)) {
        audio_.play(Audio::Sfx::MenuSelect);
        startGame();
        return;
    }
    audio_.play(Audio::Sfx::MenuBack);
    screen_ = Screen::Title;
}

// ---------------------------------------------------------------------------
// updateVictory
// ---------------------------------------------------------------------------

void Game::updateVictory(float dt, const GameInput& input) {
    if (victoryDelay_ > 0) {
        victoryDelay_ -= dt;
        return;
    }
    if (input.confirm || input.tap || input.pause) {
        audio_.play(Audio::Sfx::MenuBack);
        returnToTitle();
    }
}

// ---------------------------------------------------------------------------
// activateMenuRow
// ---------------------------------------------------------------------------

void Game::activateMenuRow(int row) {
    audio_.play(Audio::Sfx::MenuSelect);
    switch (static_cast<MenuRow>(row)) {
        case MenuRow::Start:
            shipFocus_ = true;
            shipAction_ = 0;
            screen_ = Screen::ShipSelect;
            break;
        case MenuRow::StageSelect:
            stageSelect_ = 0;
            stageCursor_ = 0;
            screen_ = Screen::StageSelect;
            break;
        case MenuRow::Settings:
            settingsFromPause_ = false;
            settingsRow_ = 0;
            screen_ = Screen::Settings;
            break;
        case MenuRow::Quit:
            quitRequested_ = true;
            break;
        default:
            break;
    }
}

// ---------------------------------------------------------------------------
// activatePauseRow
// ---------------------------------------------------------------------------

void Game::activatePauseRow(int row) {
    audio_.play(Audio::Sfx::MenuSelect);
    switch (static_cast<PauseRow>(row)) {
        case PauseRow::Resume:
            frozenWorld_.reset();
            screen_ = Screen::Playing;
            break;
        case PauseRow::Restart:
            startGame(sector_);
            break;
        case PauseRow::Settings:
            settingsFromPause_ = true;
            settingsRow_ = 0;
            screen_ = Screen::Settings;
            break;
        case PauseRow::Quit:
            returnToTitle();
            break;
        default:
            break;
    }
}

// ---------------------------------------------------------------------------
// activateSettingsRow
// ---------------------------------------------------------------------------

void Game::activateSettingsRow(int row) {
    switch (static_cast<SettingsRow>(row)) {
        case SettingsRow::Controls:
            audio_.play(Audio::Sfx::MenuSelect);
            screen_ = Screen::Controls;
            break;
        case SettingsRow::Back:
            audio_.play(Audio::Sfx::MenuBack);
            screen_ = settingsFromPause_ ? Screen::Paused : Screen::Title;
            break;
        default:
            changeSetting(row, 1);
            break;
    }
}

// ---------------------------------------------------------------------------
// changeSetting
// ---------------------------------------------------------------------------

void Game::changeSetting(int row, int direction) {
    if (direction == 0) {
        return;
    }
    switch (static_cast<SettingsRow>(row)) {
        case SettingsRow::Sound:
            cycleAudioMode(direction);
            break;
        case SettingsRow::Difficulty:
            difficulty_ = (difficulty_ + (direction > 0 ? 1 : 2)) % 3;
            saveSettings();
            break;
        case SettingsRow::Mode:
            endlessMode_ = !endlessMode_;
            saveSettings();
            break;
        case SettingsRow::ShowFps:
            showFps_ = !showFps_;
            saveSettings();
            break;
        case SettingsRow::Scanlines:
            scanlines_ = !scanlines_;
            saveSettings();
            break;
        case SettingsRow::FlashFx:
            flashes_ = !flashes_;
            saveSettings();
            break;
        default:
            break;
    }
    audio_.play(Audio::Sfx::MenuMove);
}

// ---------------------------------------------------------------------------
// activateOverRow
// ---------------------------------------------------------------------------

void Game::activateOverRow(int row) {
    audio_.play(Audio::Sfx::MenuSelect);
    switch (static_cast<OverRow>(row)) {
        case OverRow::Retry:
            startGame(sector_);
            break;
        case OverRow::Title:
            returnToTitle();
            break;
        default:
            break;
    }
}
