#include "Game.h"
#include "GameUtil.h"

// ---------------------------------------------------------------------------
// retintBackground
// ---------------------------------------------------------------------------

void Game::retintBackground() {
    if (backgroundBase_ == nullptr || !backgroundBase_->valid()) {
        return;
    }

    const int width = backgroundBase_->width();
    const int height = backgroundBase_->height();
    if (background_ == nullptr || background_->width() != width || background_->height() != height) {
        background_ = std::make_unique<gfx::Canvas>(width, height, DISPLAY_COLOR_FORMAT_RGB565);
    }
    if (background_ == nullptr || !background_->valid()) {
        return;
    }

    uint16_t tint = 0x033F;
    switch ((sector_ - 1) % 5) {
        case 1: tint = 0xF81F; break; // shard magenta
        case 2: tint = 0xFD20; break; // cinder amber
        case 3: tint = 0x681F; break; // static violet
        case 4: tint = 0x4000; break; // null deep red
        default: break;               // orbit cyan/blue
    }

    const int sourceStride = static_cast<int>(pixel_buffer_get_stride_bytes(backgroundBase_->buffer()) / 2);
    const int destStride = static_cast<int>(pixel_buffer_get_stride_bytes(background_->buffer()) / 2);
    const auto* source = static_cast<const uint16_t*>(pixel_buffer_get_data(backgroundBase_->buffer()));
    auto* dest = static_cast<uint16_t*>(pixel_buffer_get_data(background_->buffer()));
    for (int y = 0; y < height; y++) {
        const auto* sourceRow = source + static_cast<std::size_t>(y) * sourceStride;
        auto* destRow = dest + static_cast<std::size_t>(y) * destStride;
        for (int x = 0; x < width; x++) {
            destRow[x] = blendTint(sourceRow[x], tint, 28);
        }
    }
}

// ---------------------------------------------------------------------------
// draw
// ---------------------------------------------------------------------------

void Game::draw(gfx::Surface& surface) const {
    switch (screen_) {
        case Screen::Title:
            drawBackground(surface);
            drawStars(surface);
            drawTitle(surface);
            break;
        case Screen::ShipSelect:
            drawBackground(surface);
            drawStars(surface);
            drawShipSelect(surface);
            break;
        case Screen::StageSelect:
            drawBackground(surface);
            drawStars(surface);
            drawStageSelect(surface);
            break;
        case Screen::Settings:
            if (settingsFromPause_) {
                if (!drawFrozenWorld(surface)) {
                    drawWorld(surface);
                    surface.blendRect(0, 0, width_, height_, UI_INK, 118);
                }
            } else {
                drawBackground(surface);
                drawStars(surface);
            }
            drawSettings(surface);
            break;
        case Screen::Controls:
            if (settingsFromPause_) {
                if (!drawFrozenWorld(surface)) {
                    drawWorld(surface);
                    surface.blendRect(0, 0, width_, height_, UI_INK, 118);
                }
            } else {
                drawBackground(surface);
                drawStars(surface);
            }
            drawControls(surface);
            break;
        case Screen::Playing:
            drawWorld(surface);
            break;
        case Screen::Paused:
            if (!drawFrozenWorld(surface)) {
                drawWorld(surface);
            }
            drawPaused(surface);
            break;
        case Screen::GameOver:
            if (!drawFrozenWorld(surface)) {
                drawWorld(surface);
            }
            drawGameOver(surface);
            break;
        case Screen::Victory:
            drawBackground(surface);
            drawStars(surface);
            drawVictory(surface);
            break;
    }

    if (screen_ == Screen::Playing && screenFade_ > 0.001f) {
        const auto alpha = static_cast<uint8_t>(clampf(screenFade_, 0.0f, 1.0f) * 235.0f);
        surface.blendRect(0, 0, width_, height_, UI_INK, alpha);
    }

    // One soft CRT refresh on menu transitions. A single alpha-blended line, only on the
    // information screens; pause and game over stay still. It fades as it travels so it reads as a
    // scanline rather than a moving bar.
    const bool sweepScreen =
        screen_ == Screen::Title ||
        screen_ == Screen::StageSelect ||
        screen_ == Screen::Settings ||
        screen_ == Screen::Controls;
    if (sweepScreen && screenAge_ < 0.95f) {
        const float progress = screenAge_ / 0.95f;
        const int sweepY = static_cast<int>(progress * (height_ + 16.0f)) - 8;
        if (sweepY >= 0 && sweepY < height_) {
            const auto alpha = static_cast<uint8_t>(64.0f * (1.0f - progress * 0.6f));
            surface.blendRect(0, sweepY, width_, 1, UI_CYAN, alpha);
        }
    }
}

// ---------------------------------------------------------------------------
// drawBackground
// ---------------------------------------------------------------------------

