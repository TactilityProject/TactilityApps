#pragma once

#include <gfx/Canvas.h>
#include <gfx/Surface.h>

#include <cstdint>
#include <memory>

/** Every frame in the runtime atlas. Keep this in sync with Sprites.cpp's name table. */
enum class SpriteId : uint8_t {
    Player,
    PlayerKite,
    PlayerBulwark,
    Flame1,
    Flame2,
    Drone,
    Darter,
    Fighter,
    Gunner,
    Asteroid1,
    Asteroid2,
    Meteor,
    Boss,
    BossLaser,
    BossMissile,
    BossStorm,
    BossNull,
    PlayerBullet,
    EnemyBullet,
    BossBullet,
    CapsulePower,
    CapsuleShield,
    CapsuleBomb,
    CapsuleLife,
    BombIcon,
    Explosion1,
    Explosion2,
    Explosion3,
    Explosion4,
    ExplosionBig1,
    ExplosionBig2,
    ExplosionBig3,
    ExplosionBig4,
    Count,
};

/**
 * Loads the game's sprite atlas from the app's assets at runtime.
 *
 * `assets/art/hypersonic-atlas.tga` holds the pixels; `hypersonic-atlas.txt` maps the frame names to atlas
 * rectangles. The art is a 32-bit TGA so it can be edited in any image editor and regenerated with
 * `tools/make_atlas.py`. The runtime keeps one RGB565 Canvas and blits colour-keyed frames from it.
 */
class SpriteSheet {
public:
    /** Colour key for transparent pixels. Not used by the art itself. */
    static constexpr uint16_t TRANSPARENT = 0xF81F;

    bool build();

    bool valid() const { return canvas_ != nullptr && canvas_->valid(); }

    void draw(gfx::Surface& surface, SpriteId id, int centreX, int centreY) const;
    void drawAt(gfx::Surface& surface, SpriteId id, int x, int y) const;

    int width(SpriteId id) const;
    int height(SpriteId id) const;

private:
    struct Frame {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
    };

    std::unique_ptr<gfx::Canvas> canvas_;
    Frame frames_[static_cast<int>(SpriteId::Count)] {};

    bool loadFrames();
};
