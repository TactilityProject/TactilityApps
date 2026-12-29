#include "Game.h"
#include "GameUtil.h"

#include <cmath>

// ---------------------------------------------------------------------------
// updatePlaying
// ---------------------------------------------------------------------------

void Game::updatePlaying(float dt, const GameInput& input) {
    runTime_ += dt;
    if (input.touchActive || input.tap) {
        touchControls_ = true;
        if (!touchHintShown_) {
            touchHintShown_ = true;
            touchHintTimer_ = 3.0f;
        }
    } else if (input.pause || input.navUp || input.navDown || input.navLeft || input.navRight) {
        touchControls_ = false;
    }

    updateStars(dt);
    updateParticles(dt);
    updateExplosions(dt);
    if (bombFlash_ > 0) bombFlash_ -= dt;
    if (bannerTimer_ > 0) bannerTimer_ -= dt;
    if (stealthTimer_ > 0) stealthTimer_ -= dt;

    // A death pauses the playfield for a short GET READY, then replays the current beat.
    if (respawnTimer_ > 0) {
        respawnTimer_ -= dt;
        if (respawnTimer_ <= 0) {
            respawnTimer_ = 0;
            if (respawnRestartBeat_) {
                wave_ = {};
                startBeat();
            }
            invulnerable_ = 2.2f;
            bannerTimer_ = 0;
        }
        return;
    }

    if (flow_ == Flow::Tunnel ||
        (flow_ == Flow::Hazard && hazardType_ == HazardType::TrenchRun)) {
        updateTunnelGeometry(dt);
    }

    updatePlayer(dt, input);
    if (screen_ != Screen::Playing) return;

    // The loadout bar owns the bottom strip. Check it before the bomb button so the top edge of the
    // STEALTH slot can never be mistaken for the bomb key.
    const int barY = height_ - 22;
    if (input.tap && input.tapY >= barY) {
        const int slotW = (width_ - 8) / LOADOUT_SLOTS;
        const int totalW = slotW * LOADOUT_SLOTS;
        const int startX = (width_ - totalW) / 2;
        const int tapX = static_cast<int>(input.tapX);
        if (tapX >= startX && tapX < startX + totalW) {
            const int slot = (tapX - startX) / slotW;
            if (slot >= 0 && slot < LOADOUT_SLOTS) {
                spendToken(slot);
                return;
            }
        }
    }

    const Rect bombButton { width_ - 70, height_ - 46, 62, 22 };
    if (input.tap && bombButton.contains(input.tapX, input.tapY)) {
        activateBomb();
        return;
    }

    // Enter / Space / joystick button spends the token on the highlighted slot.
    if (input.confirm && tokenCount_ > 0) {
        spendToken(loadoutCursor_);
        return;
    }

    if (input.bomb) {
        activateBomb();
    }

    updateBullets(dt);
    updateEnemies(dt);
    if (screen_ != Screen::Playing || respawnTimer_ > 0) return;
    updatePowerUps(dt);

    switch (flow_) {
        case Flow::StageIntro:
            stageIntroTimer_ -= dt;
            if (stageIntroTimer_ <= 0) {
                flow_ = Flow::Waves;
                interWaveTimer_ = 0.2f;
            }
            break;
        case Flow::Waves:
            updateWave(dt);
            break;
        case Flow::Hazard:
            updateHazard(dt);
            break;
        case Flow::BossWarning:
            bossWarningTimer_ -= dt;
            if (bossWarningTimer_ <= 0) {
                beginBoss();
            }
            break;
        case Flow::Boss:
            updateBoss(dt);
            break;
        case Flow::SectorClear:
            sectorClearTimer_ -= dt;
            screenFade_ = clampf((0.45f - sectorClearTimer_) / 0.45f, 0.0f, 1.0f);
            if (sectorClearTimer_ <= 0) {
                beginTunnel();
            }
            break;
        case Flow::Tunnel:
            updateTunnel(dt);
            break;
    }
}

// ---------------------------------------------------------------------------
// updateStars
// ---------------------------------------------------------------------------

void Game::updateStars(float dt) {
    for (auto& star : stars_) {
        star.x -= star.speed * dt;
        if (star.x < 0) {
            star.x += width_;
            star.y = random01() * height_;
        }
    }
}

// ---------------------------------------------------------------------------
// updatePlayer
// ---------------------------------------------------------------------------