void Game::drawBackground(gfx::Surface& surface) const {
    if (background_ != nullptr && background_->valid()) {
        // One slow parallax layer: nebula wisps, a distant ringed planet and derelict
        // silhouettes. The tile wraps; on wide frames it is repeated as often as needed.
        if (shakeX_ != 0 || shakeY_ != 0) {
            // Cover the edges exposed by the camera shake.
            surface.fillRect(0, 0, width_, height_, 0x0008);
        }
        const int backgroundWidth = background_->width();
        const int offset = static_cast<int>(time_ * 9.0f) % backgroundWidth;
        for (int x = -offset + shakeX_ - 8; x < width_ + 8; x += backgroundWidth) {
            int sourceX = 0;
            int destX = x;
            if (destX < 0) {
                sourceX = -destX;
                destX = 0;
            }
            const int width = std::min(backgroundWidth - sourceX, width_ - destX);
            if (width > 0) {
                surface.blit(*background_->buffer(), sourceX, 0, width, height_, destX, shakeY_);
            }
        }
    } else {
        // Fallback when the art asset is missing.
        surface.gradient({ 0, 0, width_, height_ }, 0x0861, 0x0004, false);
        surface.fillEllipse(width_ / 3, height_ / 3, width_ / 4, height_ / 6, 0x1004);
        surface.fillEllipse((width_ * 2) / 3, (height_ * 3) / 4, width_ / 3, height_ / 7, 0x0808);
    }

    if (scanlines_) {
        // A faint scanline pattern sits behind the entities, so the playfield reads as a display.
        for (int y = 0; y < height_; y += 4) {
            surface.hline(0, y, width_, 0x0008);
        }
    }
}

// ---------------------------------------------------------------------------
// drawStars
// ---------------------------------------------------------------------------

void Game::drawStars(gfx::Surface& surface) const {
    for (const auto& star : stars_) {
        surface.hline(
            static_cast<int>(star.x) + shakeX_,
            static_cast<int>(star.y) + shakeY_,
            star.size,
            star.color
        );
    }
}

// ---------------------------------------------------------------------------
// drawStageProps
// ---------------------------------------------------------------------------

void Game::drawStageProps(gfx::Surface& surface) const {
    const int stage = (sector_ - 1) % 5;
    const int sx = shakeX_;
    const int sy = shakeY_;

    switch (stage) {
        case 0: {
            // Orbitfall: a faint defence ring and drifting orbital wreckage.
            const int ringX = width_ - 58 + sx;
            const int ringY = 46 + sy;
            surface.drawEllipse(ringX, ringY, 46, 13, 0x18E3);
            surface.drawEllipse(ringX, ringY, 35, 8, 0x2104);
            for (int i = 0; i < 3; i++) {
                const int travel = static_cast<int>(time_ * (7.0f + i * 2.0f) + i * 91.0f) %
                                   (width_ + 96);
                const int x = width_ + 48 - travel + sx;
                const int y = 34 + i * 56 + sy;
                surface.fillRect(x, y, 5 + i, 2 + (i & 1), 0x2104);
                surface.hline(x + 1, y - 1, 3, 0x3186);
            }
            break;
        }
        case 1: {
            // Shard Reach: floating crystal fragments.
            for (int i = 0; i < 3; i++) {
                const int x = 52 + i * 96 + sx;
                const int y = 50 + (i * 37) % 90 +
                              static_cast<int>(triangle(time_ * 0.10f + i * 0.31f) * 4.0f) + sy;
                const gfx::Point shard[4] = {
                    { x, y - 9 }, { x + 6, y }, { x, y + 10 }, { x - 6, y },
                };
                surface.fillPolygon(shard, 4, 0x3008);
                surface.line(x, y - 9, x + 6, y, 0x5010);
                surface.line(x, y + 10, x - 6, y, 0x5010);
            }
            break;
        }
        case 2: {
            // Cinder Expanse: lava haze and volcano silhouettes along the floor.
            const int base = height_ - PLAY_BOTTOM_MARGIN + 4 + sy;
            for (int i = 0; i < 4; i++) {
                surface.hline(0, base - i * 2, width_, i == 0 ? 0x3000 : 0x2000);
            }
            for (int side = 0; side < 2; side++) {
                const int bx = (side ? width_ - 72 : 72) + sx;
                surface.fillTriangle(bx - 26, base, bx + 26, base, bx - 3, base - 24, 0x2104);
                surface.fillTriangle(bx + 2, base, bx + 18, base, bx + 8, base - 15, 0x2104);
                surface.hline(bx - 12, base - 21, 8, 0x5000);
                surface.hline(bx - 10, base - 20, 4, 0xFD80);
            }
            break;
        }
        case 3: {
            // Static Front: listener pylons and faint interference bands.
            for (int i = 0; i < 5; i++) {
                surface.hline(0, 29 + i * 44 + sy, width_, 0x1084);
            }
            for (int side = 0; side < 2; side++) {
                const int x = (side ? width_ - 42 : 42) + sx;
                const int top = 34 + sy;
                surface.vline(x, top, 32, 0x294A);
                surface.hline(x - 7, top + 7, 15, 0x294A);
                surface.hline(x - 4, top + 20, 9, 0x294A);
                const bool blink = ((static_cast<int>(time_ * 3.0f) + side) & 1) == 0;
                surface.fillRect(x - 1, top - 2, 3, 3, blink ? 0x481F : 0x2104);
            }
            break;
        }
        default: {
            // Null Citadel: black monoliths with slow red beacons.
            const int top = 30 + sy;
            for (int i = 0; i < 4; i++) {
                const int x = 24 + i * 86 + sx;
                const int h = 18 + (i & 1) * 10;
                surface.fillRect(x, top, 12, h, 0x1082);
                surface.vline(x, top, h, 0x294A);
                const bool blink = ((static_cast<int>(time_ * 2.0f) + i) & 1) == 0;
                surface.fillRect(x + 5, top + 3, 2, 2, blink ? 0xF800 : 0x3000);
            }
            const int bottom = height_ - PLAY_BOTTOM_MARGIN - 4 + sy;
            for (int i = 0; i < 3; i++) {
                const int x = 60 + i * 100 + sx;
                surface.fillRect(x, bottom - 14, 9, 14, 0x1082);
                surface.vline(x, bottom - 14, 14, 0x294A);
            }
            break;
        }
    }
}

