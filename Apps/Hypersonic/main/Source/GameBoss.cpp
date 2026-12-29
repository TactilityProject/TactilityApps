#include "Game.h"
#include "GameUtil.h"

// ---------------------------------------------------------------------------
// updateBoss
// ---------------------------------------------------------------------------

void Game::updateBoss(float dt) {
    if (boss_.state == BossState::Inactive) {
        return;
    }
    if (boss_.flash > 0) {
        boss_.flash -= dt;
    }

    if (boss_.state == BossState::Entering) {
        boss_.y += (height_ * 0.5f - boss_.y) * std::min(1.0f, dt * 3.0f);
        boss_.x -= 82.0f * dt;
        if (boss_.x <= boss_.targetX) {
            boss_.x = boss_.targetX;
            boss_.state = BossState::Fighting;
            boss_.attackTimer = 0.9f;
        }
        return;
    }

    if (boss_.state == BossState::Dying) {
        boss_.deathTimer -= dt;
        boss_.effectTimer -= dt;
        if (boss_.effectTimer <= 0) {
            boss_.effectTimer = 0.16f;
            const float ox = (random01() - 0.5f) * 52.0f;
            const float oy = (random01() - 0.5f) * 30.0f;
            addExplosion(boss_.x + ox, boss_.y + oy, 16.0f + random01() * 16.0f, 0xFD20);
            if ((rand() & 1) == 0) {
                audio_.play(Audio::Sfx::Explosion);
            }
        }
        if (boss_.deathTimer <= 0) {
            boss_.state = BossState::Inactive;
            score_ += 2000 + sector_ * 750;
            runStagesCleared_++;
            flow_ = Flow::SectorClear;
            sectorClearTimer_ = 2.8f;
            setBanner("STAGE CLEAR", 2.2f, 0x07FF);
            audio_.setMusic(Audio::Music::Clear);
            audio_.play(Audio::Sfx::SectorClear);
        }
        return;
    }

    // Fighting.
    const int previousPhase = bossPhaseSeen_;
    boss_.phase = boss_.hp > (boss_.maxHp * 2) / 3 ? 0 : (boss_.hp > boss_.maxHp / 3 ? 1 : 2);
    if (previousPhase >= 0 && boss_.phase > previousPhase) {
        triggerFlash(0xF81F, 0.12f);
        triggerShake(2.0f, 0.2f);
        triggerHitStop(0.04f);
        char phaseText[24];
        if (boss_.phase == 2 && boss_.pattern == BossPattern::SableWarden) {
            setBanner("CORE RUPTURE", 1.8f, 0xF81F, BannerStyle::Hud);
        } else if (boss_.phase == 2 && boss_.pattern == BossPattern::PrismLattice) {
            setBanner("LATTICE COLLAPSE", 1.8f, 0xF81F, BannerStyle::Hud);
        } else if (boss_.phase == 2 && boss_.pattern == BossPattern::BroodCarrier) {
            setBanner("BROOD RELEASE", 1.8f, 0xF81F, BannerStyle::Hud);
        } else if (boss_.phase == 2 && boss_.pattern == BossPattern::TempestNode) {
            setBanner("ARC SURGE", 1.8f, 0xF81F, BannerStyle::Hud);
        } else if (boss_.phase == 2 && boss_.pattern == BossPattern::NullSovereign) {
            setBanner("NULL COLLAPSE", 1.8f, 0xF81F, BannerStyle::Hud);
        } else {
            std::snprintf(phaseText, sizeof(phaseText), "PHASE %d", boss_.phase + 1);
            setBanner(phaseText, 1.2f, 0xF81F, BannerStyle::Hud);
        }
        // Give the player a breath to read the transition.
        boss_.attackTimer = std::max(boss_.attackTimer, 0.9f);
        audio_.play(Audio::Sfx::Warning);
    }
    bossPhaseSeen_ = boss_.phase;
    boss_.movePhase += dt * (0.36f + boss_.phase * 0.07f);
    boss_.y = height_ * 0.5f + triangle(boss_.movePhase) * (height_ * 0.28f);
    boss_.x = boss_.targetX + triangle(boss_.movePhase * 0.7f) * 8.0f;

    const bool laserGates = boss_.pattern == BossPattern::PrismLattice;
    if (boss_.beamState == 1) {
        boss_.beamTimer -= dt;
        if (!laserGates && boss_.beamCount > 0) {
            boss_.beamYs[0] = boss_.y;
        } else if (laserGates && boss_.phase >= 2) {
            boss_.beamSweepPhase += dt;
            for (int i = 0; i < boss_.beamCount; i++) {
                boss_.beamYs[i] = clampf(
                    boss_.beamBaseYs[i] + sinApprox(boss_.beamSweepPhase * 0.55f + i * 0.18f) * 12.0f,
                    PLAY_TOP + 8.0f,
                    height_ - PLAY_BOTTOM_MARGIN - 8.0f
                );
            }
        }
        if (boss_.beamTimer <= 0) {
            boss_.beamState = 2;
            boss_.beamTimer = laserGates ? 0.95f : 0.75f;
            for (int i = 0; i < boss_.beamCount; i++) {
                boss_.beamHits[i] = false;
            }
        }
    } else if (boss_.beamState == 2) {
        boss_.beamTimer -= dt;
        if (!laserGates && boss_.beamCount > 0) {
            boss_.beamYs[0] = boss_.y;
        } else if (laserGates && boss_.phase >= 2) {
            boss_.beamSweepPhase += dt;
            for (int i = 0; i < boss_.beamCount; i++) {
                boss_.beamYs[i] = clampf(
                    boss_.beamBaseYs[i] + sinApprox(boss_.beamSweepPhase * 0.55f + i * 0.18f) * 12.0f,
                    PLAY_TOP + 8.0f,
                    height_ - PLAY_BOTTOM_MARGIN - 8.0f
                );
            }
        }
        for (int i = 0; i < boss_.beamCount; i++) {
            if (!boss_.beamHits[i] && invulnerable_ <= 0 &&
                absf(playerY_ - boss_.beamYs[i]) < 7.0f * shipHitboxScale_ &&
                playerX_ < boss_.x - 40) {
                boss_.beamHits[i] = true;
                hitPlayer();
                if (screen_ != Screen::Playing) {
                    return;
                }
            }
        }
        if (boss_.beamTimer <= 0) {
            boss_.beamState = 0;
            if (laserGates && boss_.phase >= 2) {
                // The gaps close with a radial burst before the next gate sequence.
                spawnRing(boss_.x - 19, boss_.y, 14, 95.0f);
                boss_.attackTimer = 1.2f;
            }
        }
    }

    if (invulnerable_ <= 0 &&
        overlaps(
            playerX_ - playerCollisionW() * 0.5f,
            playerY_ - playerCollisionH() * 0.5f,
            playerCollisionW(),
            playerCollisionH(),
            boss_.x - 42, boss_.y - 26, 84, 52)) {
        hitPlayer();
        if (screen_ != Screen::Playing) {
            return;
        }
    }

    // Player bullets vs the boss body.
    for (auto& bullet : bullets_) {
        if (!bullet.active) continue;
        const float bw = bullet.kind == BulletKind::Side ? 4.0f : 10.0f;
        const float bh = bullet.kind == BulletKind::Side ? 10.0f : 4.0f;
        if (overlaps(bullet.x - bw * 0.5f, bullet.y - bh * 0.5f, bw, bh, boss_.x - 42, boss_.y - 26, 84, 52)) {
            boss_.hp -= bullet.damage;
            boss_.flash = 0.06f;
            triggerShake(1.2f, 0.06f);
            addParticle(bullet.x, bullet.y, (random01() - 0.5f) * 90, (random01() - 0.5f) * 90, 0.2f, 0xFFFF);
            if (bullet.pierce > 0) {
                bullet.pierce--;
                if (bullet.pierce == 0) {
                    bullet.active = false;
                }
            } else {
                bullet.active = false;
            }
            if (boss_.hp <= 0) {
                startBossDying();
                return;
            }
            if ((rand() & 3) == 0) {
                audio_.play(Audio::Sfx::EnemyHit);
            }
        }
    }

    if (boss_.pattern == BossPattern::BroodCarrier) {
        boss_.missileTimer -= dt * difficultyBossRate();
        if (boss_.missileTimer <= 0) {
            boss_.missileTimer = std::max(1.6f, 3.0f - boss_.phase * 0.5f);
            spawnEnemy(EnemyType::Darter, boss_.x - 24.0f, boss_.y - 30.0f, boss_.y - 30.0f);
            if (boss_.phase >= 1) {
                spawnEnemy(EnemyType::Darter, boss_.x - 24.0f, boss_.y + 30.0f, boss_.y + 30.0f);
            }
        }
    } else if (boss_.pattern == BossPattern::SableWarden) {
        boss_.minionTimer -= dt * difficultyBossRate();
        if (boss_.minionTimer <= 0 && boss_.phase >= 1) {
            boss_.minionTimer = boss_.phase >= 2 ? 4.2f : 6.0f;
            const float offset = 34.0f;
            spawnEnemy(EnemyType::Drone, width_ + 24.0f, boss_.y - offset, boss_.y - offset);
            spawnEnemy(EnemyType::Drone, width_ + 38.0f, boss_.y + offset, boss_.y + offset);
            if (boss_.phase >= 2) {
                spawnEnemy(EnemyType::Drone, width_ + 30.0f, boss_.y, boss_.y);
            }
        }
    } else if (laserGates && boss_.phase >= 2) {
        boss_.minionTimer -= dt * difficultyBossRate();
        if (boss_.minionTimer <= 0) {
            boss_.minionTimer = 4.8f;
            spawnEnemy(EnemyType::Darter, boss_.x - 30.0f, boss_.y - 34.0f, boss_.y - 34.0f);
            spawnEnemy(EnemyType::Darter, boss_.x - 30.0f, boss_.y + 34.0f, boss_.y + 34.0f);
        }
    } else if (boss_.pattern == BossPattern::TempestNode && boss_.phase >= 1) {
        boss_.minionTimer -= dt * difficultyBossRate();
        if (boss_.minionTimer <= 0) {
            boss_.minionTimer = 5.2f;
            spawnEnemy(EnemyType::Drone, width_ + 24.0f, boss_.y - 40.0f, boss_.y - 40.0f);
            spawnEnemy(EnemyType::Drone, width_ + 38.0f, boss_.y + 40.0f, boss_.y + 40.0f);
        }
    } else if (boss_.pattern == BossPattern::NullSovereign && boss_.phase >= 1) {
        boss_.minionTimer -= dt * difficultyBossRate();
        if (boss_.minionTimer <= 0) {
            boss_.minionTimer = boss_.phase >= 2 ? 4.0f : 5.6f;
            spawnEnemy(EnemyType::Darter, boss_.x - 30.0f, boss_.y - 36.0f, boss_.y - 36.0f);
            spawnEnemy(EnemyType::Darter, boss_.x - 30.0f, boss_.y + 36.0f, boss_.y + 36.0f);
            if (boss_.phase >= 2) {
                spawnEnemy(EnemyType::Drone, width_ + 24.0f, boss_.y, boss_.y);
            }
        }
    }

    boss_.attackTimer -= dt * difficultyBossRate();
    if (boss_.attackTimer > 0) {
        return;
    }

    const float cannonX = boss_.x - 42.0f;
    if (boss_.pattern == BossPattern::PrismLattice) {
        if (boss_.beamState == 0) {
            boss_.beamState = 1;
            boss_.beamTimer = boss_.phase >= 2 ? 1.05f : 0.85f;
            boss_.beamCount = boss_.phase >= 2 ? 4 : 3;
            static const float offsets[4] = { -66.0f, -22.0f, 22.0f, 66.0f };
            boss_.beamSweepPhase = 0;
            for (int i = 0; i < boss_.beamCount; i++) {
                boss_.beamBaseYs[i] = clampf(
                    boss_.y + offsets[i],
                    PLAY_TOP + 8.0f,
                    height_ - PLAY_BOTTOM_MARGIN - 8.0f
                );
                boss_.beamYs[i] = boss_.beamBaseYs[i];
                boss_.beamHits[i] = false;
            }
            boss_.attackTimer = std::max(1.7f, 2.3f - boss_.phase * 0.2f);
        } else {
            spawnAimed(cannonX, boss_.y - 12, 150.0f, 0, true);
            spawnAimed(cannonX, boss_.y + 12, 150.0f, 0, true);
            boss_.attackTimer = 0.7f;
        }
        return;
    }
    if (boss_.pattern == BossPattern::BroodCarrier) {
        spawnAimed(cannonX, boss_.y - 18, 110.0f, 0, true);
        spawnAimed(cannonX, boss_.y + 18, 110.0f, 0, true);
        if (boss_.phase >= 1) {
            spawnRing(boss_.x - 19, boss_.y, 10 + boss_.phase * 2, 70.0f);
        }
        boss_.attackTimer = std::max(1.0f, 1.8f - boss_.phase * 0.2f - sector_ * 0.02f);
        return;
    }
    if (boss_.pattern == BossPattern::TempestNode) {
        boss_.burst++;
        if (boss_.phase >= 2 && boss_.beamState == 0 && (boss_.burst % 4) == 0) {
            // Charged storm beam, mixed with the radial/aimed cadence.
            boss_.beamState = 1;
            boss_.beamTimer = 0.9f;
            boss_.beamCount = 1;
            boss_.beamYs[0] = boss_.y;
            boss_.attackTimer = 2.0f;
        } else if ((boss_.burst & 1) == 0) {
            spawnRing(boss_.x - 19, boss_.y, 12 + boss_.phase * 2, 88.0f);
            spawnAimed(cannonX, boss_.y, 150.0f, 0.35f, true);
            boss_.attackTimer = std::max(0.95f, 1.6f - boss_.phase * 0.18f);
        } else {
            for (int i = -2; i <= 2; i++) {
                spawnEnemyBullet(cannonX, boss_.y, -150.0f, i * 38.0f, true);
            }
            boss_.attackTimer = 1.05f;
        }
        return;
    }

    if (boss_.pattern == BossPattern::NullSovereign) {
        boss_.burst++;
        if (boss_.phase >= 2 && boss_.beamState == 0 && (boss_.burst % 5) == 0) {
            boss_.beamState = 1;
            boss_.beamTimer = 0.9f;
            boss_.beamCount = 1;
            boss_.beamYs[0] = boss_.y;
            boss_.attackTimer = 2.0f;
        } else if ((boss_.burst % 3) == 0) {
            spawnRing(boss_.x - 19, boss_.y, std::min(16, 14 + boss_.phase * 3), 92.0f);
            spawnAimed(cannonX, boss_.y, 160.0f, 0.4f, true);
            boss_.attackTimer = std::max(1.0f, 1.45f - boss_.phase * 0.12f);
        } else if ((boss_.burst % 3) == 1) {
            for (int i = -3; i <= 3; i++) {
                spawnEnemyBullet(cannonX, boss_.y, -155.0f, i * 30.0f, true);
            }
            boss_.attackTimer = 1.0f;
        } else {
            spawnAimed(cannonX, boss_.y - 16.0f, 160.0f, 0, true);
            spawnAimed(cannonX, boss_.y + 16.0f, 160.0f, 0, true);
            boss_.attackTimer = 0.85f;
        }
        return;
    }

    if (boss_.phase == 0) {
        spawnAimed(cannonX, boss_.y - 10, 145.0f, 0, true);
        spawnAimed(cannonX, boss_.y + 10, 145.0f, 0, true);
        boss_.attackTimer = std::max(0.85f, 1.5f - sector_ * 0.03f);
    } else if (boss_.phase == 1) {
        boss_.burst++;
        if ((boss_.burst & 1) == 0) {
            spawnRing(boss_.x - 19, boss_.y, 12, 88.0f);
        } else {
            spawnAimed(cannonX, boss_.y, 155.0f, 0.5f, true);
            spawnAimed(cannonX, boss_.y - 12, 150.0f, 0, true);
            spawnAimed(cannonX, boss_.y + 12, 150.0f, 0, true);
        }
        boss_.attackTimer = 1.15f;
    } else {
        boss_.burst++;
        const int mode = boss_.burst % 3;
        if (mode == 0 && boss_.beamState == 0) {
            boss_.beamState = 1;
            boss_.beamTimer = 0.95f;
            boss_.beamYs[0] = boss_.y;
            boss_.attackTimer = 2.1f;
        } else if (mode == 1) {
            // Core breach: a rotating ring punctuated by an aimed bolt.
            spawnRing(boss_.x - 19, boss_.y, 14, 100.0f);
            spawnAimed(cannonX, boss_.y, 150.0f, 0, true);
            boss_.attackTimer = 1.25f;
        } else {
            for (int i = -2; i <= 2; i++) {
                spawnEnemyBullet(cannonX, boss_.y, -150.0f, i * 42.0f, true);
            }
            boss_.attackTimer = 1.0f;
        }
    }
}

