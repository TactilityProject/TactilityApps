#include "Game.h"
#include "GameUtil.h"
#include "AppInfo.h"

#include <app/paths.h>
#include <gfx/Tga.h>
#include <tactility/preferences.h>

// ---------------------------------------------------------------------------
// Game
// ---------------------------------------------------------------------------

Game::Game(gfx::Target& target, Audio& audio) : target_(target), audio_(audio) {
    width_ = target.info().frameWidth;
    height_ = target.info().frameHeight;
    if (width_ <= 0 || height_ <= 0) {
        width_ = 320;
        height_ = 180;
    }

    if (!sprites_.build()) {
        LOG_E(TAG, "Could not build the sprite atlas");
        valid_ = false;
    }

    char backgroundPath[256];
    if (app_paths_get_assets_path(HYPERSONIC_APP_ID, "art/background.tga", backgroundPath, sizeof(backgroundPath)) == ERROR_NONE) {
        background_ = gfx::loadTgaFile(backgroundPath);
    }
    if (background_ == nullptr) {
        LOG_W(TAG, "Could not load the parallax background");
    } else if (background_->height() != height_) {
        auto scaled = scaleBackground(*background_, height_);
        if (scaled != nullptr) {
            background_ = std::move(scaled);
        } else {
            LOG_W(TAG, "Could not scale the parallax background to %dx%d", width_, height_);
        }
    }
    if (background_ != nullptr && background_->valid()) {
        backgroundBase_ = std::move(background_);
        retintBackground();
    }

    for (auto& star : stars_) {
        star.x = random01() * width_;
        star.y = random01() * height_;
        const int layer = static_cast<int>(random01() * 3.0f);
        star.speed = 16.0f + layer * 30.0f;
        star.size = layer == 2 ? 2 : 1;
        star.color = layer == 0 ? 0x3186 : (layer == 1 ? 0x7BEF : 0xFFFF);
    }

    loadSettings();
    layoutMenus();
    applyAudioMode();
    audio_.setMusic(Audio::Music::Title);
}

// ---------------------------------------------------------------------------
// update
// ---------------------------------------------------------------------------

void Game::update(float dt, const GameInput& input) {
    if (dt > 0.05f) {
        dt = 0.05f;
    }
    joystickPresent_ = input.stickPresent;
    time_ += dt;
    if (input.cheatToggle) {
        toggleGodMode();
    }
    if (screen_ != lastScreen_) {
        lastScreen_ = screen_;
        screenAge_ = 0;
    } else {
        screenAge_ += dt;
    }
    if (touchHintTimer_ > 0) {
        touchHintTimer_ -= dt;
    }

    if (shakeTime_ > 0) {
        shakeTime_ -= dt;
        shakePhase_ += dt;
        const float amount = shakeMagnitude_ * std::min(1.0f, shakeTime_ / 0.25f);
        shakeX_ = static_cast<int>(triangle(shakePhase_ * 47.0f) * amount);
        shakeY_ = static_cast<int>(triangle(shakePhase_ * 61.0f) * amount);
    } else {
        shakeX_ = 0;
        shakeY_ = 0;
        shakeMagnitude_ = 0;
    }
    if (hitFlash_ > 0) {
        hitFlash_ -= dt;
    }
    updateFloatingTexts(dt);

    // Pause is an edge input, so consume it before hit-stop can swallow the frame.
    if (screen_ == Screen::Playing) {
        const Rect pauseButton { width_ - 42, 0, 42, 26 };
        if (input.pause || (input.tap && pauseButton.contains(input.tapX, input.tapY))) {
            screen_ = Screen::Paused;
            pauseRow_ = 0;
            captureFrozenWorld();
            audio_.play(Audio::Sfx::MenuSelect);
            return;
        }
    }

    if (hitStop_ > 0) {
        hitStop_ -= dt;
        if (screen_ == Screen::Playing) {
            return;
        }
    }

    switch (screen_) {
        case Screen::Title:
            updateStars(dt);
            updateTitle(input);
            break;
        case Screen::ShipSelect:
            updateStars(dt);
            updateShipSelect(input);
            break;
        case Screen::StageSelect:
            updateStars(dt);
            updateStageSelect(input);
            break;
        case Screen::Settings:
            updateStars(dt);
            updateSettings(input);
            break;
        case Screen::Controls:
            updateStars(dt);
            updateControls(input);
            break;
        case Screen::Playing:
            updatePlaying(dt, input);
            break;
        case Screen::Paused:
            updatePaused(input);
            break;
        case Screen::GameOver:
            updateStars(dt);
            updateParticles(dt);
            updateExplosions(dt);
            if (bombFlash_ > 0) bombFlash_ -= dt;
            updateGameOver(dt, input);
            break;
        case Screen::Victory:
            updateStars(dt);
            updateVictory(dt, input);
            break;
    }
}

// ---------------------------------------------------------------------------
// updateFps
// ---------------------------------------------------------------------------