// ---------------------------------------------------------------------------
// drawTunnelWalls
// ---------------------------------------------------------------------------

void Game::drawTunnelWalls(gfx::Surface& surface) const {
    const int top = static_cast<int>(tunnelTop_) + shakeY_;
    const int bottom = static_cast<int>(tunnelBottom_) + shakeY_;
    const int wallTop = 15;
    const int wallBottom = height_ - 20;
    const int scroll = (static_cast<int>(time_ * 90.0f) % 28);

    if (top > wallTop) {
        const int h = top - wallTop;
        surface.fillRect(0, wallTop, width_, h, 0x0821);
        for (int x = -scroll + 4; x < width_; x += 28) {
            surface.vline(x + shakeX_, wallTop, h, 0x18E3);
        }
        surface.hline(0, top - 2, width_, 0x0318);
        surface.hline(0, top - 1, width_, UI_CYAN_DIM);
        surface.hline(0, top, width_, UI_CYAN);
    }

    if (bottom < wallBottom) {
        const int h = wallBottom - bottom;
        surface.fillRect(0, bottom, width_, h, 0x0821);
        for (int x = -scroll + 4; x < width_; x += 28) {
            surface.vline(x + shakeX_, bottom, h, 0x18E3);
        }
        surface.hline(0, bottom, width_, UI_CYAN);
        surface.hline(0, bottom + 1, width_, UI_CYAN_DIM);
        surface.hline(0, bottom + 2, width_, 0x0318);
    }
}

// ---------------------------------------------------------------------------
// drawHazardBeams
// ---------------------------------------------------------------------------

void Game::drawHazardBeams(gfx::Surface& surface) const {
    if (hazardType_ != HazardType::MeteorGates || hazardBeamState_ == 0) {
        return;
    }
    const int y = static_cast<int>(hazardBeamY_) + shakeY_;
    if (hazardBeamState_ == 1) {
        surface.hline(0, y, width_, 0x3008);
        for (int x = 0; x < width_; x += 12) {
            if (((x / 12) + static_cast<int>(time_ * 10.0f)) & 1) {
                surface.hline(x, y, 7, 0xF81F);
            }
        }
    } else {
        surface.fillRect(0, y - 3, width_, 7, 0x3008);
        surface.fillRect(0, y - 1, width_, 3, 0xF81F);
        surface.hline(0, y, width_, 0xFFFF);
    }
}

// ---------------------------------------------------------------------------
// drawHazardPlumes
// ---------------------------------------------------------------------------

void Game::drawHazardPlumes(gfx::Surface& surface) const {
    if (hazardType_ != HazardType::VolcanicPlumes || hazardPlumeState_ == 0) {
        return;
    }
    const int x = static_cast<int>(hazardPlumeX_) + shakeX_;
    const int base = height_ - PLAY_BOTTOM_MARGIN + 2;
    const int top = PLAY_TOP - 2;

    if (hazardPlumeState_ == 1) {
        // Glowing vent and a dashed lava warning.
        surface.fillEllipse(x, base, 9, 4, 0x3000);
        surface.drawEllipse(x, base, 10, 5, UI_RED);
        surface.fillEllipse(x, base, 5, 2, UI_AMBER);
        for (int y = base - 10; y > top; y -= 14) {
            if (((y / 14) + static_cast<int>(time_ * 10.0f)) & 1) {
                surface.vline(x, y - 7, 8, UI_AMBER);
            }
        }
    } else {
        // Tapered lava column: dark red flare, red body, amber edge and white-hot core.
        const int wobble = static_cast<int>(triangle(time_ * 7.0f) * 2.0f);
        const int halfBase = 10 + wobble;
        const int halfTop = 4;
        const gfx::Point outer[4] = {
            { x - halfBase - 4, base },
            { x + halfBase + 4, base },
            { x + halfTop + 2, top },
            { x - halfTop - 2, top },
        };
        const gfx::Point red[4] = {
            { x - halfBase, base },
            { x + halfBase, base },
            { x + halfTop, top },
            { x - halfTop, top },
        };
        const gfx::Point amber[4] = {
            { x - halfBase + 3, base },
            { x + halfBase - 3, base },
            { x + 2, top },
            { x - 2, top },
        };
        const gfx::Point core[4] = {
            { x - 2, base },
            { x + 2, base },
            { x + 1, top },
            { x - 1, top },
        };
        surface.fillPolygon(outer, 4, 0x3000);
        surface.fillPolygon(red, 4, UI_RED);
        surface.fillPolygon(amber, 4, UI_AMBER);
        surface.fillPolygon(core, 4, 0xFFFF);
        surface.fillEllipse(x, base, halfBase + 4, 4, 0x3000);
        surface.fillEllipse(x, base, halfBase, 3, UI_AMBER);
    }
}

