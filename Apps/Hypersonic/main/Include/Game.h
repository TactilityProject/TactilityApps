#pragma once

#include "Audio.h"
#include "Input.h"
#include "Sprites.h"

#include <gfx/Target.h>

#include <cstdint>
#include <memory>

/**
 * The whole game: title/controls/pause/game-over screens, the wave director, the boss, power-ups
 * and the HUD. The class owns fixed pools; rendering is a single immediate-mode pass over them.
 */
class Game {
public:
    Game(gfx::Target& target, Audio& audio);

    void update(float dt, const GameInput& input);
    void render();

    /** The menu asked to close the app. main() polls this after update(). */
    bool quitRequested() const { return quitRequested_; }

    /** False when a required runtime asset (currently the sprite atlas) could not be built. */
    bool valid() const { return valid_; }

    /** Persists a score reached during a run that was exited before game over. */
    void saveOnExit();

    /** Whether the FPS counter/settings diagnostics are enabled. */
    bool showFps() const { return showFps_; }

    /** Rendered frames per second, refreshed twice a second while the counter is enabled. */
    int fps() const { return fps_; }

private:
    static constexpr int MAX_BULLETS = 80;
    static constexpr int MAX_ENEMY_BULLETS = 96;
    static constexpr int MAX_ENEMIES = 24;
    static constexpr int MAX_PARTICLES = 160;
    static constexpr int MAX_POWERUPS = 8;
    static constexpr int MAX_EXPLOSIONS = 20;
    static constexpr int MAX_FLOATING_TEXTS = 16;
    static constexpr int STAR_COUNT = 110;

    static constexpr int MAX_POWER_LEVEL = 3;
    static constexpr int MAX_LIVES = 6;
    static constexpr int MAX_BOMBS = 5;
    static constexpr int LOADOUT_SLOTS = 7;
    static constexpr int TUNNEL_ITEMS = 6;

    enum class Screen { Title, ShipSelect, StageSelect, Settings, Controls, Playing, Paused, GameOver, Victory };
    enum class MenuRow { Start, StageSelect, Settings, Quit, Count };
    enum class ShipRow { Kite, Lumen, Bulwark, Launch, Back, Count };
    enum class PauseRow { Resume, Restart, Settings, Quit, Count };
    enum class SettingsRow { Sound, Difficulty, Mode, ShowFps, Scanlines, FlashFx, Controls, Back, Count };
    enum class OverRow { Retry, Title, Count };
    enum class Flow { StageIntro, Waves, Hazard, BossWarning, Boss, SectorClear, Tunnel };
    /** Hud banners replace the centre label of the top rail, so they never cover the playfield. */
    enum class BannerStyle : uint8_t { Large, Hud };
    enum class EnemyType : uint8_t { Drone, Darter, Fighter, Gunner, Asteroid };
    enum class EnemyMotion : uint8_t { Default, Spiral, Orbit, Snake, Dive, FigureEight };
    enum class HazardType : uint8_t { AsteroidStorm, MeteorGates, VolcanicPlumes, IonStorm, TrenchRun };

    enum class WaveKind : uint8_t {
        DroneLine,
        DroneSine,
        DarterVee,
        FighterPair,
        GunnerEscort,
        AsteroidField,
        AsteroidSweep,
        DronePincer,
        FighterEscort,
        GunnerNest,
        SpiralDrone,
        OrbitRing,
        SnakeChain,
        DiveWing,
        FigureEight,
        Count,
    };
    enum class PowerUpType : uint8_t { Power, Shield, Bomb, Life, Token, Count };
    enum class BossState : uint8_t { Inactive, Entering, Fighting, Dying };
    enum class BossPattern : uint8_t { SableWarden, PrismLattice, BroodCarrier, TempestNode, NullSovereign, Count };
    enum class LoadoutSlot : uint8_t { Speed, Guns, Side, Homing, Plasma, Laser, Stealth, Count };
    enum class BulletKind : uint8_t { Normal, Side, Homing, Plasma, Laser };

    struct Rect {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;

        bool contains(float px, float py) const {
            return px >= x && py >= y && px < x + w && py < y + h;
        }
    };