// ---------------------------------------------------------------------------
// drawBoss
// ---------------------------------------------------------------------------

void Game::drawBoss(gfx::Surface& surface) const {
    if (boss_.state == BossState::Inactive) {
        return;
    }

    const int bx = static_cast<int>(boss_.x) + shakeX_;
    const int by = static_cast<int>(boss_.y) + shakeY_;
    const int beamEnd = bx - 42;
    const bool laserGates = boss_.pattern == BossPattern::PrismLattice;
    const uint16_t beamColor = laserGates ? 0xF81F : 0x07FF;
    const uint16_t beamGlow = laserGates ? 0x8010 : 0x0318;

    if (boss_.beamState == 1) {
        // Dashed warning lines for every gate.
        for (int i = 0; i < boss_.beamCount; i++) {
            const int beamY = static_cast<int>(boss_.beamYs[i]) + shakeY_;
            for (int x = 0; x < beamEnd; x += 10) {
                if (((x / 10) + static_cast<int>(time_ * 12.0f)) & 1) {
                    surface.hline(x + shakeX_, beamY, 6, beamColor);
                }
            }
        }
    } else if (boss_.beamState == 2 && beamEnd > 0) {
        for (int i = 0; i < boss_.beamCount; i++) {
            const int y = static_cast<int>(boss_.beamYs[i]) + shakeY_;
            surface.fillRect(shakeX_, y - 4, beamEnd, 9, beamGlow);
            surface.fillRect(shakeX_, y - 2, beamEnd, 5, beamColor);
            surface.fillRect(shakeX_, y - 1, beamEnd, 3, 0xFFFF);
        }
    }

    SpriteId bossSprite = SpriteId::Boss;
    if (laserGates) {
        bossSprite = SpriteId::BossLaser;
    } else if (boss_.pattern == BossPattern::BroodCarrier) {
        bossSprite = SpriteId::BossMissile;
    } else if (boss_.pattern == BossPattern::TempestNode) {
        bossSprite = SpriteId::BossStorm;
    } else if (boss_.pattern == BossPattern::NullSovereign) {
        bossSprite = SpriteId::BossNull;
    }
    sprites_.draw(surface, bossSprite, bx, by);

    const uint16_t coreColor = laserGates
        ? 0xF81F
        : (boss_.pattern == BossPattern::BroodCarrier
            ? 0xFD20
            : (boss_.pattern == BossPattern::SableWarden && boss_.phase == 2 ? 0xF81F : 0x07FF));
    const int coreRadius = 7 + boss_.phase * 2;
    surface.drawCircle(bx - 19, by, coreRadius, boss_.flash > 0 ? 0xFFFF : coreColor);
    surface.fillCircle(bx - 19, by, 3, 0xFFFF);
    if (boss_.pattern == BossPattern::SableWarden && boss_.phase == 2) {
        const int pulse = static_cast<int>(triangle(time_ * 3.0f) * 2.0f);
        surface.drawCircle(bx - 19, by, coreRadius + 3 + pulse, 0xF81F);
    }
    if (boss_.pattern == BossPattern::TempestNode) {
        const int cx = bx - 19;
        const int cy = by;
        const int pulse = static_cast<int>(triangle(time_ * 4.0f) * 2.0f);
        surface.drawCircle(cx, cy, coreRadius + 4 + pulse, 0x07FF);
        for (int i = 0; i < 4; i++) {
            const int a = static_cast<int>(time_ * 30.0f + i * 4) & 15;
            const int b = (a + 5) & 15;
            const int x1 = cx + static_cast<int>(DIRECTIONS[a][0] * 18.0f);
            const int y1 = cy + static_cast<int>(DIRECTIONS[a][1] * 18.0f);
            const int x2 = cx + static_cast<int>(DIRECTIONS[b][0] * 10.0f);
            const int y2 = cy + static_cast<int>(DIRECTIONS[b][1] * 10.0f);
            surface.line(x1, y1, x2, y2, 0xFFFF);
        }
    }
    if (boss_.pattern == BossPattern::NullSovereign) {
        const int cx = bx - 19;
        const int cy = by;
        const int pulse = static_cast<int>(triangle(time_ * 3.0f) * 2.0f);
        surface.drawCircle(cx, cy, coreRadius + 5 + pulse, 0xFFFF);
        surface.drawCircle(cx, cy, coreRadius + 9 + pulse, 0xF81F);
    }

    if (boss_.state == BossState::Dying) {
        surface.drawCircle(bx, by, 30 + static_cast<int>(time_ * 20.0f) % 10, 0xFFFF);
    }
}