// ---------------------------------------------------------------------------
// drawHazardStorm
// ---------------------------------------------------------------------------

void Game::drawHazardStorm(gfx::Surface& surface) const {
    if (hazardType_ != HazardType::IonStorm && hazardType_ != HazardType::TrenchRun) {
        return;
    }
    const int top = PLAY_TOP;
    const int bottom = height_ - PLAY_BOTTOM_MARGIN;
    const int span = bottom - top;
    if (span <= 0) {
        return;
    }

    if (hazardType_ == HazardType::IonStorm) {
        // Sparse diagonal wind streaks.
        const int offset = static_cast<int>(time_ * 130.0f) % 26;
        for (int i = 0; i < 10; i++) {
            const int x = (i * 37 + offset) % width_;
            const int y = top + (i * 23) % span;
            surface.line(x, y, x + 8, y + 16, 0x0318);
            surface.line(x + 8, y + 16, x + 10, y + 20, UI_CYAN_DIM);
        }
    }

    const int x = static_cast<int>(hazardBoltX_) + shakeX_;
    if (hazardBoltState_ == 1) {
        for (int y = top; y < bottom; y += 10) {
            if (((y / 10) + static_cast<int>(time_ * 12.0f)) & 1) {
                surface.vline(x, y, 6, UI_CYAN);
            }
        }
        surface.fillTriangle(x - 4, top, x + 4, top, x, top + 8, 0xFFFF);
        surface.fillEllipse(x, bottom, 6, 2, UI_CYAN_DIM);
    } else if (hazardBoltState_ == 2) {
        int previousX = x;
        for (int y = top; y < bottom; y += 8) {
            const int jitter = ((static_cast<int>(time_ * 55.0f) + y) % 5) - 2;
            const int nextX = x + ((y / 8) & 1 ? 4 : -4) + jitter;
            surface.line(previousX, y, nextX, y + 8, 0x0318);
            surface.line(previousX, y, nextX, y + 8, UI_CYAN);
            surface.line(previousX + 1, y, nextX + 1, y + 8, 0xFFFF);
            previousX = nextX;
        }
        surface.fillEllipse(x, bottom, 9, 3, UI_CYAN_DIM);
        surface.fillEllipse(x, top, 6, 2, 0x0318);
    }
}

// ---------------------------------------------------------------------------
// drawWorld
// ---------------------------------------------------------------------------

void Game::drawWorld(gfx::Surface& surface) const {
    const bool trenchView = flow_ == Flow::Tunnel ||
        (flow_ == Flow::Hazard && hazardType_ == HazardType::TrenchRun);
    if (trenchView) {
        // Only render the backdrop in the open corridor; the opaque walls cover the rest.
        const int clipTop = std::max(15, static_cast<int>(tunnelTop_) + shakeY_ - 2);
        const int clipBottom = std::min(height_ - 20, static_cast<int>(tunnelBottom_) + shakeY_ + 2);
        if (clipBottom > clipTop) {
            surface.setClip({ 0, clipTop, width_, clipBottom });
            drawBackground(surface);
            drawStars(surface);
            surface.resetClip();
        }
        drawTunnelWalls(surface);
    } else {
        drawBackground(surface);
        drawStars(surface);
    }
    if (!trenchView) {
        drawStageProps(surface);
    }
    drawPowerUps(surface);
    drawEnemies(surface);
    drawBoss(surface);
    drawBullets(surface);
    drawPlayer(surface);
    if (lives_ > 0 &&
        activePrimary_ == static_cast<int>(LoadoutSlot::Laser) &&
        loadout_[static_cast<int>(LoadoutSlot::Laser)] > 0) {
        const int tier = loadout_[static_cast<int>(LoadoutSlot::Laser)];
        const int beamY = static_cast<int>(playerY_) + shakeY_;
        const int beamX = static_cast<int>(playerX_) + 16 + shakeX_;
        if (beamX < width_) {
            const int halfH = 1 + tier;
            surface.fillRect(beamX, beamY - halfH - 1, width_ - beamX, (halfH + 1) * 2, 0x0318);
            surface.fillRect(beamX, beamY - halfH, width_ - beamX, halfH * 2, 0x07FF);
            surface.fillRect(beamX, beamY - 1, width_ - beamX, 2, 0xFFFF);
        }
    }
    if (flow_ == Flow::Hazard) {
        drawHazardBeams(surface);
        drawHazardPlumes(surface);
        drawHazardStorm(surface);
    }
    drawExplosions(surface);
    drawParticles(surface);
    drawFloatingTexts(surface);
    drawHud(surface);
    // The banner belongs to the live playfield; pause/game-over panels must sit above it.
    if (screen_ == Screen::Playing) {
        if (flow_ == Flow::StageIntro) {
            drawStageIntro(surface);
        }
        drawBanner(surface);
    }

    if (hitFlash_ > 0) {
        const uint8_t alpha = static_cast<uint8_t>(std::min(90.0f, hitFlash_ * 700.0f));
        surface.blendRect(0, 0, width_, height_, hitFlashColor_, alpha);
    }
}