    struct Bullet {
        bool active = false;
        float x = 0;
        float y = 0;
        float vx = 0;
        float vy = 0;
        int damage = 1;
        bool bossShot = false;
        BulletKind kind = BulletKind::Normal;
        int pierce = 0;
        bool homing = false;
    };

    struct Enemy {
        bool active = false;
        EnemyType type = EnemyType::Drone;
        EnemyMotion motion = EnemyMotion::Default;
        float x = 0;
        float y = 0;
        float baseY = 0;
        float vx = 0;
        float vy = 0;
        float phase = 0;
        float phaseSpeed = 0.45f;
        float settleX = 0;
        float fireTimer = 0;
        float hitFlash = 0;
        float anchorX = 0;
        float anchorY = 0;
        float radius = 0;
        float radiusSpeed = 0;
        float angularSpeed = 0;
        float groupPhase = 0;
        float age = 0;
        int hp = 1;
        int maxHp = 1;
        int score = 100;
        uint8_t frame = 0;
        bool hazard = false;
    };

    struct PowerUp {
        bool active = false;
        PowerUpType type = PowerUpType::Power;
        float x = 0;
        float y = 0;
        float vx = 0;
        float phase = 0;
        float age = 0;
    };

    struct Particle {
        bool active = false;
        float x = 0;
        float y = 0;
        float vx = 0;
        float vy = 0;
        float life = 0;
        float maxLife = 1;
        uint16_t color = 0xFFFF;
    };

    struct Explosion {
        bool active = false;
        float x = 0;
        float y = 0;
        float age = 0;
        float duration = 0.6f;
        float maxRadius = 20;
        uint16_t color = 0xFD20;
        bool big = false;
    };

    struct FloatingText {
        bool active = false;
        float x = 0;
        float y = 0;
        float timer = 0;
        uint16_t color = 0xFFFF;
        char text[16] {};
    };

    struct Star {
        float x = 0;
        float y = 0;
        float speed = 0;
        uint8_t size = 1;
        uint16_t color = 0xFFFF;
    };

    struct Wave {
        bool active = false;
        WaveKind kind = WaveKind::DroneLine;
        int total = 0;
        int spawned = 0;
        float timer = 0;
        float interval = 0.4f;
        float baseY = 0;
    };

    struct Boss {
        BossState state = BossState::Inactive;
        BossPattern pattern = BossPattern::SableWarden;
        float x = 0;
        float y = 0;
        float targetX = 0;
        float movePhase = 0;
        float attackTimer = 0;
        float minionTimer = 0;
        float missileTimer = 0;
        float flash = 0;
        float deathTimer = 0;
        float effectTimer = 0;
        float beamTimer = 0;
        float beamYs[5] = {};
        float beamBaseYs[5] = {};
        bool beamHits[5] = {};
        float beamSweepPhase = 0;
        int beamCount = 0;
        int beamState = 0; // 0 none, 1 warning, 2 firing
        int hp = 0;
        int maxHp = 1;
        int phase = 0;
        int burst = 0;
    };

    gfx::Target& target_;
    Audio& audio_;
    SpriteSheet sprites_;
    std::unique_ptr<gfx::Canvas> background_;
    std::unique_ptr<gfx::Canvas> backgroundBase_;
    std::unique_ptr<gfx::Canvas> frozenWorld_;

    int width_ = 0;
    int height_ = 0;

    Screen screen_ = Screen::Title;
    bool valid_ = true;
    float time_ = 0;
    float screenAge_ = 1.0f;
    Screen lastScreen_ = Screen::Title;
    bool quitRequested_ = false;

