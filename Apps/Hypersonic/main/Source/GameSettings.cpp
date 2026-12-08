#include "Game.h"
#include "GameUtil.h"
#include "AppInfo.h"

#include <app/paths.h>
#include <tactility/preferences.h>

// ---------------------------------------------------------------------------
// loadSettings
// ---------------------------------------------------------------------------

void Game::loadSettings() {
    char path[192];
    if (app_paths_get_user_data_path(HYPERSONIC_APP_ID, "settings.properties", path, sizeof(path)) != ERROR_NONE) {
        return;
    }
    Preferences* prefs = preferences_open(path);
    if (prefs == nullptr) {
        return;
    }
    int32_t high = 0;
    if (preferences_opt_int32(prefs, PREF_HIGH_SCORE, &high) && high > 0) {
        highScore_ = static_cast<int>(high);
    }
    int32_t audioMode = 0;
    if (preferences_opt_int32(prefs, PREF_AUDIO, &audioMode)) {
        audioMode_ = clampi(static_cast<int>(audioMode), 0, 2);
    } else {
        // Migrate the old sound on/off setting.
        bool sound = true;
        if (preferences_opt_bool(prefs, PREF_SOUND, &sound)) {
            audioMode_ = sound ? 0 : 2;
        }
    }
    bool scanlines = true;
    if (preferences_opt_bool(prefs, PREF_SCANLINES, &scanlines)) {
        scanlines_ = scanlines;
    }
    bool showFps = false;
    if (preferences_opt_bool(prefs, PREF_SHOW_FPS, &showFps)) {
        showFps_ = showFps;
    }
    bool flashes = true;
    if (preferences_opt_bool(prefs, PREF_FLASHES, &flashes)) {
        flashes_ = flashes;
    }
    int32_t difficulty = 1;
    if (preferences_opt_int32(prefs, PREF_DIFFICULTY, &difficulty)) {
        difficulty_ = clampi(static_cast<int>(difficulty), 0, 2);
    }
    int32_t ship = 1;
    if (preferences_opt_int32(prefs, PREF_SHIP, &ship)) {
        selectedShip_ = clampi(static_cast<int>(ship), 0, 2);
    }
    savedShip_ = selectedShip_;
    bool endless = false;
    if (preferences_opt_bool(prefs, PREF_MODE, &endless)) {
        endlessMode_ = endless;
    }
    preferences_close(prefs);
}

// ---------------------------------------------------------------------------
// saveSettings
// ---------------------------------------------------------------------------

void Game::saveSettings() {
    char path[192];
    if (app_paths_get_user_data_path(HYPERSONIC_APP_ID, "settings.properties", path, sizeof(path)) != ERROR_NONE) {
        return;
    }
    Preferences* prefs = preferences_open(path);
    if (prefs == nullptr) {
        return;
    }
    preferences_put_int32(prefs, PREF_HIGH_SCORE, highScore_);
    preferences_put_int32(prefs, PREF_AUDIO, audioMode_);
    preferences_put_bool(prefs, PREF_SCANLINES, scanlines_);
    preferences_put_bool(prefs, PREF_SHOW_FPS, showFps_);
    preferences_put_bool(prefs, PREF_FLASHES, flashes_);
    preferences_put_int32(prefs, PREF_DIFFICULTY, difficulty_);
    preferences_put_int32(prefs, PREF_SHIP, savedShip_);
    preferences_put_bool(prefs, PREF_MODE, endlessMode_);
    preferences_close(prefs);
}

// ---------------------------------------------------------------------------
// difficultyName
// ---------------------------------------------------------------------------

const char* Game::difficultyName() const {
    switch (difficulty_) {
        case 0: return "EASY";
        case 2: return "HARD";
        default: return "NORMAL";
    }
}

// ---------------------------------------------------------------------------
// difficultyHealthScale
// ---------------------------------------------------------------------------