// ---------------------------------------------------------------------------
// drawPowerUps
// ---------------------------------------------------------------------------

void Game::drawPowerUps(gfx::Surface& surface) const {
    for (const auto& powerup : powerups_) {
        if (!powerup.active) continue;
        const int x = static_cast<int>(powerup.x) + shakeX_;
        const int y = static_cast<int>(powerup.y) + shakeY_;
        const int tagY = (y < 38) ? y + 10 : y - 15;

        if (powerup.type == PowerUpType::Token) {
            const int pulse = static_cast<int>(triangle(powerup.age * 4.0f) * 2.0f);
            surface.fillCircle(x, y, 9 + pulse, 0x3008);
            surface.drawCircle(x, y, 10, UI_MAGENTA);
            surface.fillTriangle(x, y - 7, x + 6, y, x, y + 7, 0xF81F);
            surface.fillTriangle(x, y - 7, x - 6, y, x, y + 7, 0xF81F);
            surface.fillRect(x - 1, y - 1, 2, 2, 0xFFFF);
            const int tagWidth = gfx::measureText("TKN", gfx::FONT_5X7);
            drawTextShadowed(surface, x - tagWidth / 2, tagY, "TKN", gfx::FONT_5X7, UI_MAGENTA);
            continue;
        }

        uint16_t glow = 0x0318;
        uint16_t ring = UI_TEXT;
        SpriteId id = SpriteId::CapsulePower;
        const char* tag = "";
        switch (powerup.type) {
            case PowerUpType::Power: glow = 0x03E0; ring = UI_GREEN; id = SpriteId::CapsulePower; tag = "PWR"; break;
            case PowerUpType::Shield: glow = 0x033F; ring = UI_CYAN; id = SpriteId::CapsuleShield; tag = "SHD"; break;
            case PowerUpType::Bomb: glow = 0x4010; ring = UI_AMBER; id = SpriteId::CapsuleBomb; tag = "BOMB"; break;
            case PowerUpType::Life: glow = 0x7800; ring = UI_MAGENTA; id = SpriteId::CapsuleLife; tag = "1UP"; break;
            default: break;
        }
        surface.fillCircle(x, y, 8, glow);
        surface.drawCircle(x, y, 10, ring);
        sprites_.draw(surface, id, x, y);

        const int tagWidth = gfx::measureText(tag, gfx::FONT_5X7);
        drawTextShadowed(surface, x - tagWidth / 2, tagY, tag, gfx::FONT_5X7, ring);
    }
}

// ---------------------------------------------------------------------------
// drawEnemies
// ---------------------------------------------------------------------------

void Game::drawEnemies(gfx::Surface& surface) const {
    for (const auto& enemy : enemies_) {
        if (!enemy.active) continue;
        SpriteId id = SpriteId::Drone;
        switch (enemy.type) {
            case EnemyType::Drone: id = SpriteId::Drone; break;
            case EnemyType::Darter: id = SpriteId::Darter; break;
            case EnemyType::Fighter: id = SpriteId::Fighter; break;
            case EnemyType::Gunner: id = SpriteId::Gunner; break;
            case EnemyType::Asteroid:
                if (enemy.hazard &&
                    (hazardType_ == HazardType::MeteorGates ||
                     hazardType_ == HazardType::VolcanicPlumes ||
                     hazardType_ == HazardType::TrenchRun)) {
                    id = SpriteId::Meteor;
                } else {
                    id = (static_cast<int>(time_ * 5.0f + enemy.phase * 2.0f) & 1)
                        ? SpriteId::Asteroid2
                        : SpriteId::Asteroid1;
                }
                break;
        }
        sprites_.draw(
            surface,
            id,
            static_cast<int>(enemy.x) + shakeX_,
            static_cast<int>(enemy.y) + shakeY_
        );
        if (enemy.hitFlash > 0) {
            surface.drawCircle(
                static_cast<int>(enemy.x) + shakeX_,
                static_cast<int>(enemy.y) + shakeY_,
                9,
                0xFFFF
            );
        }
    }
}

// ---------------------------------------------------------------------------
// drawBullets
// ---------------------------------------------------------------------------