    int menuRow_ = 0;
    Rect menuRects_[static_cast<int>(MenuRow::Count)] {};
    bool shipFocus_ = true;
    int shipAction_ = 0;
    Rect shipRects_[static_cast<int>(ShipRow::Count)] {};
    Rect shipPanel_ {};
    int stageSelect_ = 0;
    int stageCursor_ = 0;
    Rect stageRects_[5] {};
    Rect stageShipRect_ {};
    Rect stageLaunchRect_ {};
    Rect stageBackRect_ {};
    Rect stagePanel_ {};
    int pauseRow_ = 0;
    Rect pauseRects_[static_cast<int>(PauseRow::Count)] {};
    int settingsRow_ = 0;
    Rect settingsRects_[static_cast<int>(SettingsRow::Count)] {};
    bool settingsFromPause_ = false;
    int overRow_ = 0;
    Rect overRects_[static_cast<int>(OverRow::Count)] {};
    Rect backRect_ {};
    Rect pausePanel_ {};
    Rect settingsPanel_ {};
    Rect overPanel_ {};
    Rect controlsPanel_ {};

    bool scanlines_ = true;
    bool showFps_ = false;
    bool flashes_ = true;
    int audioMode_ = 0; // 0 = music + SFX, 1 = SFX only, 2 = off
    bool touchControls_ = false;
    bool touchHintShown_ = false;
    float touchHintTimer_ = 0;
    bool joystickPresent_ = false;
    int difficulty_ = 1;
    int fps_ = 0;
    int fpsFrames_ = 0;
    uint64_t fpsLastUs_ = 0;
    int highScore_ = 0;
    bool newHighScore_ = false;
    bool endlessMode_ = false;
    int endlessLoop_ = 0;
    int savedShip_ = 1;
    bool godMode_ = false;
    int cheatTaps_ = 0;
    float cheatTapLast_ = -10.0f;
    Rect cheatRect_ {};

    // Player / run
    int selectedShip_ = 1;
    float shipSpeedScale_ = 1.0f;
    float shipHitboxScale_ = 1.0f;
    int shipGunTier_ = 1;
    int shipExtraLives_ = 0;
    float playerX_ = 0;
    float playerY_ = 0;
    int lives_ = 3;
    int bombs_ = 2;
    int score_ = 0;
    int sector_ = 1;
    uint8_t loadout_[LOADOUT_SLOTS] = {};
    int loadoutCursor_ = 0;
    int activePrimary_ = static_cast<int>(LoadoutSlot::Guns);
    int tokenCount_ = 0;
    float sideTimer_ = 0;
    float homingTimer_ = 0;
    float plasmaTimer_ = 0;
    float laserTimer_ = 0;
    float laserBeamTimer_ = 0;
    float laserDamageTimer_ = 0;
    float laserSfxTimer_ = 0;
    float stealthTimer_ = 0;
    bool shield_ = false;
    float shieldTime_ = 0;
    float invulnerable_ = 0;
    float fireTimer_ = 0;
    float respawnTimer_ = 0;
    bool respawnRestartBeat_ = false;
    float gameOverDelay_ = 0;
    float victoryDelay_ = 0;
    float bombFlash_ = 0;
    float hitFlash_ = 0;
    uint16_t hitFlashColor_ = 0xFFFF;
    float hitStop_ = 0;
    float shakeTime_ = 0;
    float shakeMagnitude_ = 0;
    float shakePhase_ = 0;
    int shakeX_ = 0;
    int shakeY_ = 0;
    int bossPhaseSeen_ = -1;
    float runTime_ = 0;
    int runKills_ = 0;
    int runStagesCleared_ = 0;
    int runBombsUsed_ = 0;
    float screenFade_ = 0;

    // Flow
    Flow flow_ = Flow::StageIntro;
    int beatIndex_ = 0;
    int waveIndex_ = 0;
    float stageIntroTimer_ = 0;
    float interWaveTimer_ = 0;
    float hazardTimer_ = 0;
    float hazardSpawnTimer_ = 0;
    HazardType hazardType_ = HazardType::AsteroidStorm;
    float hazardBeamY_ = 0;
    int hazardBeamState_ = 0;
    float hazardBeamTimer_ = 0;
    float hazardPlumeX_ = 0;
    int hazardPlumeState_ = 0;
    float hazardPlumeTimer_ = 0;
    float hazardBoltX_ = 0;
    int hazardBoltState_ = 0;
    float hazardBoltTimer_ = 0;
    float hazardWindPhase_ = 0;
    bool waveEscaped_ = false;
    float lastKillX_ = 0;
    float lastKillY_ = 0;
    bool bossSupplyGranted_ = false;
    float bossWarningTimer_ = 0;
    float sectorClearTimer_ = 0;