void Game::updateFps() {
    if (!showFps_) {
        fpsLastUs_ = 0;
        fpsFrames_ = 0;
        return;
    }
    const uint64_t now = get_micros_since_boot();
    if (fpsLastUs_ == 0) {
        fpsLastUs_ = now;
        return;
    }
    fpsFrames_++;
    const uint64_t elapsed = now - fpsLastUs_;
    if (elapsed >= 500000) {
        fps_ = static_cast<int>((static_cast<uint64_t>(fpsFrames_) * 1000000) / elapsed);
        fpsFrames_ = 0;
        fpsLastUs_ = now;
    }
}

// ---------------------------------------------------------------------------
// returnToTitle
// ---------------------------------------------------------------------------

void Game::returnToTitle() {
    saveOnExit();
    frozenWorld_.reset();
    screenFade_ = 0;
    screen_ = Screen::Title;
    menuRow_ = 0;
    sector_ = 1;
    retintBackground();
    audio_.setMusic(Audio::Music::Title);
}

// ---------------------------------------------------------------------------
// saveOnExit
// ---------------------------------------------------------------------------

void Game::saveOnExit() {
    if (score_ > highScore_) {
        highScore_ = score_;
        saveSettings();
    }
}

// ---------------------------------------------------------------------------
// startGame
// ---------------------------------------------------------------------------

void Game::startGame(int startSector) {
    saveOnExit();
    applyShipStats(selectedShip_);
    frozenWorld_.reset();
    score_ = 0;
    endlessLoop_ = 0;
    runTime_ = 0;
    runKills_ = 0;
    runStagesCleared_ = 0;
    runBombsUsed_ = 0;
    screenFade_ = 0;
    lives_ = std::min(MAX_LIVES, static_cast<int>(difficultyBaseLives()) + shipExtraLives_);
    bombs_ = 2;
    sector_ = std::clamp(startSector, 1, 5);
    retintBackground();
    for (auto& tier : loadout_) tier = 0;
    loadout_[static_cast<int>(LoadoutSlot::Guns)] = static_cast<uint8_t>(shipGunTier_);
    loadoutCursor_ = 0;
    activePrimary_ = static_cast<int>(LoadoutSlot::Guns);
    tokenCount_ = 0;
    sideTimer_ = 0;
    homingTimer_ = 0;
    plasmaTimer_ = 0;
    laserTimer_ = 0;
    laserBeamTimer_ = 0;
    laserDamageTimer_ = 0;
    laserSfxTimer_ = 0;
    stealthTimer_ = 0;
    shield_ = false;
    shieldTime_ = 0;
    invulnerable_ = 2.2f;
    fireTimer_ = 0;
    respawnTimer_ = 0;
    respawnRestartBeat_ = false;
    gameOverDelay_ = 0;
    bombFlash_ = 0;
    touchHintShown_ = false;
    touchHintTimer_ = 0;
    hitFlash_ = 0;
    hitStop_ = 0;
    shakeTime_ = 0;
    shakeMagnitude_ = 0;
    shakeX_ = 0;
    shakeY_ = 0;
    bossPhaseSeen_ = -1;
    newHighScore_ = false;
    playerX_ = width_ * 0.18f;
    playerY_ = height_ * 0.5f;

    flow_ = Flow::StageIntro;
    beatIndex_ = 0;
    waveIndex_ = 0;
    stageIntroTimer_ = 2.4f;
    interWaveTimer_ = 0;
    hazardTimer_ = 0;
    hazardSpawnTimer_ = 0;
    hazardType_ = HazardType::AsteroidStorm;
    hazardBeamY_ = 0;
    hazardBeamState_ = 0;
    hazardBeamTimer_ = 0;
    hazardPlumeX_ = 0;
    hazardPlumeState_ = 0;
    hazardPlumeTimer_ = 0;
    hazardBoltX_ = 0;
    hazardBoltState_ = 0;
    hazardBoltTimer_ = 0;
    hazardWindPhase_ = 0;
    waveEscaped_ = false;
    bossSupplyGranted_ = false;
    bossWarningTimer_ = 0;
    sectorClearTimer_ = 0;
    tunnelTimer_ = 0;
    tunnelSpawnTimer_ = 0;
    tunnelPhase_ = 0;
    tunnelTop_ = 0;
    tunnelBottom_ = 0;
    tunnelScrapeCooldown_ = 0;
    tunnelScrapeSlow_ = 0;
    tunnelItems_ = 0;
    tunnelItemsSpawned_ = 0;
    wave_ = {};
    boss_ = {};
    bannerTimer_ = 0;

    for (auto& bullet : bullets_) bullet = {};
    for (auto& bullet : enemyBullets_) bullet = {};
    for (auto& enemy : enemies_) enemy = {};
    for (auto& powerup : powerups_) powerup = {};
    for (auto& particle : particles_) particle = {};
    for (auto& explosion : explosions_) explosion = {};
    for (auto& text : floatingTexts_) text = {};

    screen_ = Screen::Playing;
    if (selectedShip_ != savedShip_) {
        savedShip_ = selectedShip_;
        saveSettings();
    }
    applyAudioMode();
    playSectorMusic();
}

// ---------------------------------------------------------------------------
// playSectorMusic
// ---------------------------------------------------------------------------