void Game::drawBullets(gfx::Surface& surface) const {
    for (const auto& bullet : bullets_) {
        if (!bullet.active) continue;
        const int x = static_cast<int>(bullet.x) + shakeX_;
        const int y = static_cast<int>(bullet.y) + shakeY_;
        switch (bullet.kind) {
            case BulletKind::Side:
                // A normal bullet rotated 90 degrees: bright core and cyan casing.
                surface.fillRect(x - 1, y - 4, 3, 8, UI_CYAN);
                surface.fillRect(x, y - 3, 1, 6, 0xFFFF);
                break;
            case BulletKind::Homing:
                surface.fillRect(x - 4, y - 1, 8, 3, 0xFD20);
                surface.fillTriangle(x + 4, y - 2, x + 8, y, x + 4, y + 2, 0xFFFF);
                break;
            case BulletKind::Plasma:
                surface.fillCircle(x, y, 5, 0x07E0);
                surface.fillCircle(x, y, 3, 0xFFFF);
                surface.drawCircle(x, y, 6, 0x07E0);
                break;
            case BulletKind::Laser:
                surface.fillRect(x - 7, y - 1, 15, 2, 0x07FF);
                surface.fillRect(x - 5, y, 11, 1, 0xFFFF);
                break;
            default:
                sprites_.draw(surface, SpriteId::PlayerBullet, x, y);
                break;
        }
    }
    for (const auto& bullet : enemyBullets_) {
        if (!bullet.active) continue;
        sprites_.draw(
            surface,
            bullet.bossShot ? SpriteId::BossBullet : SpriteId::EnemyBullet,
            static_cast<int>(bullet.x) + shakeX_,
            static_cast<int>(bullet.y) + shakeY_
        );
    }
}

// ---------------------------------------------------------------------------
// drawPlayer
// ---------------------------------------------------------------------------

void Game::drawPlayer(gfx::Surface& surface) const {
    if (lives_ <= 0) {
        return;
    }
    if (invulnerable_ > 0 && (static_cast<int>(time_ * 20.0f) & 1) != 0) {
        return;
    }
    const int x = static_cast<int>(playerX_) + shakeX_;
    const int y = static_cast<int>(playerY_) + shakeY_;
    const SpriteId playerSpriteId = playerSprite();
    const int playerHalfW = sprites_.width(playerSpriteId) / 2;
    const SpriteId flame = (static_cast<int>(time_ * 18.0f) & 1) ? SpriteId::Flame1 : SpriteId::Flame2;
    sprites_.draw(surface, flame, x - playerHalfW - 6, y + 2);
    sprites_.draw(surface, playerSpriteId, x, y);

    if (shield_) {
        const int pulse = static_cast<int>(triangle(time_ * 2.0f) * 2.0f);
        surface.drawCircle(x, y, 22 + pulse, 0x07FF);
        surface.drawCircle(x, y, 24 + pulse, 0x0318);
    }
}

// ---------------------------------------------------------------------------
// drawExplosions
// ---------------------------------------------------------------------------

void Game::drawExplosions(gfx::Surface& surface) const {
    for (const auto& explosion : explosions_) {
        if (!explosion.active) continue;
        const float t = explosion.age / explosion.duration;
        const int frame = clampi(static_cast<int>(t * 4.0f), 0, 3);
        SpriteId id = SpriteId::Explosion1;
        if (explosion.big) {
            switch (frame) {
                case 0: id = SpriteId::ExplosionBig1; break;
                case 1: id = SpriteId::ExplosionBig2; break;
                case 2: id = SpriteId::ExplosionBig3; break;
                default: id = SpriteId::ExplosionBig4; break;
            }
        } else {
            switch (frame) {
                case 0: id = SpriteId::Explosion1; break;
                case 1: id = SpriteId::Explosion2; break;
                case 2: id = SpriteId::Explosion3; break;
                default: id = SpriteId::Explosion4; break;
            }
        }
        sprites_.draw(
            surface,
            id,
            static_cast<int>(explosion.x) + shakeX_,
            static_cast<int>(explosion.y) + shakeY_
        );
    }
}

// ---------------------------------------------------------------------------
// drawParticles
// ---------------------------------------------------------------------------

void Game::drawParticles(gfx::Surface& surface) const {
    for (const auto& particle : particles_) {
        if (!particle.active) continue;
        const int size = particle.life > particle.maxLife * 0.5f ? 3 : 2;
        surface.fillRect(
            static_cast<int>(particle.x) + shakeX_,
            static_cast<int>(particle.y) + shakeY_,
            size,
            size,
            particle.color
        );
    }
}

// ---------------------------------------------------------------------------
// drawFloatingTexts
// ---------------------------------------------------------------------------

void Game::drawFloatingTexts(gfx::Surface& surface) const {
    for (const auto& text : floatingTexts_) {
        if (!text.active) continue;
        const int width = gfx::measureText(text.text, gfx::FONT_5X7_PROPORTIONAL);
        drawTextShadowed(
            surface,
            static_cast<int>(text.x) - width / 2,
            static_cast<int>(text.y),
            text.text,
            gfx::FONT_5X7_PROPORTIONAL,
            text.color
        );
    }
}


// ---------------------------------------------------------------------------
// drawHud
// ---------------------------------------------------------------------------

