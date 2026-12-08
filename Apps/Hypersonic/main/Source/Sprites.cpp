#include "Sprites.h"
#include "AppInfo.h"

#include <app/paths.h>
#include <gfx/Tga.h>
#include <tactility/log.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

constexpr auto* TAG = "HypersonicSprites";

namespace {

struct NameId {
    const char* name;
    SpriteId id;
};

const NameId NAMES[] = {
    { "player", SpriteId::Player },
    { "player_kite", SpriteId::PlayerKite },
    { "player_bulwark", SpriteId::PlayerBulwark },
    { "flame1", SpriteId::Flame1 },
    { "flame2", SpriteId::Flame2 },
    { "drone", SpriteId::Drone },
    { "darter", SpriteId::Darter },
    { "fighter", SpriteId::Fighter },
    { "gunner", SpriteId::Gunner },
    { "asteroid1", SpriteId::Asteroid1 },
    { "asteroid2", SpriteId::Asteroid2 },
    { "meteor", SpriteId::Meteor },
    { "boss", SpriteId::Boss },
    { "boss_laser", SpriteId::BossLaser },
    { "boss_missile", SpriteId::BossMissile },
    { "boss_storm", SpriteId::BossStorm },
    { "boss_null", SpriteId::BossNull },
    { "player_bullet", SpriteId::PlayerBullet },
    { "enemy_bullet", SpriteId::EnemyBullet },
    { "boss_bullet", SpriteId::BossBullet },
    { "capsule_power", SpriteId::CapsulePower },
    { "capsule_shield", SpriteId::CapsuleShield },
    { "capsule_bomb", SpriteId::CapsuleBomb },
    { "capsule_life", SpriteId::CapsuleLife },
    { "bomb_icon", SpriteId::BombIcon },
    { "explosion1", SpriteId::Explosion1 },
    { "explosion2", SpriteId::Explosion2 },
    { "explosion3", SpriteId::Explosion3 },
    { "explosion4", SpriteId::Explosion4 },
    { "explosion_big1", SpriteId::ExplosionBig1 },
    { "explosion_big2", SpriteId::ExplosionBig2 },
    { "explosion_big3", SpriteId::ExplosionBig3 },
    { "explosion_big4", SpriteId::ExplosionBig4 },
};

bool readFile(const char* path, std::vector<uint8_t>& out) {
    FILE* file = fopen(path, "rb");
    if (file == nullptr) {
        return false;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return false;
    }
    const long length = ftell(file);
    if (length <= 0) {
        fclose(file);
        return false;
    }
    rewind(file);
    out.resize(static_cast<std::size_t>(length));
    const std::size_t read = fread(out.data(), 1, out.size(), file);
    fclose(file);
    return read == out.size();
}

bool readText(const char* path, std::string& out) {
    std::vector<uint8_t> data;
    if (!readFile(path, data)) {
        return false;
    }
    out.assign(reinterpret_cast<const char*>(data.data()), data.size());
    return true;
}

} // namespace

bool SpriteSheet::build() {
    char tgaPath[256];
    char mapPath[256];
    if (app_paths_get_assets_path(HYPERSONIC_APP_ID, "art/hypersonic-atlas.tga", tgaPath, sizeof(tgaPath)) != ERROR_NONE ||
        app_paths_get_assets_path(HYPERSONIC_APP_ID, "art/hypersonic-atlas.txt", mapPath, sizeof(mapPath)) != ERROR_NONE) {
        LOG_E(TAG, "Could not find the sprite assets");
        return false;
    }

    canvas_ = gfx::loadTgaFile(tgaPath, TRANSPARENT);
    if (canvas_ == nullptr || !canvas_->valid()) {
        LOG_E(TAG, "Could not decode %s", tgaPath);
        canvas_.reset();
        return false;
    }
    LOG_I(TAG, "Loaded %dx%d sprite atlas", canvas_->width(), canvas_->height());

    if (!loadFrames()) {
        return false;
    }
    return true;
}

bool SpriteSheet::loadFrames() {
    char path[256];
    if (app_paths_get_assets_path(HYPERSONIC_APP_ID, "art/hypersonic-atlas.txt", path, sizeof(path)) != ERROR_NONE) {
        return false;
    }
    std::string text;
    if (!readText(path, text)) {
        LOG_E(TAG, "Could not read %s", path);
        return false;
    }

    bool seen[static_cast<int>(SpriteId::Count)] {};
    std::size_t position = 0;
    while (position < text.size()) {
        const std::size_t end = text.find('\n', position);
        const std::string line = text.substr(position, end == std::string::npos ? std::string::npos : end - position);
        position = end == std::string::npos ? text.size() : end + 1;

        if (line.empty() || line[0] == '#') {
            continue;
        }
        char name[32] = {};
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        if (std::sscanf(line.c_str(), "%31s %d %d %d %d", name, &x, &y, &w, &h) != 5) {
            continue;
        }

        for (const NameId& entry : NAMES) {
            if (std::strcmp(name, entry.name) != 0) {
                continue;
            }
            const int index = static_cast<int>(entry.id);
            if (canvas_ == nullptr || x < 0 || y < 0 || w <= 0 || h <= 0 ||
                x + w > canvas_->width() || y + h > canvas_->height()) {
                LOG_E(TAG, "Frame %s is outside the atlas", name);
                return false;
            }
            frames_[index] = { x, y, w, h };
            seen[index] = true;
            break;
        }
    }

    for (const NameId& entry : NAMES) {
        if (!seen[static_cast<int>(entry.id)]) {
            LOG_E(TAG, "Atlas is missing frame '%s'", entry.name);
            return false;
        }
    }
    return true;
}

void SpriteSheet::drawAt(gfx::Surface& surface, SpriteId id, int x, int y) const {
    if (!valid()) {
        return;
    }
    const Frame& frame = frames_[static_cast<int>(id)];
    if (frame.w <= 0 || frame.h <= 0) {
        return;
    }
    surface.blitTransparent(
        *canvas_->buffer(),
        frame.x,
        frame.y,
        frame.w,
        frame.h,
        x,
        y,
        TRANSPARENT
    );
}

void SpriteSheet::draw(gfx::Surface& surface, SpriteId id, int centreX, int centreY) const {
    const Frame& frame = frames_[static_cast<int>(id)];
    drawAt(surface, id, centreX - frame.w / 2, centreY - frame.h / 2);
}

int SpriteSheet::width(SpriteId id) const {
    return frames_[static_cast<int>(id)].w;
}

int SpriteSheet::height(SpriteId id) const {
    return frames_[static_cast<int>(id)].h;
}