    // Bonus tunnel
    float tunnelTimer_ = 0;
    float tunnelSpawnTimer_ = 0;
    float tunnelPhase_ = 0;
    float tunnelTop_ = 0;
    float tunnelBottom_ = 0;
    float tunnelScrapeCooldown_ = 0;
    float tunnelScrapeSlow_ = 0;
    int tunnelItems_ = 0;
    int tunnelItemsSpawned_ = 0;

    Wave wave_ {};
    Boss boss_ {};
    char banner_[32] {};
    float bannerTimer_ = 0;
    float bannerDuration_ = 0;
    uint16_t bannerColor_ = 0xFFFF;
    BannerStyle bannerStyle_ = BannerStyle::Large;

    Bullet bullets_[MAX_BULLETS] {};
    Bullet enemyBullets_[MAX_ENEMY_BULLETS] {};
    Enemy enemies_[MAX_ENEMIES] {};
    PowerUp powerups_[MAX_POWERUPS] {};
    Particle particles_[MAX_PARTICLES] {};
    Explosion explosions_[MAX_EXPLOSIONS] {};
    FloatingText floatingTexts_[MAX_FLOATING_TEXTS] {};
    Star stars_[STAR_COUNT] {};

    // Update: screens
    void updateTitle(const GameInput& input);
    void updateShipSelect(const GameInput& input);
    void updateStageSelect(const GameInput& input);
    void updateSettings(const GameInput& input);
    void updateControls(const GameInput& input);
    void updatePaused(const GameInput& input);
    void updateGameOver(float dt, const GameInput& input);
    void updateVictory(float dt, const GameInput& input);
    void toggleGodMode();
    void activateMenuRow(int row);
    void activateShipRow(int row);
    void activatePauseRow(int row);
    void activateSettingsRow(int row);
    void changeSetting(int row, int direction);
    void activateOverRow(int row);
    void cycleAudioMode(int direction);
    void applyAudioMode();
    const char* audioModeName() const;
    const char* settingsValue(int row) const;
    void updateFps();
    const char* difficultyName() const;
    float difficultyHealthScale() const;
    float difficultySpawnScale() const;
    float difficultyFireScale() const;
    float difficultyBossHealthScale() const;
    float difficultyBossRate() const;
    float difficultyBaseLives() const;
    float difficultyBossPowerScale() const;

    // Update: play
    void updatePlaying(float dt, const GameInput& input);
    void updateStars(float dt);
    void updatePlayer(float dt, const GameInput& input);
    void updateBullets(float dt);
    void updateEnemies(float dt);
    void updateWave(float dt);
    void updateBoss(float dt);
    void updatePowerUps(float dt);
    void updateParticles(float dt);
    void updateFloatingTexts(float dt);
    void addFloatingText(float x, float y, const char* text, uint16_t color);
    void triggerShake(float magnitude, float duration);
    void triggerFlash(uint16_t color, float duration);
    void triggerHitStop(float duration);
    void updateExplosions(float dt);

    void startGame(int startSector = 1);
    void returnToTitle();
    void showVictory();
    void nextSector();
    void playSectorMusic();
    void startBeat();
    void startWaveBeat(WaveKind kind);
    void beginBossWarning();
    void beginHazard();
    void beginTunnel();
    void updateTunnel(float dt);
    void updateTunnelGeometry(float dt);
    void spawnTunnelItem(int index);
    void scrapeTunnel();
    void beginBoss();
    void startBossDying();
    void updateHazard(float dt);
    void spawnBullet();
    void spawnBulletAt(float x, float y, float vx, float vy, BulletKind kind = BulletKind::Normal, int damage = 1, int pierce = 0);
    Bullet* allocBullet();
    void spawnEnemyBullet(float x, float y, float vx, float vy, bool bossShot = false);
    void spawnAimed(float x, float y, float speed, float spread, bool bossShot = false);
    void spawnRing(float x, float y, int count, float speed);
    Enemy* spawnEnemy(EnemyType type, float x, float y, float baseY, bool hazard = false);
    void spawnWaveEnemy(WaveKind kind, int index, int total, float baseY);
    void destroyEnemy(Enemy& enemy);
    void spawnPowerUp(float x, float y);
    void spawnToken(float x, float y);
    void applyPowerUp(PowerUpType type);
    void spendToken(int slot);
    void advanceLoadoutCursor();
    bool isPrimarySlot(int slot) const;
    void downgradeLoadout();
    int loadoutPower() const;
    int highestPrimaryPower() const;
    float playerCollisionW() const { return 12.0f * shipHitboxScale_; }
    float playerCollisionH() const { return 10.0f * shipHitboxScale_; }
    int loadoutMax(LoadoutSlot slot) const;
    void hitPlayer();
    void activateBomb();
    void addParticle(float x, float y, float vx, float vy, float life, uint16_t color);
    void addExplosion(float x, float y, float maxRadius, uint16_t color);
    void setBanner(const char* text, float seconds, uint16_t color, BannerStyle style = BannerStyle::Large);