float Game::difficultyHealthScale() const {
    const float loopRamp = clampf(1.0f + static_cast<float>(endlessLoop_) * 0.12f, 1.0f, 2.5f);
    switch (difficulty_) {
        case 0: return 0.75f * loopRamp;
        case 2: return 1.20f * loopRamp;
        default: return 1.0f * loopRamp;
    }
}

// ---------------------------------------------------------------------------
// difficultySpawnScale
// ---------------------------------------------------------------------------

float Game::difficultySpawnScale() const {
    const float loopRamp = clampf(1.0f - static_cast<float>(endlessLoop_) * 0.04f, 0.70f, 1.0f);
    switch (difficulty_) {
        case 0: return 1.25f * loopRamp;
        case 2: return 0.85f * loopRamp;
        default: return 1.0f * loopRamp;
    }
}

// ---------------------------------------------------------------------------
// difficultyFireScale
// ---------------------------------------------------------------------------

float Game::difficultyFireScale() const {
    const float loopRamp = clampf(1.0f - static_cast<float>(endlessLoop_) * 0.04f, 0.70f, 1.0f);
    switch (difficulty_) {
        case 0: return 1.25f * loopRamp;
        case 2: return 0.82f * loopRamp;
        default: return 1.0f * loopRamp;
    }
}

// ---------------------------------------------------------------------------
// difficultyBossHealthScale
// ---------------------------------------------------------------------------

float Game::difficultyBossHealthScale() const {
    const float loopRamp = clampf(1.0f + static_cast<float>(endlessLoop_) * 0.15f, 1.0f, 3.0f);
    switch (difficulty_) {
        case 0: return 0.70f * loopRamp;
        case 2: return 1.50f * loopRamp;
        default: return 1.0f * loopRamp;
    }
}

// ---------------------------------------------------------------------------
// difficultyBossRate
// ---------------------------------------------------------------------------

float Game::difficultyBossRate() const {
    const float loopRamp = clampf(1.0f + static_cast<float>(endlessLoop_) * 0.05f, 1.0f, 1.6f);
    switch (difficulty_) {
        case 0: return 0.85f * loopRamp;
        case 2: return 1.15f * loopRamp;
        default: return 1.0f * loopRamp;
    }
}

float Game::difficultyBaseLives() const {
    switch (difficulty_) {
        case 0: return 5.0f;
        case 2: return 3.0f;
        default: return 4.0f;
    }
}

float Game::difficultyBossPowerScale() const {
    // Boss health scales modestly with the best primary tier. Easy stays forgiving; hard punishes
    // an over-upgraded run with a tankier final ship.
    switch (difficulty_) {
        case 0: return 0.02f;
        case 2: return 0.08f;
        default: return 0.05f;
    }
}

// ---------------------------------------------------------------------------
// cycleAudioMode
// ---------------------------------------------------------------------------

void Game::cycleAudioMode(int direction) {
    audioMode_ = (audioMode_ + (direction > 0 ? 1 : 2)) % 3;
    applyAudioMode();
    saveSettings();
}

// ---------------------------------------------------------------------------
// applyAudioMode
// ---------------------------------------------------------------------------

void Game::applyAudioMode() {
    audio_.setMusicEnabled(audioMode_ == 0);
    audio_.setSfxEnabled(audioMode_ != 2);
}

// ---------------------------------------------------------------------------
// audioModeName
// ---------------------------------------------------------------------------

const char* Game::audioModeName() const {
    switch (audioMode_) {
        case 1: return "SFX ONLY";
        case 2: return "OFF";
        default: return "MUSIC+SFX";
    }
}

const char* Game::settingsValue(int row) const {
    switch (static_cast<SettingsRow>(row)) {
        case SettingsRow::Sound: return audioModeName();
        case SettingsRow::Difficulty: return difficultyName();
        case SettingsRow::Mode: return endlessMode_ ? "ENDLESS" : "CAMPAIGN";
        case SettingsRow::ShowFps: return showFps_ ? "ON" : "OFF";
        case SettingsRow::Scanlines: return scanlines_ ? "ON" : "OFF";
        case SettingsRow::FlashFx: return flashes_ ? "ON" : "OFF";
        default: return nullptr;
    }
}