void Game::updatePlayer(float dt, const GameInput& input) {
    float speedScale = (1.0f + 0.2f * loadout_[static_cast<int>(LoadoutSlot::Speed)]) * shipSpeedScale_;
    if (tunnelScrapeSlow_ > 0) {
        speedScale *= 0.55f;
    }
    const bool stickActive = std::fabs(input.stickX) > 0.01f || std::fabs(input.stickY) > 0.01f;
    if (stickActive) {
        const float stickSpeed = 260.0f * speedScale;
        playerX_ += input.stickX * stickSpeed * dt;
        playerY_ += input.stickY * stickSpeed * dt;
    } else if (input.touchActive) {
        // Absolute drag with the ship offset to the right of the finger, so the finger doesn't
        // cover the sprite while steering. Speed upgrades tighten the follow slightly.
        float k = std::min(
            0.9f,
            dt * (30.0f + loadout_[static_cast<int>(LoadoutSlot::Speed)] * 8.0f) * shipSpeedScale_
        );
        if (tunnelScrapeSlow_ > 0) {
            k *= 0.5f;
        }
        const float targetX = clampf(input.touchX + TOUCH_SHIP_OFFSET_X, 18.0f, width_ * 0.55f);
        const float targetY = clampf(input.touchY, PLAY_TOP, height_ - PLAY_BOTTOM_MARGIN);
        playerX_ += (targetX - playerX_) * k;
        playerY_ += (targetY - playerY_) * k;
    } else {
        const float speed = 245.0f * speedScale;
        playerX_ += input.moveX * speed * dt;
        playerY_ += input.moveY * speed * dt;
    }

    if (flow_ == Flow::Hazard && hazardType_ == HazardType::IonStorm) {
        // Storm wind: a slow vertical push that the player has to work against.
        playerY_ += sinApprox(hazardWindPhase_ * 0.45f) * 26.0f * dt;
    }

    playerX_ = clampf(playerX_, 18.0f, width_ * 0.55f);
    playerY_ = clampf(playerY_, PLAY_TOP, height_ - PLAY_BOTTOM_MARGIN);

    if (flow_ == Flow::Tunnel ||
        (flow_ == Flow::Hazard && hazardType_ == HazardType::TrenchRun)) {
        const float margin = 9.0f;
        const float minY = tunnelTop_ + margin;
        const float maxY = tunnelBottom_ - margin;
        if (playerY_ < minY) {
            playerY_ = minY;
            scrapeTunnel();
        } else if (playerY_ > maxY) {
            playerY_ = maxY;
            scrapeTunnel();
        }
    }

    if (invulnerable_ > 0) {
        invulnerable_ -= dt;
    }
    if (shield_) {
        shieldTime_ -= dt;
        if (shieldTime_ <= 0) {
            shield_ = false;
            shieldTime_ = 0;
        }
    }

    auto spawnSpecial = [this](BulletKind kind, int damage, float vx, float vy, int pierce, bool homing) {
        Bullet* bullet = allocBullet();
        if (bullet == nullptr) {
            return;
        }
        *bullet = {};
        bullet->active = true;
        bullet->x = playerX_ + 16.0f;
        bullet->y = playerY_;
        bullet->vx = vx;
        bullet->vy = vy;
        bullet->damage = damage;
        bullet->kind = kind;
        bullet->pierce = pierce;
        bullet->homing = homing;
    };

    const int homing = loadout_[static_cast<int>(LoadoutSlot::Homing)];
    if (homing > 0) {
        homingTimer_ -= dt;
        if (homingTimer_ <= 0) {
            const int dir = rand() & 15;
            const float vx = DIRECTIONS[dir][0] * 220.0f + 60.0f;
            const float vy = DIRECTIONS[dir][1] * 220.0f;
            spawnSpecial(BulletKind::Homing, 2 + homing, vx, vy, 0, true);
            homingTimer_ = std::max(0.55f, 1.1f - homing * 0.15f);
        }
    }

    const int primary = activePrimary_;
    if (primary == static_cast<int>(LoadoutSlot::Laser)) {
        const int laser = loadout_[static_cast<int>(LoadoutSlot::Laser)];
        if (laser > 0) {
            laserSfxTimer_ -= dt;
            if (laserSfxTimer_ <= 0) {
                laserSfxTimer_ = 0.22f;
                audio_.play(Audio::Sfx::Laser);
            }
            laserDamageTimer_ -= dt;
            if (laserDamageTimer_ <= 0) {
                laserDamageTimer_ = 0.08f;
                const int damage = 2 + laser;
                const float halfWidth = 6.0f + laser;
                for (auto& enemy : enemies_) {
                    if (!enemy.active || !enemyTargetable(enemy)) continue;
                    if (enemy.x > playerX_ + 10.0f && absf(enemy.y - playerY_) < halfWidth) {
                        enemy.hp -= damage;
                        enemy.hitFlash = 0.06f;
                        addParticle(enemy.x, enemy.y, (random01() - 0.5f) * 60.0f, (random01() - 0.5f) * 60.0f, 0.18f, 0x07FF);
                        if (enemy.hp <= 0) {
                            destroyEnemy(enemy);
                        }
                    }
                }
                if (boss_.state == BossState::Fighting &&
                    boss_.x > playerX_ && absf(boss_.y - playerY_) < 30.0f + laser) {
                    boss_.hp -= damage;
                    boss_.flash = 0.05f;
                    if (boss_.hp <= 0) {
                        startBossDying();
                    }
                }
            }
        }
    } else {
        const bool plasmaPrimary = primary == static_cast<int>(LoadoutSlot::Plasma);
        laserSfxTimer_ = 0;
        const int tier = plasmaPrimary
            ? loadout_[static_cast<int>(LoadoutSlot::Plasma)]
            : loadout_[static_cast<int>(LoadoutSlot::Guns)];
        fireTimer_ -= dt;
        if (fireTimer_ <= 0) {
            spawnBullet();
            audio_.play(Audio::Sfx::Shoot);
            if (plasmaPrimary) {
                fireTimer_ = 0.25f;
            } else {
                fireTimer_ = 0.17f - tier * 0.018f;
                if (fireTimer_ < 0.065f) {
                    fireTimer_ = 0.065f;
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------
// spawnBullet
// ---------------------------------------------------------------------------

void Game::spawnBullet() {
    const float noseX = playerX_ + 16;
    if (activePrimary_ == static_cast<int>(LoadoutSlot::Laser)) {
        return;
    }

    if (activePrimary_ == static_cast<int>(LoadoutSlot::Plasma)) {
        const int plasma = loadout_[static_cast<int>(LoadoutSlot::Plasma)];
        constexpr int damage = 5;
        constexpr float speed = 360.0f;
        switch (plasma) {
            case 2:
                spawnBulletAt(noseX, playerY_ - 6, speed, 0, BulletKind::Plasma, damage);
                spawnBulletAt(noseX, playerY_ + 6, speed, 0, BulletKind::Plasma, damage);
                break;
            case 3:
                spawnBulletAt(noseX, playerY_ - 8, speed, 0, BulletKind::Plasma, damage);
                spawnBulletAt(noseX, playerY_, speed, 0, BulletKind::Plasma, damage);
                spawnBulletAt(noseX, playerY_ + 8, speed, 0, BulletKind::Plasma, damage);
                break;
            default:
                spawnBulletAt(noseX, playerY_, speed, 0, BulletKind::Plasma, damage);
                break;
        }
    } else {
        const int guns = loadout_[static_cast<int>(LoadoutSlot::Guns)];
        switch (guns) {
            case 0:
                spawnBulletAt(noseX, playerY_, 480, 0);
                break;
            case 1:
                spawnBulletAt(noseX, playerY_ - 4, 480, 0);
                spawnBulletAt(noseX, playerY_ + 4, 480, 0);
                break;
            case 2:
                spawnBulletAt(noseX, playerY_, 490, 0);
                spawnBulletAt(noseX - 2, playerY_ - 5, 470, -55);
                spawnBulletAt(noseX - 2, playerY_ + 5, 470, 55);
                break;
            default:
                spawnBulletAt(noseX, playerY_ - 4, 500, 0);
                spawnBulletAt(noseX, playerY_ + 4, 500, 0);
                spawnBulletAt(noseX - 2, playerY_ - 7, 470, -80);
                spawnBulletAt(noseX - 2, playerY_ + 7, 470, 80);
                break;
        }
    }

    // Side is a support slot, not a primary: it fires alongside Guns or Plasma but is switched off
    // while the Laser owns the forward line.
    const int side = loadout_[static_cast<int>(LoadoutSlot::Side)];
    if (side > 0 && activePrimary_ != static_cast<int>(LoadoutSlot::Laser)) {
        const float speed = 220.0f + side * 35.0f;
        const int damage = 1 + (side >= 3 ? 1 : 0);
        spawnBulletAt(playerX_ - 2, playerY_ - 10, 0, -speed, BulletKind::Side, damage);
        spawnBulletAt(playerX_ - 2, playerY_ + 10, 0, speed, BulletKind::Side, damage);
    }
}

// ---------------------------------------------------------------------------
// spawnBulletAt
// ---------------------------------------------------------------------------

Game::Bullet* Game::allocBullet() {
    for (auto& bullet : bullets_) {
        if (!bullet.active) {
            return &bullet;
        }
    }
    return nullptr;
}

void Game::spawnBulletAt(float x, float y, float vx, float vy, BulletKind kind, int damage, int pierce) {
    Bullet* bullet = allocBullet();
    if (bullet == nullptr) {
        return;
    }
    *bullet = {};
    bullet->active = true;
    bullet->x = x;
    bullet->y = y;
    bullet->vx = vx;
    bullet->vy = vy;
    bullet->damage = damage;
    bullet->kind = kind;
    bullet->pierce = pierce;
}

// ---------------------------------------------------------------------------
// spawnEnemyBullet
// ---------------------------------------------------------------------------

void Game::spawnEnemyBullet(float x, float y, float vx, float vy, bool bossShot) {
    for (auto& bullet : enemyBullets_) {
        if (bullet.active) continue;
        bullet.active = true;
        bullet.x = x;
        bullet.y = y;
        bullet.vx = vx;
        bullet.vy = vy;
        bullet.damage = 1;
        bullet.bossShot = bossShot;
        return;
    }
}

// ---------------------------------------------------------------------------
// spawnAimed
// ---------------------------------------------------------------------------

void Game::spawnAimed(float x, float y, float speed, float spread, bool bossShot) {
    const float dx = playerX_ - x;
    const float dy = playerY_ - y;
    const float length = std::max(1.0f, absf(dx) + absf(dy));
    const float vx = dx / length * speed;
    const float vy = dy / length * speed;

    if (spread <= 0.01f) {
        spawnEnemyBullet(x, y, vx, vy, bossShot);
        return;
    }
    spawnEnemyBullet(x, y, vx, vy - spread * speed, bossShot);
    spawnEnemyBullet(x, y, vx, vy, bossShot);
    spawnEnemyBullet(x, y, vx, vy + spread * speed, bossShot);
}

// ---------------------------------------------------------------------------
// spawnRing
// ---------------------------------------------------------------------------

void Game::spawnRing(float x, float y, int count, float speed) {
    if (count <= 0) return;
    for (int i = 0; i < count; i++) {
        const int index = (i * 16) / count;
        spawnEnemyBullet(x, y, DIRECTIONS[index][0] * speed, DIRECTIONS[index][1] * speed, true);
    }
}

// ---------------------------------------------------------------------------
// updateBullets
// ---------------------------------------------------------------------------

void Game::updateBullets(float dt) {
    for (auto& bullet : bullets_) {
        if (!bullet.active) continue;

        if (bullet.homing) {
            float targetX = 0;
            float targetY = 0;
            bool found = false;
            if (boss_.state == BossState::Fighting) {
                targetX = boss_.x;
                targetY = boss_.y;
                found = true;
            } else {
                float best = 1e9f;
                for (const auto& enemy : enemies_) {
                    if (!enemy.active) continue;
                    const float distance = absf(enemy.x - bullet.x) + absf(enemy.y - bullet.y);
                    if (distance < best) {
                        best = distance;
                        targetX = enemy.x;
                        targetY = enemy.y;
                        found = true;
                    }
                }
            }
            if (found) {
                const float dx = targetX - bullet.x;
                const float dy = targetY - bullet.y;
                const float length = std::max(1.0f, absf(dx) + absf(dy));
                const float desiredVx = dx / length * 280.0f;
                const float desiredVy = dy / length * 280.0f;
                const float blend = std::min(1.0f, dt * 5.0f);
                bullet.vx += (desiredVx - bullet.vx) * blend;
                bullet.vy += (desiredVy - bullet.vy) * blend;
            }
        }

        bullet.x += bullet.vx * dt;
        bullet.y += bullet.vy * dt;
        if (bullet.kind == BulletKind::Homing && (rand() & 3) == 0) {
            addParticle(bullet.x - bullet.vx * 0.02f, bullet.y - bullet.vy * 0.02f,
                        0, 0, 0.22f, 0xFD20);
        } else if (bullet.kind == BulletKind::Plasma && (rand() & 7) == 0) {
            addParticle(bullet.x - 4, bullet.y, 0, 0, 0.2f, 0x07E0);
        }
        if (bullet.x > width_ + 12 || bullet.x < -12 ||
            bullet.y < -12 || bullet.y > height_ + 12) {
            bullet.active = false;
        }
    }

    for (auto& bullet : enemyBullets_) {
        if (!bullet.active) continue;
        bullet.x += bullet.vx * dt;
        bullet.y += bullet.vy * dt;
        if (bullet.x < -14 || bullet.x > width_ + 14 || bullet.y < -14 || bullet.y > height_ + 14) {
            bullet.active = false;
        }
    }
}

// ---------------------------------------------------------------------------
// updateEnemies
// ---------------------------------------------------------------------------

void Game::updateEnemies(float dt) {
    for (auto& enemy : enemies_) {
        if (!enemy.active) continue;
        enemy.age += dt;
        enemy.phase += dt * enemy.phaseSpeed;

        if (enemy.motion == EnemyMotion::Default) {
            enemy.x += enemy.vx * dt;
            switch (enemy.type) {
                case EnemyType::Drone:
                    enemy.y = enemy.baseY + triangle(enemy.phase) * 12.0f;
                    break;
                case EnemyType::Darter:
                    enemy.y = enemy.baseY + triangle(enemy.phase) * 26.0f;
                    break;
                case EnemyType::Fighter:
                    enemy.y = enemy.baseY + triangle(enemy.phase) * 18.0f;
                    break;
                case EnemyType::Gunner:
                    if (enemy.x <= enemy.settleX) {
                        enemy.x = enemy.settleX;
                        enemy.vx = 0;
                    }
                    enemy.y = enemy.baseY + triangle(enemy.phase) * 30.0f;
                    break;
                case EnemyType::Asteroid:
                    enemy.y = enemy.baseY + triangle(enemy.phase) * 5.0f;
                    break;
            }
        } else if (enemy.motion == EnemyMotion::Snake) {
            enemy.x += enemy.vx * dt;
            enemy.y = enemy.baseY + sinApprox(enemy.phase + enemy.groupPhase) * 18.0f;
        } else if (enemy.motion == EnemyMotion::Dive) {
            enemy.x += enemy.vx * dt;
            enemy.y += enemy.vy * dt;
        } else {
            enemy.anchorX += enemy.vx * dt;
            const float angle = enemy.age * enemy.angularSpeed + enemy.groupPhase;
            if (enemy.motion == EnemyMotion::Spiral) {
                const float radius = enemy.radius + enemy.age * enemy.radiusSpeed;
                enemy.x = enemy.anchorX + cosApprox(angle) * radius;
                enemy.y = enemy.anchorY + sinApprox(angle) * radius;
            } else if (enemy.motion == EnemyMotion::Orbit) {
                enemy.x = enemy.anchorX + cosApprox(angle) * enemy.radius;
                enemy.y = enemy.anchorY + sinApprox(angle) * enemy.radius;
            } else if (enemy.motion == EnemyMotion::FigureEight) {
                enemy.x = enemy.anchorX + sinApprox(angle) * enemy.radius;
                enemy.y = enemy.anchorY + sinApprox(angle * 2.0f) * enemy.radius * 0.55f;
            }
        }
        if (!(enemy.hazard && enemy.motion == EnemyMotion::Dive)) {
            enemy.y = clampf(enemy.y, PLAY_TOP, height_ - PLAY_BOTTOM_MARGIN);
        }

        if (enemy.hitFlash > 0) {
            enemy.hitFlash -= dt;
        }

        if (enemy.type == EnemyType::Fighter || enemy.type == EnemyType::Gunner) {
            enemy.fireTimer -= dt;
            if (enemy.fireTimer <= 0 && enemy.x > 0 && enemy.x < width_ - 20) {
                const float speed = 135.0f + sector_ * 6.0f;
                if (enemy.type == EnemyType::Fighter) {
                    spawnAimed(enemy.x - 10, enemy.y, speed, 0);
                    enemy.fireTimer = std::max(0.75f, 1.8f - sector_ * 0.06f) * difficultyFireScale();
                } else {
                    spawnAimed(enemy.x - 12, enemy.y, speed, 0.55f);
                    enemy.fireTimer = std::max(1.0f, 2.2f - sector_ * 0.06f) * difficultyFireScale();
                }
            }
        }

        if (enemy.x < -40 || enemy.y < -50 || enemy.y > height_ + 50) {
            if (!enemy.hazard && flow_ == Flow::Waves) {
                waveEscaped_ = true;
            }
            enemy.active = false;
        }
    }

    // Player bullets vs enemies.
    for (auto& bullet : bullets_) {
        if (!bullet.active) continue;
        for (auto& enemy : enemies_) {
            if (!enemy.active) continue;
            // No edge kills: an enemy is bullet-immune until it has actually entered the playfield.
            // Bullets pass through instead of being consumed, so the player does not lose damage.
            if (!enemyTargetable(enemy)) {
                continue;
            }
            float w = 0;
            float h = 0;
            enemyHitbox(enemy, w, h);
            const float bw = bullet.kind == BulletKind::Side ? 4.0f : 10.0f;
            const float bh = bullet.kind == BulletKind::Side ? 10.0f : 4.0f;
            if (overlaps(bullet.x - bw * 0.5f, bullet.y - bh * 0.5f, bw, bh, enemy.x - w * 0.5f, enemy.y - h * 0.5f, w, h)) {
                enemy.hp -= bullet.damage;
                enemy.hitFlash = 0.08f;
                addParticle(bullet.x, bullet.y, (random01() - 0.5f) * 70, (random01() - 0.5f) * 70, 0.18f, 0xFFFF);
                if (enemy.hp <= 0) {
                    destroyEnemy(enemy);
                } else if ((rand() & 3) == 0) {
                    audio_.play(Audio::Sfx::EnemyHit);
                }
                if (bullet.pierce > 0) {
                    bullet.pierce--;
                    if (bullet.pierce == 0) {
                        bullet.active = false;
                        break;
                    }
                } else {
                    bullet.active = false;
                    break;
                }
            }
        }
    }

    if (invulnerable_ > 0) {
        return;
    }

    // Enemy bullets vs the player.
    const float playerW = playerCollisionW();
    const float playerH = playerCollisionH();
    for (auto& bullet : enemyBullets_) {
        if (!bullet.active) continue;
        if (overlaps(
                bullet.x - 3, bullet.y - 3, 6, 6,
                playerX_ - playerW * 0.5f, playerY_ - playerH * 0.5f, playerW, playerH)) {
            bullet.active = false;
            hitPlayer();
            return;
        }
    }

    // Ramming.
    for (auto& enemy : enemies_) {
        if (!enemy.active) continue;
        float w = 0;
        float h = 0;
        enemyHitbox(enemy, w, h);
        if (overlaps(
                enemy.x - w * 0.5f, enemy.y - h * 0.5f, w, h,
                playerX_ - playerW * 0.5f, playerY_ - playerH * 0.5f, playerW, playerH)) {
            destroyEnemy(enemy);
            hitPlayer();
            return;
        }
    }
}

// ---------------------------------------------------------------------------
// enemyHitbox
// ---------------------------------------------------------------------------

void Game::enemyHitbox(const Enemy& enemy, float& w, float& h) {
    switch (enemy.type) {
        case EnemyType::Drone: w = 17; h = 13; break;
        case EnemyType::Darter: w = 17; h = 10; break;
        case EnemyType::Fighter: w = 23; h = 17; break;
        case EnemyType::Gunner: w = 27; h = 19; break;
        case EnemyType::Asteroid: w = 22; h = 20; break;
        default: w = 17; h = 13; break;
    }
}

bool Game::enemyTargetable(const Enemy& enemy) const {
    if (enemy.age < ENEMY_SPAWN_GRACE) {
        return false;
    }
    float w = 0;
    float h = 0;
    enemyHitbox(enemy, w, h);
    // While the centre is outside the playfield, require a real slice of the hitbox to be visible
    // before it can be shot. Once the centre is inside, normal collisions apply even if the sprite
    // is clipped by the HUD/loadout margins.
    if (enemy.x > width_) {
        return enemy.x - w * 0.5f <= width_ - ENEMY_EDGE_MARGIN;
    }
    if (enemy.x < 0.0f) {
        return enemy.x + w * 0.5f >= ENEMY_EDGE_MARGIN;
    }
    if (enemy.y < PLAY_TOP) {
        return enemy.y >= PLAY_TOP + ENEMY_EDGE_MARGIN;
    }
    if (enemy.y > height_ - PLAY_BOTTOM_MARGIN) {
        return enemy.y <= height_ - PLAY_BOTTOM_MARGIN - ENEMY_EDGE_MARGIN;
    }
    return true;
}

// ---------------------------------------------------------------------------
// beginTunnel / updateTunnel
// ---------------------------------------------------------------------------

void Game::beginTunnel() {
    flow_ = Flow::Tunnel;
    screenFade_ = 1.0f;
    tunnelTimer_ = 13.0f;
    tunnelSpawnTimer_ = 0.8f;
    tunnelPhase_ = 0;
    tunnelItems_ = 0;
    tunnelItemsSpawned_ = 0;
    tunnelScrapeCooldown_ = 0;
    tunnelScrapeSlow_ = 0;
    wave_ = {};
    invulnerable_ = std::max(invulnerable_, 1.5f);
    playerX_ = width_ * 0.18f;
    playerY_ = height_ * 0.5f;
    for (auto& enemy : enemies_) enemy = {};
    for (auto& bullet : enemyBullets_) bullet = {};
    for (auto& bullet : bullets_) bullet = {};
    for (auto& powerup : powerups_) powerup = {};
    updateTunnelGeometry(0);
    setBanner("BONUS TUNNEL", 2.0f, UI_CYAN, BannerStyle::Hud);
    audio_.play(Audio::Sfx::Tunnel);
    audio_.setMusic(Audio::Music::Tunnel);
}

void Game::updateTunnelGeometry(float dt) {
    tunnelPhase_ += dt * 0.9f;
    const float playHeight = height_ - PLAY_TOP - PLAY_BOTTOM_MARGIN;
    const float half = std::min(40.0f, playHeight * 0.27f);
    const float center = height_ * 0.5f + triangle(tunnelPhase_) * std::min(30.0f, playHeight * 0.16f);
    tunnelTop_ = clampf(center - half, PLAY_TOP + 2.0f, height_ - PLAY_BOTTOM_MARGIN - 26.0f);
    tunnelBottom_ = clampf(center + half, tunnelTop_ + 32.0f, height_ - PLAY_BOTTOM_MARGIN - 2.0f);
}

void Game::spawnTunnelItem(int index) {
    static const PowerUpType items[TUNNEL_ITEMS] = {
        PowerUpType::Token,
        PowerUpType::Shield,
        PowerUpType::Bomb,
        PowerUpType::Power,
        PowerUpType::Life,
        PowerUpType::Token,
    };
    for (auto& powerup : powerups_) {
        if (powerup.active) continue;
        powerup = {};
        powerup.active = true;
        powerup.type = items[clampi(index, 0, TUNNEL_ITEMS - 1)];
        powerup.x = width_ + 20.0f + (index % 2) * 10.0f;
        const float margin = 10.0f;
        const float span = std::max(1.0f, tunnelBottom_ - tunnelTop_ - margin * 2.0f);
        powerup.y = tunnelTop_ + margin + random01() * span;
        powerup.vx = -(50.0f + sector_ * 2.0f);
        powerup.age = 0;
        return;
    }
}

void Game::scrapeTunnel() {
    if (tunnelScrapeCooldown_ > 0) {
        return;
    }
    tunnelScrapeCooldown_ = 0.28f;
    tunnelScrapeSlow_ = 0.28f;
    audio_.play(Audio::Sfx::EnemyHit);
    addParticle(playerX_ - 6, playerY_ - 8, (random01() - 0.5f) * 40.0f, -22.0f, 0.22f, 0xFFFF);
    addParticle(playerX_ - 6, playerY_ + 8, (random01() - 0.5f) * 40.0f, 22.0f, 0.22f, UI_CYAN);
    triggerShake(1.2f, 0.08f);
}

void Game::updateTunnel(float dt) {
    if (screenFade_ > 0) {
        screenFade_ = std::max(0.0f, screenFade_ - dt / 0.55f);
    }
    tunnelTimer_ -= dt;
    if (tunnelScrapeCooldown_ > 0) {
        tunnelScrapeCooldown_ -= dt;
    }
    if (tunnelScrapeSlow_ > 0) {
        tunnelScrapeSlow_ -= dt;
    }

    if (tunnelItemsSpawned_ < TUNNEL_ITEMS) {
        tunnelSpawnTimer_ -= dt;
        if (tunnelSpawnTimer_ <= 0) {
            spawnTunnelItem(tunnelItemsSpawned_);
            tunnelItemsSpawned_++;
            tunnelSpawnTimer_ = 1.15f;
        }
    } else if (tunnelItems_ >= TUNNEL_ITEMS && tunnelTimer_ > 1.3f) {
        // Perfect run: don't make the player wait out the clock.
        tunnelTimer_ = 1.3f;
    }

    if (tunnelTimer_ > 0) {
        return;
    }

    const int bonus = 400 + tunnelItems_ * 250;
    score_ += bonus;
    char text[24];
    std::snprintf(text, sizeof(text), "BONUS %d/%d", tunnelItems_, TUNNEL_ITEMS);
    addFloatingText(playerX_, playerY_ - 20.0f, text, UI_CYAN);
    if (sector_ >= 5 && !endlessMode_) {
        showVictory();
    } else {
        nextSector();
    }
}

// ---------------------------------------------------------------------------
// updateWave
// ---------------------------------------------------------------------------

void Game::startWaveBeat(WaveKind kind) {
    wave_.active = true;
    wave_.kind = kind;
    wave_.total = 0;
    wave_.spawned = 0;
    wave_.timer = 0;
    wave_.baseY = PLAY_TOP + 24.0f +
        random01() * (height_ - PLAY_TOP - PLAY_BOTTOM_MARGIN - 48.0f);
    waveEscaped_ = false;

    const float ramp = static_cast<float>(sector_ - 1) * 0.018f;
    switch (kind) {
        case WaveKind::DroneLine:
            wave_.total = 6 + clampi(sector_, 0, 4);
            wave_.interval = std::max(0.16f, 0.30f - ramp);
            break;
        case WaveKind::DroneSine:
            wave_.total = 7 + clampi(sector_, 0, 3);
            wave_.interval = std::max(0.14f, 0.24f - ramp);
            break;
        case WaveKind::DarterVee:
            wave_.total = 5;
            wave_.interval = 0.16f;
            break;
        case WaveKind::FighterPair:
            wave_.total = 2 + (sector_ >= 3 ? 1 : 0);
            wave_.interval = 0.7f;
            break;
        case WaveKind::GunnerEscort:
            wave_.total = 3;
            wave_.interval = 0.6f;
            break;
        case WaveKind::AsteroidField:
            wave_.total = 3;
            wave_.interval = 0.65f;
            break;
        case WaveKind::AsteroidSweep:
            wave_.total = 5;
            wave_.interval = 0.48f;
            break;
        case WaveKind::DronePincer:
            wave_.total = 8;
            wave_.interval = 0.18f;
            break;
        case WaveKind::FighterEscort:
            wave_.total = 4;
            wave_.interval = 0.55f;
            break;
        case WaveKind::GunnerNest:
            wave_.total = 4;
            wave_.interval = 0.72f;
            break;
        case WaveKind::SpiralDrone:
            wave_.total = 10;
            wave_.interval = 0.16f;
            break;
        case WaveKind::OrbitRing:
            wave_.total = 8;
            wave_.interval = 0.12f;
            break;
        case WaveKind::SnakeChain:
            wave_.total = 8;
            wave_.interval = 0.22f;
            break;
        case WaveKind::DiveWing:
            wave_.total = 5;
            wave_.interval = 0.38f;
            break;
        case WaveKind::FigureEight:
            wave_.total = 8;
            wave_.interval = 0.16f;
            break;
        default:
            wave_.total = 4;
            wave_.interval = 0.3f;
            break;
    }
    wave_.interval *= difficultySpawnScale();
    if (wave_.interval < 0.12f) {
        wave_.interval = 0.12f;
    }
}

void Game::beginBossWarning() {
    flow_ = Flow::BossWarning;
    bossWarningTimer_ = 3.2f;
    setBanner("WARNING", 2.6f, 0xF800);
    triggerFlash(0xF800, 0.16f);
    triggerShake(1.5f, 0.2f);
    audio_.play(Audio::Sfx::Warning);
    if (!bossSupplyGranted_ && tokenCount_ == 0 && loadoutPower() < 4) {
        tokenCount_ = 1;
        bossSupplyGranted_ = true;
        addFloatingText(width_ * 0.5f, height_ * 0.5f, "SUPPLY TOKEN", 0xF81F);
        audio_.play(Audio::Sfx::PowerUp);
    }
}

void Game::startBeat() {
    // Stage 2: Shard Reach. Tighter, more mobile groups: spiral, snake, dive, orbit, figure-eight.
    if (((sector_ - 1) % 5) == 1) {
        switch (beatIndex_) {
            case 0:
                startWaveBeat(WaveKind::SpiralDrone);
                break;
            case 1:
                startWaveBeat(WaveKind::SnakeChain);
                break;
            case 2:
                startWaveBeat(WaveKind::DiveWing);
                break;
            case 3:
                startWaveBeat(WaveKind::OrbitRing);
                break;
            case 4:
                beginHazard();
                break;
            case 5:
                startWaveBeat(WaveKind::FigureEight);
                break;
            case 6:
                startWaveBeat(WaveKind::SpiralDrone);
                break;
            case 7:
                startWaveBeat(WaveKind::DiveWing);
                break;
            case 8:
                startWaveBeat(WaveKind::GunnerNest);
                break;
            case 9:
                startWaveBeat(WaveKind::SnakeChain);
                break;
            default:
                beginBossWarning();
                break;
        }
        return;
    }

    // Stage 3: Cinder Expanse. Meteor falls, turret nests and tighter mixed groups.
    if (((sector_ - 1) % 5) == 2) {
        switch (beatIndex_) {
            case 0:
                startWaveBeat(WaveKind::DiveWing);
                break;
            case 1:
                startWaveBeat(WaveKind::AsteroidSweep);
                break;
            case 2:
                startWaveBeat(WaveKind::GunnerNest);
                break;
            case 3:
                startWaveBeat(WaveKind::SpiralDrone);
                break;
            case 4:
                beginHazard();
                break;
            case 5:
                startWaveBeat(WaveKind::FigureEight);
                break;
            case 6:
                startWaveBeat(WaveKind::SnakeChain);
                break;
            case 7:
                startWaveBeat(WaveKind::FighterEscort);
                break;
            case 8:
                startWaveBeat(WaveKind::OrbitRing);
                break;
            case 9:
                startWaveBeat(WaveKind::DiveWing);
                break;
            default:
                beginBossWarning();
                break;
        }
        return;
    }

    // Stage 4: Static Front. Electric group patterns, then the storm-core boss.
    if (((sector_ - 1) % 5) == 3) {
        switch (beatIndex_) {
            case 0:
                startWaveBeat(WaveKind::OrbitRing);
                break;
            case 1:
                startWaveBeat(WaveKind::DiveWing);
                break;
            case 2:
                startWaveBeat(WaveKind::FigureEight);
                break;
            case 3:
                startWaveBeat(WaveKind::SpiralDrone);
                break;
            case 4:
                beginHazard();
                break;
            case 5:
                startWaveBeat(WaveKind::SnakeChain);
                break;
            case 6:
                startWaveBeat(WaveKind::FighterEscort);
                break;
            case 7:
                startWaveBeat(WaveKind::GunnerNest);
                break;
            case 8:
                startWaveBeat(WaveKind::OrbitRing);
                break;
            case 9:
                startWaveBeat(WaveKind::DiveWing);
                break;
            default:
                beginBossWarning();
                break;
        }
        return;
    }

    // Stage 5: Null Citadel. Longer run, trench hazard, final boss.
    if (((sector_ - 1) % 5) == 4) {
        switch (beatIndex_) {
            case 0:
                startWaveBeat(WaveKind::OrbitRing);
                break;
            case 1:
                startWaveBeat(WaveKind::DiveWing);
                break;
            case 2:
                startWaveBeat(WaveKind::GunnerNest);
                break;
            case 3:
                startWaveBeat(WaveKind::SnakeChain);
                break;
            case 4:
                beginHazard();
                break;
            case 5:
                startWaveBeat(WaveKind::FigureEight);
                break;
            case 6:
                startWaveBeat(WaveKind::FighterEscort);
                break;
            case 7:
                startWaveBeat(WaveKind::SpiralDrone);
                break;
            case 8:
                startWaveBeat(WaveKind::AsteroidSweep);
                break;
            case 9:
                startWaveBeat(WaveKind::GunnerNest);
                break;
            case 10:
                startWaveBeat(WaveKind::DiveWing);
                break;
            case 11:
                startWaveBeat(WaveKind::SnakeChain);
                break;
            default:
                beginBossWarning();
                break;
        }
        return;
    }

    // Stage 1: Orbitfall.
    switch (beatIndex_) {
        case 0:
            startWaveBeat(WaveKind::DroneLine);
            break;
        case 1:
            startWaveBeat(WaveKind::DroneSine);
            break;
        case 2:
            startWaveBeat(WaveKind::DarterVee);
            break;
        case 3:
            startWaveBeat(WaveKind::FighterPair);
            break;
        case 4:
            beginHazard();
            break;
        case 5:
            startWaveBeat(WaveKind::GunnerEscort);
            break;
        case 6:
            startWaveBeat(WaveKind::AsteroidSweep);
            break;
        case 7:
            startWaveBeat(WaveKind::DronePincer);
            break;
        case 8:
            startWaveBeat(WaveKind::FighterEscort);
            break;
        case 9:
            startWaveBeat(WaveKind::GunnerNest);
            break;
        default:
            beginBossWarning();
            break;
    }
}

void Game::beginHazard() {
    const int stage = (sector_ - 1) % 5;
    const bool meteorGates = stage == 1;
    const bool volcanic = stage == 2;
    const bool ionStorm = stage == 3;
    const bool trench = stage == 4;
    hazardType_ = trench
        ? HazardType::TrenchRun
        : (ionStorm
            ? HazardType::IonStorm
            : (volcanic
                ? HazardType::VolcanicPlumes
                : (meteorGates ? HazardType::MeteorGates : HazardType::AsteroidStorm)));
    flow_ = Flow::Hazard;
    hazardTimer_ = trench ? 10.0f : 8.5f;
    hazardSpawnTimer_ = 0.0f;
    hazardBeamState_ = 0;
    hazardBeamTimer_ = 2.0f;
    hazardBeamY_ = height_ * 0.5f;
    hazardPlumeState_ = 0;
    hazardPlumeTimer_ = 2.0f;
    hazardPlumeX_ = width_ * 0.5f;
    hazardBoltState_ = 0;
    hazardBoltTimer_ = 1.8f;
    hazardBoltX_ = width_ * 0.5f;
    hazardWindPhase_ = 0;
    tunnelPhase_ = 0;
    tunnelScrapeCooldown_ = 0;
    tunnelScrapeSlow_ = 0;
    if (trench) {
        updateTunnelGeometry(0);
    }
    setBanner(
        trench ? "TRENCH RUN" :
        (ionStorm ? "STATIC FRONT" :
        (volcanic ? "LAVA STORM" : (meteorGates ? "SHARD STORM" : "ASTEROID STORM"))),
        2.8f,
        0xF800,
        BannerStyle::Hud
    );
    audio_.play(Audio::Sfx::Warning);
    triggerFlash(0xF800, 0.12f);
}

void Game::updateHazard(float dt) {
    hazardTimer_ -= dt;
    hazardSpawnTimer_ -= dt;
    if (hazardSpawnTimer_ <= 0 && hazardTimer_ > 0.8f) {
        if (hazardType_ == HazardType::IonStorm) {
            hazardSpawnTimer_ = 1.0f;
        } else if (hazardType_ == HazardType::VolcanicPlumes ||
                   hazardType_ == HazardType::TrenchRun) {
            const float x = 20.0f + random01() * (width_ - 40.0f);
            const float y = PLAY_TOP - 16.0f;
            Enemy* meteor = spawnEnemy(EnemyType::Asteroid, x, y, y, true);
            if (meteor != nullptr) {
                meteor->motion = EnemyMotion::Dive;
                meteor->vx = -(8.0f + sector_ * 2.0f);
                meteor->vy = 62.0f + sector_ * 4.0f;
            }
            hazardSpawnTimer_ = hazardType_ == HazardType::TrenchRun ? 0.70f : 0.55f;
        } else {
            const float y = PLAY_TOP + 12.0f +
                random01() * (height_ - PLAY_TOP - PLAY_BOTTOM_MARGIN - 24.0f);
            spawnEnemy(EnemyType::Asteroid, width_ + 24.0f, y, y, true);
            hazardSpawnTimer_ = hazardType_ == HazardType::MeteorGates ? 0.55f : 0.40f;
        }
    }

    if (hazardType_ == HazardType::MeteorGates) {
        hazardBeamTimer_ -= dt;
        if (hazardBeamState_ == 0) {
            if (hazardBeamTimer_ <= 0) {
                hazardBeamState_ = 1;
                hazardBeamTimer_ = 1.05f;
                const float span = height_ - PLAY_TOP - PLAY_BOTTOM_MARGIN - 20.0f;
                hazardBeamY_ = PLAY_TOP + 10.0f + random01() * span;
                audio_.play(Audio::Sfx::Warning);
            }
        } else if (hazardBeamState_ == 1) {
            if (hazardBeamTimer_ <= 0) {
                hazardBeamState_ = 2;
                hazardBeamTimer_ = 0.65f;
            }
        } else {
            if (invulnerable_ <= 0 && absf(playerY_ - hazardBeamY_) < 6.0f) {
                hitPlayer();
                if (screen_ != Screen::Playing || respawnTimer_ > 0) {
                    return;
                }
            }
            if (hazardBeamTimer_ <= 0) {
                hazardBeamState_ = 0;
                hazardBeamTimer_ = 2.2f;
            }
        }
    } else if (hazardType_ == HazardType::VolcanicPlumes) {
        hazardPlumeTimer_ -= dt;
        if (hazardPlumeState_ == 0) {
            if (hazardPlumeTimer_ <= 0) {
                hazardPlumeState_ = 1;
                hazardPlumeTimer_ = 1.0f;
                hazardPlumeX_ = 24.0f + random01() * (width_ - 48.0f);
                audio_.play(Audio::Sfx::Warning);
            }
        } else if (hazardPlumeState_ == 1) {
            if (hazardPlumeTimer_ <= 0) {
                hazardPlumeState_ = 2;
                hazardPlumeTimer_ = 0.62f;
            }
        } else {
            if (invulnerable_ <= 0 && absf(playerX_ - hazardPlumeX_) < 6.0f) {
                hitPlayer();
                if (screen_ != Screen::Playing || respawnTimer_ > 0) {
                    return;
                }
            }
            if ((rand() & 1) == 0) {
                const float base = height_ - PLAY_BOTTOM_MARGIN;
                addParticle(
                    hazardPlumeX_ + (random01() - 0.5f) * 10.0f,
                    base - 2.0f,
                    (random01() - 0.5f) * 20.0f,
                    -30.0f - random01() * 40.0f,
                    0.35f,
                    (rand() & 1) ? UI_AMBER : UI_RED
                );
            }
            if (hazardPlumeTimer_ <= 0) {
                hazardPlumeState_ = 0;
                hazardPlumeTimer_ = 2.4f;
            }
        }
    } else if (hazardType_ == HazardType::IonStorm) {
        hazardWindPhase_ += dt;
        hazardBoltTimer_ -= dt;
        if (hazardBoltState_ == 0) {
            if (hazardBoltTimer_ <= 0) {
                hazardBoltState_ = 1;
                hazardBoltTimer_ = 0.9f;
                hazardBoltX_ = 24.0f + random01() * (width_ - 48.0f);
                audio_.play(Audio::Sfx::Warning);
            }
        } else if (hazardBoltState_ == 1) {
            if (hazardBoltTimer_ <= 0) {
                hazardBoltState_ = 2;
                hazardBoltTimer_ = 0.24f;
                triggerShake(1.5f, 0.12f);
            }
        } else {
            if (invulnerable_ <= 0 && absf(playerX_ - hazardBoltX_) < 8.0f) {
                hitPlayer();
                if (screen_ != Screen::Playing || respawnTimer_ > 0) {
                    return;
                }
            }
            if (hazardBoltTimer_ <= 0) {
                hazardBoltState_ = 0;
                hazardBoltTimer_ = 2.0f;
            }
        }
    } else if (hazardType_ == HazardType::TrenchRun) {
        hazardBoltTimer_ -= dt;
        if (hazardBoltState_ == 0) {
            if (hazardBoltTimer_ <= 0) {
                hazardBoltState_ = 1;
                hazardBoltTimer_ = 0.9f;
                hazardBoltX_ = 24.0f + random01() * (width_ - 48.0f);
                audio_.play(Audio::Sfx::Warning);
            }
        } else if (hazardBoltState_ == 1) {
            if (hazardBoltTimer_ <= 0) {
                hazardBoltState_ = 2;
                hazardBoltTimer_ = 0.24f;
                triggerShake(1.5f, 0.12f);
            }
        } else {
            if (invulnerable_ <= 0 && absf(playerX_ - hazardBoltX_) < 8.0f) {
                hitPlayer();
                if (screen_ != Screen::Playing || respawnTimer_ > 0) {
                    return;
                }
            }
            if (hazardBoltTimer_ <= 0) {
                hazardBoltState_ = 0;
                hazardBoltTimer_ = 2.0f;
            }
        }
    }

    if (hazardTimer_ <= 0) {
        hazardBeamState_ = 0;
        hazardPlumeState_ = 0;
        hazardBoltState_ = 0;
        tunnelScrapeCooldown_ = 0;
        tunnelScrapeSlow_ = 0;
        flow_ = Flow::Waves;
        beatIndex_++;
        interWaveTimer_ = 0.6f;
        wave_ = {};
    }
}

void Game::updateWave(float dt) {
    if (!wave_.active) {
        interWaveTimer_ -= dt;
        if (interWaveTimer_ > 0) {
            return;
        }
        startBeat();
        return;
    }

    if (wave_.spawned < wave_.total) {
        wave_.timer -= dt;
        if (wave_.timer <= 0) {
            spawnWaveEnemy(wave_.kind, wave_.spawned, wave_.total, wave_.baseY);
            wave_.spawned++;
            wave_.timer = wave_.interval * (0.85f + random01() * 0.3f);
        }
        return;
    }

    bool anyAlive = false;
    for (const auto& enemy : enemies_) {
        if (enemy.active && !enemy.hazard) {
            anyAlive = true;
            break;
        }
    }
    if (anyAlive) {
        return;
    }

    wave_.active = false;
    interWaveTimer_ = 0.9f;
    if (!waveEscaped_) {
        spawnToken(
            lastKillX_ > 0 ? lastKillX_ : width_ * 0.65f,
            lastKillY_ > 0 ? lastKillY_ : height_ * 0.5f
        );
        setBanner("WAVE CLEAR", 1.2f, 0x07FF, BannerStyle::Hud);
    }
    beatIndex_++;
}

// ---------------------------------------------------------------------------
// spawnWaveEnemy
// ---------------------------------------------------------------------------

void Game::spawnWaveEnemy(WaveKind kind, int index, int total, float baseY) {
    switch (kind) {
        case WaveKind::DroneLine: {
            const float y = baseY + (static_cast<float>(index % 3) - 1.0f) * 16.0f;
            spawnEnemy(EnemyType::Drone, width_ + 24.0f + (index % 2) * 14.0f, y, y);
            break;
        }
        case WaveKind::DroneSine:
            spawnEnemy(EnemyType::Drone, width_ + 24.0f + index * 7.0f, baseY, baseY);
            break;
        case WaveKind::DarterVee: {
            const int ring = index / 2;
            const float direction = (index % 2) == 0 ? -1.0f : 1.0f;
            const float y = baseY + direction * static_cast<float>(ring + 1) * 16.0f;
            spawnEnemy(EnemyType::Darter, width_ + 24.0f + index * 8.0f, y, y);
            break;
        }
        case WaveKind::FighterPair: {
            const float offset = index == 0 ? -32.0f : (index == 1 ? 32.0f : 0.0f);
            spawnEnemy(EnemyType::Fighter, width_ + 28.0f + index * 20.0f, baseY + offset, baseY + offset);
            break;
        }
        case WaveKind::GunnerEscort:
            if (index == 0) {
                spawnEnemy(EnemyType::Gunner, width_ + 26.0f, baseY, baseY);
            } else {
                const float offset = index == 1 ? -38.0f : 38.0f;
                spawnEnemy(EnemyType::Drone, width_ + 26.0f + index * 14.0f, baseY + offset, baseY + offset);
            }
            break;
        case WaveKind::AsteroidField: {
            const float y = baseY + (static_cast<float>(index) - 1.0f) * 30.0f;
            spawnEnemy(EnemyType::Asteroid, width_ + 26.0f + index * 18.0f, y, y);
            break;
        }
        case WaveKind::AsteroidSweep: {
            const float y = baseY + (static_cast<float>(index) - 2.0f) * 22.0f;
            spawnEnemy(EnemyType::Asteroid, width_ + 24.0f + index * 16.0f, y, y);
            break;
        }
        case WaveKind::DronePincer: {
            const int half = total / 2;
            const bool fromTop = index < half;
            const int ring = fromTop ? index : index - half;
            const float y = playerY_ +
                (fromTop ? -1.0f : 1.0f) * (34.0f + static_cast<float>(ring) * 9.0f);
            spawnEnemy(EnemyType::Drone, width_ + 24.0f + index * 7.0f, y, y);
            break;
        }
        case WaveKind::FighterEscort: {
            const float y = index < 2
                ? playerY_ + (index == 0 ? -30.0f : 30.0f)
                : playerY_ + (index == 2 ? -12.0f : 12.0f);
            const EnemyType type = index < 2 ? EnemyType::Fighter : EnemyType::Drone;
            spawnEnemy(type, width_ + 26.0f + index * 15.0f, y, y);
            break;
        }
        case WaveKind::GunnerNest: {
            const float y = index < 2
                ? baseY + (index == 0 ? -38.0f : 38.0f)
                : baseY + (index == 2 ? -14.0f : 14.0f);
            const EnemyType type = index < 2 ? EnemyType::Gunner : EnemyType::Fighter;
            spawnEnemy(type, width_ + 24.0f + index * 18.0f, y, y);
            break;
        }
        case WaveKind::SpiralDrone: {
            Enemy* enemy = spawnEnemy(EnemyType::Drone, width_ + 40.0f, baseY, baseY);
            if (enemy != nullptr) {
                enemy->motion = EnemyMotion::Spiral;
                enemy->anchorX = width_ + 46.0f + index * 2.0f;
                enemy->anchorY = baseY;
                enemy->radius = 8.0f + index * 3.0f;
                enemy->radiusSpeed = 4.0f;
                enemy->angularSpeed = 0.55f + index * 0.025f;
                enemy->groupPhase = index * 0.17f;
                enemy->vx = -(34.0f + sector_ * 2.0f);
                enemy->x = enemy->anchorX + cosApprox(enemy->groupPhase) * enemy->radius;
                enemy->y = enemy->anchorY + sinApprox(enemy->groupPhase) * enemy->radius;
            }
            break;
        }
        case WaveKind::OrbitRing: {
            Enemy* enemy = spawnEnemy(EnemyType::Drone, width_ + 50.0f, baseY, baseY);
            if (enemy != nullptr) {
                enemy->motion = EnemyMotion::Orbit;
                enemy->anchorX = width_ + 60.0f;
                enemy->anchorY = baseY;
                enemy->radius = 26.0f;
                enemy->angularSpeed = 0.85f;
                enemy->groupPhase = static_cast<float>(index) / 8.0f;
                enemy->vx = -(26.0f + sector_);
                enemy->x = enemy->anchorX + cosApprox(enemy->groupPhase) * enemy->radius;
                enemy->y = enemy->anchorY + sinApprox(enemy->groupPhase) * enemy->radius;
            }
            break;
        }
        case WaveKind::SnakeChain: {
            Enemy* enemy = spawnEnemy(
                EnemyType::Drone,
                width_ + 24.0f + index * 16.0f,
                baseY,
                baseY
            );
            if (enemy != nullptr) {
                enemy->motion = EnemyMotion::Snake;
                enemy->groupPhase = index * 0.42f;
                enemy->phaseSpeed = 1.9f;
                enemy->vx = -(70.0f + sector_ * 3.0f);
                enemy->y = baseY + sinApprox(enemy->phase + enemy->groupPhase) * 18.0f;
            }
            break;
        }
        case WaveKind::DiveWing: {
            const bool fromTop = (index & 1) == 0;
            const float startY = fromTop
                ? PLAY_TOP + 10.0f
                : height_ - PLAY_BOTTOM_MARGIN - 10.0f;
            Enemy* enemy = spawnEnemy(
                EnemyType::Darter,
                width_ + 24.0f + index * 12.0f,
                startY,
                startY
            );
            if (enemy != nullptr) {
                enemy->motion = EnemyMotion::Dive;
                enemy->vx = -(110.0f + sector_ * 4.0f);
                enemy->vy = clampf((playerY_ - startY) / 1.6f, -90.0f, 90.0f);
            }
            break;
        }
        case WaveKind::FigureEight: {
            Enemy* enemy = spawnEnemy(EnemyType::Drone, width_ + 50.0f, baseY, baseY);
            if (enemy != nullptr) {
                enemy->motion = EnemyMotion::FigureEight;
                enemy->anchorX = width_ + 60.0f;
                enemy->anchorY = baseY;
                enemy->radius = 24.0f;
                enemy->angularSpeed = 0.75f;
                enemy->groupPhase = static_cast<float>(index) / 8.0f;
                enemy->vx = -(28.0f + sector_);
                enemy->x = enemy->anchorX + sinApprox(enemy->groupPhase) * enemy->radius;
                enemy->y = enemy->anchorY +
                    sinApprox(enemy->groupPhase * 2.0f) * enemy->radius * 0.55f;
            }
            break;
        }
        default:
            spawnEnemy(EnemyType::Drone, width_ + 24.0f, baseY, baseY);
            break;
    }
}

// ---------------------------------------------------------------------------
// spawnEnemy
// ---------------------------------------------------------------------------

Game::Enemy* Game::spawnEnemy(EnemyType type, float x, float y, float baseY, bool hazard) {
    for (auto& enemy : enemies_) {
        if (enemy.active) continue;
        enemy = {};
        enemy.active = true;
        enemy.type = type;
        enemy.x = x;
        enemy.y = y;
        enemy.baseY = baseY;
        enemy.phase = random01() * 3.0f;
        enemy.hitFlash = 0;
        enemy.hazard = hazard;

        switch (type) {
            case EnemyType::Drone:
                enemy.hp = 1 + sector_ / 3;
                enemy.score = 100;
                enemy.vx = -(58.0f + sector_ * 4.0f + random01() * 18.0f);
                enemy.phaseSpeed = 0.7f + random01() * 0.4f;
                break;
            case EnemyType::Darter:
                enemy.hp = 1 + sector_ / 4;
                enemy.score = 120;
                enemy.vx = -(125.0f + sector_ * 7.0f);
                enemy.phaseSpeed = 2.1f;
                break;
            case EnemyType::Fighter:
                enemy.hp = 3 + sector_ / 2;
                enemy.score = 250;
                enemy.vx = -(50.0f + sector_ * 3.0f);
                enemy.phaseSpeed = 0.65f;
                enemy.fireTimer = 0.7f + random01() * 0.9f;
                break;
            case EnemyType::Gunner:
                enemy.hp = 6 + sector_;
                enemy.score = 500;
                enemy.vx = -(42.0f + sector_ * 2.0f);
                enemy.settleX = width_ - 70.0f;
                enemy.phaseSpeed = 0.45f;
                enemy.fireTimer = 1.0f + random01() * 0.8f;
                break;
            case EnemyType::Asteroid:
                enemy.hp = 8 + sector_ * 2;
                enemy.score = 150;
                enemy.vx = -(34.0f + sector_ * 2.0f);
                enemy.phaseSpeed = 0.5f;
                break;
        }
        enemy.hp = std::max(1, static_cast<int>(enemy.hp * difficultyHealthScale() + 0.5f));
        enemy.maxHp = enemy.hp;
        return &enemy;
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// destroyEnemy
// ---------------------------------------------------------------------------

void Game::destroyEnemy(Enemy& enemy) {
    runKills_++;
    score_ += enemy.score;
    lastKillX_ = enemy.x;
    lastKillY_ = enemy.y;
    const uint16_t color = enemy.type == EnemyType::Asteroid ? 0xC618 : 0xFD20;
    addExplosion(enemy.x, enemy.y, enemy.type == EnemyType::Asteroid ? 20.0f : 13.0f, color);
    const int particles = enemy.type == EnemyType::Gunner ? 14 : 8;
    for (int i = 0; i < particles; i++) {
        addParticle(
            enemy.x,
            enemy.y,
            (random01() - 0.5f) * 180.0f,
            (random01() - 0.5f) * 180.0f,
            0.22f + random01() * 0.35f,
            (i & 1) ? 0xFFFF : color
        );
    }
    audio_.play(Audio::Sfx::Explosion);

    float chance = 0.06f;
    switch (enemy.type) {
        case EnemyType::Drone: chance = 0.06f; break;
        case EnemyType::Darter: chance = 0.08f; break;
        case EnemyType::Fighter: chance = 0.16f; break;
        case EnemyType::Gunner: chance = 0.45f; break;
        case EnemyType::Asteroid: chance = 1.0f; break;
    }
    if (!enemy.hazard && random01() < chance) {
        spawnPowerUp(enemy.x, enemy.y);
    }

    enemy.active = false;
}

// ---------------------------------------------------------------------------
// updatePowerUps
// ---------------------------------------------------------------------------

void Game::updatePowerUps(float dt) {
    for (auto& powerup : powerups_) {
        if (!powerup.active) continue;
        powerup.age += dt;
        powerup.x += powerup.vx * dt;
        if (overlaps(powerup.x - 8, powerup.y - 8, 16, 16, playerX_ - 7, playerY_ - 6, 14, 12)) {
            applyPowerUp(powerup.type);
            if (flow_ == Flow::Tunnel) {
                tunnelItems_++;
            }
            const char* label = "POWER UP";
            uint16_t color = 0x07E0;
            switch (powerup.type) {
                case PowerUpType::Shield: label = "SHIELD"; color = 0x07FF; break;
                case PowerUpType::Bomb: label = "BOMB +1"; color = 0xF81F; break;
                case PowerUpType::Life: label = "1UP"; color = 0xFFE0; break;
                case PowerUpType::Token: label = "TOKEN"; color = 0xF81F; break;
                default: break;
            }
            addFloatingText(playerX_, playerY_ - 20.0f, label, color);
            powerup.active = false;
            audio_.play(Audio::Sfx::PowerUp);
            addExplosion(playerX_, playerY_, 14.0f, 0x07FF);
            continue;
        }
        if (powerup.x < -20) {
            powerup.active = false;
        }
    }
}

// ---------------------------------------------------------------------------
// spawnPowerUp
// ---------------------------------------------------------------------------

void Game::spawnPowerUp(float x, float y) {
    for (auto& powerup : powerups_) {
        if (powerup.active) continue;
        const int roll = rand() % 100;
        if (roll < 44) {
            powerup.type = PowerUpType::Shield;
        } else if (roll < 86) {
            powerup.type = PowerUpType::Bomb;
        } else {
            powerup.type = PowerUpType::Life;
        }
        powerup.active = true;
        powerup.x = x;
        powerup.y = clampf(y, 16.0f, height_ - 16.0f);
        powerup.vx = -30.0f;
        powerup.age = 0;
        return;
    }
}

// ---------------------------------------------------------------------------
// applyPowerUp
// ---------------------------------------------------------------------------

void Game::applyPowerUp(PowerUpType type) {
    switch (type) {
        case PowerUpType::Power:
            if (loadout_[static_cast<int>(LoadoutSlot::Guns)] < loadoutMax(LoadoutSlot::Guns)) {
                loadout_[static_cast<int>(LoadoutSlot::Guns)]++;
                score_ += 100;
            } else {
                score_ += 350;
            }
            break;
        case PowerUpType::Shield:
            shield_ = true;
            shieldTime_ = 16.0f;
            score_ += 100;
            break;
        case PowerUpType::Bomb:
            if (bombs_ < MAX_BOMBS) {
                bombs_++;
            } else {
                score_ += 250;
            }
            score_ += 100;
            break;
        case PowerUpType::Life:
            if (lives_ < MAX_LIVES) {
                lives_++;
            } else {
                score_ += 500;
            }
            score_ += 100;
            break;
        case PowerUpType::Token:
            tokenCount_++;
            advanceLoadoutCursor();
            score_ += 100;
            break;
        default:
            break;
    }
}

// ---------------------------------------------------------------------------
// spawnToken
// ---------------------------------------------------------------------------

void Game::spawnToken(float x, float y) {
    for (auto& powerup : powerups_) {
        if (powerup.active) continue;
        powerup = {};
        powerup.active = true;
        powerup.type = PowerUpType::Token;
        powerup.x = clampf(x, 20.0f, width_ - 20.0f);
        powerup.y = clampf(y, 20.0f, height_ - 24.0f);
        powerup.vx = -25.0f;
        powerup.age = 0;
        return;
    }
}

// ---------------------------------------------------------------------------
// loadoutMax / loadoutPower / spendToken / downgradeLoadout
// ---------------------------------------------------------------------------

int Game::loadoutMax(LoadoutSlot slot) const {
    switch (slot) {
        case LoadoutSlot::Speed: return 3;
        case LoadoutSlot::Guns: return MAX_POWER_LEVEL;
        case LoadoutSlot::Side: return 3;
        case LoadoutSlot::Homing: return 3;
        case LoadoutSlot::Plasma: return 3;
        case LoadoutSlot::Laser: return 3;
        case LoadoutSlot::Stealth: return 1;
        default: return 1;
    }
}

int Game::loadoutPower() const {
    int total = 0;
    for (int i = 0; i < LOADOUT_SLOTS; i++) {
        total += loadout_[i];
    }
    return total;
}

int Game::highestPrimaryPower() const {
    int power = loadout_[static_cast<int>(LoadoutSlot::Guns)];
    power = std::max(power, static_cast<int>(loadout_[static_cast<int>(LoadoutSlot::Plasma)]));
    power = std::max(power, static_cast<int>(loadout_[static_cast<int>(LoadoutSlot::Laser)]));
    return power;
}

void Game::advanceLoadoutCursor() {
    for (int i = 0; i < LOADOUT_SLOTS; i++) {
        loadoutCursor_ = (loadoutCursor_ + 1) % LOADOUT_SLOTS;
        if (loadout_[loadoutCursor_] < loadoutMax(static_cast<LoadoutSlot>(loadoutCursor_))) {
            return;
        }
    }
}

bool Game::isPrimarySlot(int slot) const {
    return slot == static_cast<int>(LoadoutSlot::Guns) ||
           slot == static_cast<int>(LoadoutSlot::Plasma) ||
           slot == static_cast<int>(LoadoutSlot::Laser);
}

void Game::spendToken(int slot) {
    if (slot < 0 || slot >= LOADOUT_SLOTS) {
        return;
    }
    const auto loadoutSlot = static_cast<LoadoutSlot>(slot);

    if (isPrimarySlot(slot)) {
        // Primaries are mutually exclusive. Guns is always available; Plasma and Laser must be
        // acquired first. Selecting with no token is free, so touch can switch back.
        if (tokenCount_ <= 0) {
            if (slot == static_cast<int>(LoadoutSlot::Guns) || loadout_[slot] > 0) {
                activePrimary_ = slot;
                audio_.play(Audio::Sfx::MenuMove);
            }
            return;
        }
        if (loadout_[slot] >= loadoutMax(loadoutSlot)) {
            activePrimary_ = slot;
            return;
        }
        loadout_[slot]++;
        activePrimary_ = slot;
        tokenCount_--;
        advanceLoadoutCursor();
        static const char* const names[LOADOUT_SLOTS] = {
            "SPD", "GUNS", "SIDE", "HOMING", "PLASMA", "LASER", "STEALTH"
        };
        char text[20];
        std::snprintf(text, sizeof(text), "%s +1", names[slot]);
        addFloatingText(playerX_, playerY_ - 20.0f, text, 0xF81F);
        audio_.play(Audio::Sfx::PowerUp);
        addExplosion(playerX_, playerY_, 12.0f, 0xF81F);
        return;
    }

    if (tokenCount_ <= 0) {
        return;
    }

    if (loadoutSlot == LoadoutSlot::Stealth) {
        stealthTimer_ = 2.5f;
        invulnerable_ = std::max(invulnerable_, 2.5f);
        tokenCount_--;
        advanceLoadoutCursor();
        addFloatingText(playerX_, playerY_ - 20.0f, "STEALTH", 0x07FF);
        audio_.play(Audio::Sfx::PowerUp);
        return;
    }
    if (loadout_[slot] >= loadoutMax(loadoutSlot)) {
        return;
    }

    loadout_[slot]++;
    tokenCount_--;
    advanceLoadoutCursor();

    static const char* const names[LOADOUT_SLOTS] = {
        "SPD", "GUNS", "SIDE", "HOMING", "PLASMA", "LASER", "STEALTH"
    };
    char text[20];
    std::snprintf(text, sizeof(text), "%s +1", names[slot]);
    addFloatingText(playerX_, playerY_ - 20.0f, text, 0xF81F);
    audio_.play(Audio::Sfx::PowerUp);
    addExplosion(playerX_, playerY_, 12.0f, 0xF81F);
}

void Game::downgradeLoadout() {
    if (loadout_[static_cast<int>(LoadoutSlot::Speed)] > 0) {
        loadout_[static_cast<int>(LoadoutSlot::Speed)]--;
    }

    const int primary = activePrimary_;
    if (primary == static_cast<int>(LoadoutSlot::Guns)) {
        if (loadout_[primary] > 0) {
            loadout_[primary]--;
        }
    } else if (isPrimarySlot(primary)) {
        if (loadout_[primary] > 0) {
            loadout_[primary]--;
        }
        if (loadout_[primary] == 0) {
            activePrimary_ = static_cast<int>(LoadoutSlot::Guns);
        }
    }
}

// ---------------------------------------------------------------------------
// activateBomb
// ---------------------------------------------------------------------------

void Game::activateBomb() {
    if (bombs_ <= 0) {
        return;
    }
    bombs_--;
    runBombsUsed_++;
    audio_.play(Audio::Sfx::Bomb);
    bombFlash_ = 0.35f;
    triggerShake(5.0f, 0.3f);
    triggerFlash(0x07FF, 0.2f);
    triggerHitStop(0.06f);
    for (auto& bullet : enemyBullets_) {
        bullet.active = false;
    }
    for (auto& enemy : enemies_) {
        if (!enemy.active || !enemyTargetable(enemy)) continue;
        enemy.hp -= 4;
        if (enemy.hp <= 0) {
            destroyEnemy(enemy);
        }
    }
    if (boss_.state == BossState::Fighting) {
        boss_.hp -= 12;
        boss_.flash = 0.15f;
        addExplosion(boss_.x, boss_.y, 28.0f, 0x07FF);
        if (boss_.hp <= 0) {
            startBossDying();
        }
    }
    addExplosion(playerX_, playerY_, 34.0f, 0x07FF);
}

// ---------------------------------------------------------------------------
// hitPlayer
// ---------------------------------------------------------------------------

void Game::hitPlayer() {
    if (godMode_) {
        return;
    }
    if (invulnerable_ > 0) {
        return;
    }
    if (shield_) {
        shield_ = false;
        shieldTime_ = 0;
        invulnerable_ = 1.2f;
        audio_.play(Audio::Sfx::ShieldBreak);
        addExplosion(playerX_, playerY_, 24.0f, 0x07FF);
        triggerShake(3.0f, 0.25f);
        triggerFlash(0x07FF, 0.15f);
        triggerHitStop(0.05f);
        return;
    }

    lives_--;
    downgradeLoadout();
    invulnerable_ = 2.2f;
    laserBeamTimer_ = 0;
    laserDamageTimer_ = 0;
    laserSfxTimer_ = 0;
    audio_.play(Audio::Sfx::PlayerHit);
    addExplosion(playerX_, playerY_, 28.0f, 0xFFFF);
    triggerShake(4.0f, 0.3f);
    triggerFlash(0xF800, 0.18f);
    triggerHitStop(0.07f);
    for (int i = 0; i < 16; i++) {
        addParticle(
            playerX_,
            playerY_,
            (random01() - 0.5f) * 240.0f,
            (random01() - 0.5f) * 240.0f,
            0.3f + random01() * 0.45f,
            (i & 1) ? 0xFFFF : 0x5EE7
        );
    }

    if (lives_ <= 0) {
        newHighScore_ = score_ > highScore_;
        if (newHighScore_) {
            highScore_ = score_;
            saveSettings();
        }
        screen_ = Screen::GameOver;
        overRow_ = 0;
        gameOverDelay_ = 1.0f;
        captureFrozenWorld();
        audio_.setMusic(Audio::Music::Title);
        return;
    }

    // Wave checkpoint: clear the current wave and replay it after a short GET READY.
    respawnRestartBeat_ = flow_ == Flow::Waves || flow_ == Flow::Hazard;
    respawnTimer_ = 1.5f;
    playerX_ = width_ * 0.18f;
    playerY_ = height_ * 0.5f;
    for (auto& bullet : enemyBullets_) bullet = {};
    for (auto& enemy : enemies_) enemy = {};
    if (respawnRestartBeat_) {
        wave_ = {};
    } else if (boss_.state == BossState::Fighting) {
        boss_.attackTimer = 1.2f;
    }
    setBanner("GET READY", 1.4f, 0x07FF);
}

// ---------------------------------------------------------------------------
// addParticle
// ---------------------------------------------------------------------------

void Game::addParticle(float x, float y, float vx, float vy, float life, uint16_t color) {
    for (auto& particle : particles_) {
        if (particle.active) continue;
        particle.active = true;
        particle.x = x;
        particle.y = y;
        particle.vx = vx;
        particle.vy = vy;
        particle.life = life;
        particle.maxLife = life;
        particle.color = color;
        return;
    }
}

// ---------------------------------------------------------------------------
// addExplosion
// ---------------------------------------------------------------------------

void Game::addExplosion(float x, float y, float maxRadius, uint16_t color) {
    for (auto& explosion : explosions_) {
        if (explosion.active) continue;
        explosion.active = true;
        explosion.x = x;
        explosion.y = y;
        explosion.age = 0;
        explosion.duration = 0.55f + maxRadius / 120.0f;
        explosion.maxRadius = maxRadius;
        explosion.color = color;
        explosion.big = maxRadius >= 30.0f;
        return;
    }
}

// ---------------------------------------------------------------------------
// updateParticles
// ---------------------------------------------------------------------------

void Game::updateParticles(float dt) {
    for (auto& particle : particles_) {
        if (!particle.active) continue;
        particle.x += particle.vx * dt;
        particle.y += particle.vy * dt;
        particle.vx *= 0.985f;
        particle.vy *= 0.985f;
        particle.life -= dt;
        if (particle.life <= 0) {
            particle.active = false;
        }
    }
}

// ---------------------------------------------------------------------------
// updateFloatingTexts
// ---------------------------------------------------------------------------

void Game::updateFloatingTexts(float dt) {
    for (auto& text : floatingTexts_) {
        if (!text.active) continue;
        text.y -= 22.0f * dt;
        text.timer -= dt;
        if (text.timer <= 0) {
            text.active = false;
        }
    }
}

// ---------------------------------------------------------------------------
// addFloatingText
// ---------------------------------------------------------------------------

void Game::addFloatingText(float x, float y, const char* text, uint16_t color) {
    for (auto& floating : floatingTexts_) {
        if (floating.active) continue;
        floating.active = true;
        floating.x = x;
        floating.y = y;
        floating.timer = 0.9f;
        floating.color = color;
        std::snprintf(floating.text, sizeof(floating.text), "%.15s", text);
        return;
    }
}

// ---------------------------------------------------------------------------
// triggerShake
// ---------------------------------------------------------------------------

void Game::triggerShake(float magnitude, float duration) {
    shakeMagnitude_ = std::max(shakeMagnitude_, magnitude);
    shakeTime_ = std::max(shakeTime_, duration);
}

// ---------------------------------------------------------------------------
// triggerFlash
// ---------------------------------------------------------------------------

void Game::triggerFlash(uint16_t color, float duration) {
    if (!flashes_) {
        return;
    }
    hitFlashColor_ = color;
    hitFlash_ = std::max(hitFlash_, duration);
}

// ---------------------------------------------------------------------------
// triggerHitStop
// ---------------------------------------------------------------------------

void Game::triggerHitStop(float duration) {
    hitStop_ = std::max(hitStop_, duration);
}

// ---------------------------------------------------------------------------
// updateExplosions
// ---------------------------------------------------------------------------

void Game::updateExplosions(float dt) {
    for (auto& explosion : explosions_) {
        if (!explosion.active) continue;
        explosion.age += dt;
        if (explosion.age >= explosion.duration) {
            explosion.active = false;
        }
    }
}

// ---------------------------------------------------------------------------
// setBanner
// ---------------------------------------------------------------------------

void Game::setBanner(const char* text, float seconds, uint16_t color, BannerStyle style) {
    std::snprintf(banner_, sizeof(banner_), "%s", text);
    bannerTimer_ = seconds;
    bannerDuration_ = seconds;
    bannerColor_ = color;
    bannerStyle_ = style;
}

// ---------------------------------------------------------------------------
// overlaps
// ---------------------------------------------------------------------------

bool Game::overlaps(float ax, float ay, float aw, float ah, float bx, float by, float bw, float bh) {
    return ax < bx + bw && ax + aw > bx && ay < by + bh && ay + ah > by;
}