    // Draw
    void draw(gfx::Surface& surface) const;
    void drawBackground(gfx::Surface& surface) const;
    void drawStars(gfx::Surface& surface) const;
    void drawWorld(gfx::Surface& surface) const;
    void drawEnemies(gfx::Surface& surface) const;
    void drawBoss(gfx::Surface& surface) const;
    void drawBullets(gfx::Surface& surface) const;
    void drawPowerUps(gfx::Surface& surface) const;
    void drawPlayer(gfx::Surface& surface) const;
    void drawParticles(gfx::Surface& surface) const;
    void drawFloatingTexts(gfx::Surface& surface) const;
    void drawExplosions(gfx::Surface& surface) const;
    void drawHud(gfx::Surface& surface) const;
    void drawLoadoutBar(gfx::Surface& surface) const;
    void drawBanner(gfx::Surface& surface) const;
    void drawHudBanner(gfx::Surface& surface) const;
    void drawTunnelWalls(gfx::Surface& surface) const;
    void drawHazardBeams(gfx::Surface& surface) const;
    void drawHazardPlumes(gfx::Surface& surface) const;
    void drawHazardStorm(gfx::Surface& surface) const;
    void drawStageProps(gfx::Surface& surface) const;
    void drawStageIntro(gfx::Surface& surface) const;
    void drawTitle(gfx::Surface& surface) const;
    void drawShipSelect(gfx::Surface& surface) const;
    void drawStageSelect(gfx::Surface& surface) const;
    void drawSettings(gfx::Surface& surface) const;
    void drawControls(gfx::Surface& surface) const;
    void drawPaused(gfx::Surface& surface) const;
    void drawGameOver(gfx::Surface& surface) const;
    void drawVictory(gfx::Surface& surface) const;

    void drawPanel(gfx::Surface& surface, int x, int y, int w, int h, uint16_t border) const;
    void drawPanelHeader(gfx::Surface& surface, const Rect& panel, const char* title, uint16_t accent) const;
    void drawTextCentered(gfx::Surface& surface, int y, const char* text, const gfx::Font& font, uint16_t color, uint8_t scale = 1) const;
    void drawTextShadowed(gfx::Surface& surface, int x, int y, const char* text, const gfx::Font& font, uint16_t color, uint8_t scale = 1) const;
    void drawMenuRow(gfx::Surface& surface, const Rect& rect, const char* label, bool selected, const char* value) const;
    void drawInfoRow(gfx::Surface& surface, const Rect& rect, const char* label, const char* value, uint16_t valueColor) const;
    SpriteId shipSprite(int index) const;
    SpriteId playerSprite() const;

    // Layout and settings
    void layoutMenus();
    void applyShipStats(int index);
    void retintBackground();
    void captureFrozenWorld();
    bool drawFrozenWorld(gfx::Surface& surface) const;
    void loadSettings();
    void saveSettings();
    const char* stageName() const;

    static bool overlaps(float ax, float ay, float aw, float ah, float bx, float by, float bw, float bh);
    static void enemyHitbox(const Enemy& enemy, float& w, float& h);
    bool enemyTargetable(const Enemy& enemy) const;
};