void Game::playSectorMusic() {
    Audio::Music music = Audio::Music::Sector1;
    switch ((sector_ - 1) % 5) {
        case 0: music = Audio::Music::Sector1; break;
        case 1: music = Audio::Music::Sector2; break;
        case 2: music = Audio::Music::Sector3; break;
        case 3: music = Audio::Music::Sector4; break;
        default: music = Audio::Music::Sector5; break;
    }
    audio_.setMusic(music);
}

// ---------------------------------------------------------------------------
// nextSector
// ---------------------------------------------------------------------------

void Game::nextSector() {
    if (endlessMode_ && sector_ >= 5) {
        endlessLoop_++;
        sector_ = 1;
    } else {
        sector_++;
    }
    retintBackground();
    screenFade_ = 0;
    beatIndex_ = 0;
    waveIndex_ = 0;
    flow_ = Flow::StageIntro;
    stageIntroTimer_ = 2.2f;
    wave_ = {};
    boss_ = {};
    interWaveTimer_ = 0;
    hazardTimer_ = 0;
    hazardSpawnTimer_ = 0;
    hazardType_ = HazardType::AsteroidStorm;
    hazardBeamY_ = 0;
    hazardBeamState_ = 0;
    hazardBeamTimer_ = 0;
    hazardPlumeX_ = 0;
    hazardPlumeState_ = 0;
    hazardPlumeTimer_ = 0;
    hazardBoltX_ = 0;
    hazardBoltState_ = 0;
    hazardBoltTimer_ = 0;
    hazardWindPhase_ = 0;
    waveEscaped_ = false;
    bossSupplyGranted_ = false;
    laserBeamTimer_ = 0;
    laserDamageTimer_ = 0;
    tunnelTimer_ = 0;
    tunnelItems_ = 0;
    tunnelItemsSpawned_ = 0;
    tunnelScrapeCooldown_ = 0;
    tunnelScrapeSlow_ = 0;
    if ((sector_ % 3) == 0 && lives_ < MAX_LIVES) {
        lives_++;
    }
    for (auto& bullet : bullets_) bullet = {};
    for (auto& bullet : enemyBullets_) bullet = {};
    for (auto& enemy : enemies_) enemy = {};
    for (auto& powerup : powerups_) powerup = {};
    invulnerable_ = std::max(invulnerable_, 2.2f);
    bannerTimer_ = 0;
    playSectorMusic();
}

// ---------------------------------------------------------------------------
// showVictory
// ---------------------------------------------------------------------------

void Game::showVictory() {
    if (score_ > highScore_) {
        highScore_ = score_;
        newHighScore_ = true;
        saveSettings();
    }
    frozenWorld_.reset();
    screenFade_ = 0;
    screen_ = Screen::Victory;
    victoryDelay_ = 1.2f;
    audio_.setMusic(Audio::Music::Title);
    audio_.play(Audio::Sfx::SectorClear);
}

// ---------------------------------------------------------------------------
// beginBoss
// ---------------------------------------------------------------------------

void Game::beginBoss() {
    boss_ = {};
    bossPhaseSeen_ = -1;
    boss_.pattern = static_cast<BossPattern>(
        (sector_ - 1) % static_cast<int>(BossPattern::Count)
    );
    boss_.beamCount = boss_.pattern == BossPattern::PrismLattice
        ? 3
        : (boss_.pattern == BossPattern::SableWarden ? 1 : 0);
    boss_.missileTimer = 2.0f;
    boss_.state = BossState::Entering;
    boss_.x = width_ + 48;
    boss_.y = height_ * 0.5f;
    boss_.targetX = width_ - 76;
    const int baseHp = 220 + sector_ * 110;
    const float powerScale = 1.0f + highestPrimaryPower() * difficultyBossPowerScale();
    boss_.maxHp = static_cast<int>(baseHp * difficultyBossHealthScale() * powerScale + 0.5f);
    boss_.hp = boss_.maxHp;
    boss_.attackTimer = 1.4f;
    boss_.minionTimer = 5.0f;
    flow_ = Flow::Boss;
    audio_.setMusic(Audio::Music::Boss);
}

// ---------------------------------------------------------------------------
// startBossDying
// ---------------------------------------------------------------------------

void Game::startBossDying() {
    boss_.state = BossState::Dying;
    boss_.deathTimer = 2.6f;
    boss_.effectTimer = 0;
    boss_.beamState = 0;
    for (auto& bullet : enemyBullets_) bullet = {};
    for (auto& enemy : enemies_) enemy = {};
    audio_.play(Audio::Sfx::BossDown);
    addExplosion(boss_.x, boss_.y, 56, 0xFD20);
    triggerShake(5.0f, 0.5f);
    triggerFlash(0xFD20, 0.28f);
    triggerHitStop(0.08f);
}

// ---------------------------------------------------------------------------
// render
// ---------------------------------------------------------------------------

void Game::render() {
    updateFps();
    target_.render([this](gfx::Surface& surface) {
        draw(surface);
    }, gfx::Prepare::Overwrite);
}