void Game::drawHud(gfx::Surface& surface) const {
    char text[48];
    char value[16];

    // Top rail: a flat dark strip that fades into the playfield, with one cyan edge. Flat fills are
    // cheaper than a per-pixel gradient on the S3's software path.
    surface.fillRect(0, 0, width_, 13, UI_INK);
    surface.hline(0, 13, width_, UI_CYAN_DIM);
    surface.hline(0, 14, width_, UI_LINE);

    auto drawStat = [&](int x, const char* label, const char* val, uint16_t color) {
        surface.drawText(x, 3, label, gfx::FONT_5X7, UI_DIM);
        x += gfx::measureText(label, gfx::FONT_5X7) + 2;
        surface.drawText(x, 3, val, gfx::FONT_5X7, color);
    };

    std::snprintf(value, sizeof(value), "%06d", score_);
    drawStat(4, "SCORE", value, UI_CYAN);

    if (screen_ == Screen::Playing && bannerTimer_ > 0 && bannerStyle_ == BannerStyle::Hud) {
        drawHudBanner(surface);
    } else {
        const char* centerLabel = "STAGE";
        if (flow_ == Flow::Tunnel) {
            centerLabel = "ITEMS";
            std::snprintf(value, sizeof(value), "%d/%d", tunnelItems_, TUNNEL_ITEMS);
        } else {
            std::snprintf(value, sizeof(value), "%02d", sector_);
        }
        const int sectorLabelW = gfx::measureText(centerLabel, gfx::FONT_5X7);
        const int sectorValueW = gfx::measureText(value, gfx::FONT_5X7);
        const int sectorX = (width_ - sectorLabelW - sectorValueW - 2) / 2;
        surface.drawText(sectorX, 3, centerLabel, gfx::FONT_5X7, UI_DIM);
        surface.drawText(sectorX + sectorLabelW + 2, 3, value, gfx::FONT_5X7, UI_MAGENTA);
    }

    std::snprintf(value, sizeof(value), "%d", lives_);
    std::snprintf(text, sizeof(text), "%d", bombs_);
    const int livesW = gfx::measureText("LIVES", gfx::FONT_5X7) +
                       gfx::measureText(value, gfx::FONT_5X7) + 2;
    const int bombsW = gfx::measureText("BOMBS", gfx::FONT_5X7) +
                       gfx::measureText(text, gfx::FONT_5X7) + 2;
    int rightX = width_ - 22 - livesW - 8 - bombsW;
    drawStat(rightX, "LIVES", value, lives_ > 0 ? UI_GREEN : UI_RED);
    rightX += livesW + 8;
    drawStat(rightX, "BOMBS", text, UI_AMBER);

    // Pause glyph.
    surface.fillRect(width_ - 15, 3, 3, 7, UI_CYAN);
    surface.fillRect(width_ - 9, 3, 3, 7, UI_CYAN);

    if (boss_.state != BossState::Inactive) {
        surface.drawText(4, 16, "BOSS", gfx::FONT_5X7, UI_RED);
        const int barX = 34;
        const int barW = width_ - barX - 8;
        const int barY = 16;
        const int barH = 5;
        surface.fillRect(barX, barY, barW, barH, 0x2104);
        const int fill = static_cast<int>(barW * clampf(static_cast<float>(boss_.hp) / boss_.maxHp, 0, 1));
        if (fill > 0) {
            surface.fillRect(barX, barY, fill, barH, UI_RED);
            surface.fillRect(barX, barY, fill, 1, 0xFFFF);
        }
        for (int i = 1; i < 4; i++) {
            surface.vline(barX + barW * i / 4, barY, barH, UI_INK);
        }
        surface.drawRect(barX, barY, barW, barH, UI_LINE);
    }

    drawLoadoutBar(surface);

    if (godMode_) {
        drawTextShadowed(surface, 4, height_ - 30, "GOD", gfx::FONT_5X7, UI_AMBER);
    }

    if (showFps_ && screen_ == Screen::Playing) {
        std::snprintf(text, sizeof(text), "FPS %d", fps_);
        const int fpsWidth = gfx::measureText(text, gfx::FONT_5X7);
        surface.drawText((width_ - fpsWidth) / 2, height_ - 30, text, gfx::FONT_5X7, UI_GREEN);
    }

    if (screen_ == Screen::Playing && touchControls_) {
        // Touch overlay: an amber bomb key on the right, away from the ship's starting side.
        const Rect bombButton { width_ - 70, height_ - 46, 62, 22 };
        const bool available = bombs_ > 0;
        surface.fillRoundRect(bombButton.x, bombButton.y, bombButton.w, bombButton.h, 6, UI_PANEL);
        surface.drawRoundRect(
            bombButton.x,
            bombButton.y,
            bombButton.w,
            bombButton.h,
            6,
            available ? UI_AMBER : UI_LINE
        );
        sprites_.drawAt(surface, SpriteId::BombIcon, bombButton.x + 6, bombButton.y + 6);
        surface.drawText(
            bombButton.x + 22,
            bombButton.y + 7,
            "BOMB",
            gfx::FONT_5X7,
            available ? UI_TEXT : UI_DIM
        );

        if (touchHintTimer_ > 0) {
            drawTextCentered(surface, height_ - 30, "DRAG TO MOVE", gfx::FONT_5X7_PROPORTIONAL, UI_DIM);
        }
    }
}

// ---------------------------------------------------------------------------
// drawLoadoutBar
// ---------------------------------------------------------------------------

void Game::drawLoadoutBar(gfx::Surface& surface) const {
    const int barH = 20;
    const int y = height_ - barH;
    surface.fillRect(0, y, width_, barH, 0x0801);
    surface.hline(0, y, width_, UI_MAGENTA_DIM);
    surface.hline(0, y + 1, width_, 0x3008);

    static const char* const labels[LOADOUT_SLOTS] = {
        "SPEED", "GUNS", "SIDE", "HOMING", "PLASMA", "LASER", "STEALTH"
    };

    const int slotW = (width_ - 8) / LOADOUT_SLOTS;
    const int totalW = slotW * LOADOUT_SLOTS;
    const int startX = (width_ - totalW) / 2;
    for (int i = 0; i < LOADOUT_SLOTS; i++) {
        const int x = startX + i * slotW;
        const int w = slotW - 2;
        const bool active = i == loadoutCursor_;
        const auto slot = static_cast<LoadoutSlot>(i);
        const bool maxed = loadout_[i] >= loadoutMax(slot);
        const bool primaryActive = isPrimarySlot(i) && i == activePrimary_;

        if (active) {
            surface.blendRect(x, y + 2, w, barH - 4, UI_MAGENTA, 76);
            surface.drawRect(x, y + 2, w, barH - 4, UI_MAGENTA);
        } else {
            surface.drawRect(x, y + 2, w, barH - 4, maxed ? 0x2104 : 0x4208);
        }

        if (primaryActive) {
            surface.hline(x, y + 2, w, UI_GREEN);
        }

        const uint16_t labelColor = active
            ? 0xFFFF
            : (primaryActive ? UI_GREEN : (maxed ? 0x4208 : UI_TEXT));
        const int labelWidth = gfx::measureText(labels[i], gfx::FONT_5X7);
        surface.drawText(x + (w - labelWidth) / 2, y + 4, labels[i], gfx::FONT_5X7, labelColor);

        const int maxTier = loadoutMax(slot);
        const int pipSize = 2;
        const int pipGap = 1;
        const int pipCount = maxTier > 4 ? 4 : maxTier;
        const int pipWidth = pipCount * pipSize + (pipCount - 1) * pipGap;
        const int pipX = x + (w - pipWidth) / 2;
        const int pipY = y + 13;
        for (int p = 0; p < pipCount; p++) {
            const bool on = p < loadout_[i];
            surface.fillRect(
                pipX + p * (pipSize + pipGap),
                pipY,
                pipSize,
                pipSize,
                on ? (active ? UI_MAGENTA : UI_CYAN) : 0x2104
            );
        }
    }

    if (tokenCount_ > 0) {
        const int slot = loadoutCursor_;
        const int cx = startX + slot * slotW + (slotW - 2) / 2;
        const int cy = y - 6;
        const int pulse = static_cast<int>(triangle(time_ * 4.0f) * 1.5f);
        surface.fillCircle(cx, cy, 5 + pulse, 0x3008);
        surface.fillTriangle(cx, cy - 5, cx + 5, cy, cx, cy + 5, UI_MAGENTA);
        surface.fillTriangle(cx, cy - 5, cx - 5, cy, cx, cy + 5, UI_MAGENTA);
        surface.fillRect(cx - 1, cy - 1, 2, 2, 0xFFFF);
        if (tokenCount_ > 1) {
            char count[12];
            std::snprintf(count, sizeof(count), "x%d", tokenCount_);
            surface.drawText(cx + 7, cy - 3, count, gfx::FONT_5X7, 0xFFFF);
        }
    }
}

// ---------------------------------------------------------------------------
// drawBanner
// ---------------------------------------------------------------------------

void Game::drawBanner(gfx::Surface& surface) const {
    if (bannerTimer_ <= 0 || bannerStyle_ != BannerStyle::Large) {
        return;
    }
    drawTextCentered(surface, static_cast<int>(height_ * 0.28f) - 8, banner_, gfx::FONT_DISPLAY, bannerColor_, 2);
}

// ---------------------------------------------------------------------------
// drawHudBanner
// ---------------------------------------------------------------------------

void Game::drawHudBanner(gfx::Surface& surface) const {
    constexpr float BLINK_SECONDS = 0.8f;
    constexpr float BLINK_STEP_SECONDS = 0.2f;
    const float age = bannerDuration_ - bannerTimer_;
    const bool inverted = flashes_ && age < BLINK_SECONDS &&
        (static_cast<int>(age / BLINK_STEP_SECONDS) & 1);
    const uint16_t plateTextColor = bannerColor_ == 0xF800 ? 0xFFFF : UI_INK;

    const int textWidth = gfx::measureText(banner_, gfx::FONT_5X7);
    const int plateWidth = textWidth + 8;
    const int plateX = (width_ - plateWidth) / 2;
    surface.fillRect(plateX, 0, plateWidth, 13, inverted ? UI_INK : bannerColor_);
    surface.drawText(plateX + 4, 3, banner_, gfx::FONT_5X7, inverted ? bannerColor_ : plateTextColor);
}
