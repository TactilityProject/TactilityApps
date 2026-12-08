#include "Audio.h"
#include "AppInfo.h"

#include <app/paths.h>
#include <tactility/log.h>

#include <cstdio>
#include <string>
#include <vector>

constexpr auto* TAG = "HypersonicAudio";

namespace {

bool readTextFile(const char* path, std::string& out) {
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

bool loadSong(const char* asset, bleep::Song& song, const char* name) {
    char path[256];
    if (app_paths_get_assets_path(HYPERSONIC_APP_ID, asset, path, sizeof(path)) != ERROR_NONE) {
        LOG_E(TAG, "Could not find %s", asset);
        return false;
    }
    std::string text;
    if (!readTextFile(path, text)) {
        LOG_E(TAG, "Could not read %s", path);
        return false;
    }
    std::string error;
    if (!bleep::parseSong(text, song, error)) {
        LOG_E(TAG, "Could not parse %s: %s", path, error.c_str());
        return false;
    }
    LOG_I(TAG, "%s: %d bars, %d bpm", name, static_cast<int>(song.bars.size()), song.bpm);
    return true;
}

} // namespace

bool Audio::init() {
    const bool titleLoaded = loadSong("music/title.bleep", songs_[static_cast<int>(Music::Title)], "title");
    const bool sector1Loaded = loadSong("music/sector1.bleep", songs_[static_cast<int>(Music::Sector1)], "sector 1");
    const bool sector2Loaded = loadSong("music/sector2.bleep", songs_[static_cast<int>(Music::Sector2)], "sector 2");
    const bool sector3Loaded = loadSong("music/sector3.bleep", songs_[static_cast<int>(Music::Sector3)], "sector 3");
    const bool sector4Loaded = loadSong("music/sector4.bleep", songs_[static_cast<int>(Music::Sector4)], "sector 4");
    const bool sector5Loaded = loadSong("music/sector5.bleep", songs_[static_cast<int>(Music::Sector5)], "sector 5");
    const bool clearLoaded = loadSong("music/clear.bleep", songs_[static_cast<int>(Music::Clear)], "stage clear");
    const bool tunnelLoaded = loadSong("music/tunnel.bleep", songs_[static_cast<int>(Music::Tunnel)], "tunnel");
    const bool bossLoaded = loadSong("music/boss.bleep", songs_[static_cast<int>(Music::Boss)], "boss");
    songsLoaded_ = titleLoaded && sector1Loaded && sector2Loaded && sector3Loaded &&
                   sector4Loaded && sector5Loaded && clearLoaded && tunnelLoaded && bossLoaded;

    musicRequest_.store(songsLoaded_ ? &songs_[static_cast<int>(Music::Title)] : nullptr);
    musicEnabled_.store(true);
    sfxEnabled_.store(true);

    if (!output_.start(this, "hypersonic_audio")) {
        LOG_W(TAG, "No audio output; running silently");
        return false;
    }
    return true;
}

void Audio::shutdown() {
    musicEnabled_.store(false);
    sfxEnabled_.store(false);
    output_.stop();
    musicRequest_.store(nullptr);
}

void Audio::setMusic(Music music) {
    const int index = static_cast<int>(music);
    if (!songsLoaded_ || index < 0 || index >= static_cast<int>(Music::Count)) {
        return;
    }
    musicRequest_.store(&songs_[index]);
}

void Audio::setMusicEnabled(bool enabled) {
    musicEnabled_.store(enabled);
}

void Audio::setSfxEnabled(bool enabled) {
    sfxEnabled_.store(enabled);
}

void Audio::play(Sfx sfx) {
    if (sfx >= Sfx::Count) {
        return;
    }
    const uint32_t head = queueHead_.load(std::memory_order_relaxed);
    const uint32_t tail = queueTail_.load(std::memory_order_acquire);
    if (head - tail >= QUEUE_SIZE) {
        return; // Full: drop it rather than stutter.
    }
    queue_[head % QUEUE_SIZE] = static_cast<uint8_t>(sfx);
    queueHead_.store(head + 1, std::memory_order_release);
}

void Audio::startSfx(Sfx sfx) {
    const int voice = SFX_VOICE + nextSfxVoice_;
    nextSfxVoice_ = (nextSfxVoice_ + 1) % SFX_VOICES;
    using bleep::Wave;
    auto sweep = [this, voice](Wave wave, float fromHz, float toHz, int ms, int volume) {
        sfxSynth_.sweep(voice, wave, fromHz, toHz, ms, volume);
    };

    switch (sfx) {
        case Sfx::Shoot: sweep(Wave::Pulse25, 1700, 1100, 38, 700); break;
        case Sfx::EnemyHit: sweep(Wave::Pulse50, 520, 300, 55, 1300); break;
        case Sfx::Explosion: sweep(Wave::Noise, 1000, 90, 280, 2200); break;
        case Sfx::PlayerHit:
            sweep(Wave::Noise, 700, 60, 620, 2600);
            sfxSynth_.sweep(SFX_VOICE + (nextSfxVoice_ + 1) % SFX_VOICES, Wave::Triangle, 180, 40, 500, 1500);
            break;
        case Sfx::ShieldBreak: sweep(Wave::Noise, 2200, 200, 260, 2200); break;
        case Sfx::PowerUp: sweep(Wave::Pulse25, 660, 1560, 180, 1600); break;
        case Sfx::Bomb: sweep(Wave::Noise, 4200, 60, 850, 2200); break;
        case Sfx::Warning:
            // Boss siren: a rising saw on the reserved voice, with a falling triangle underneath.
            sfxSynth_.sweep(SIREN_VOICE, Wave::Saw, 220, 880, 1500, 2700);
            sfxSynth_.sweep(SFX_VOICE + nextSfxVoice_, Wave::Triangle, 880, 220, 1500, 1400);
            break;
        case Sfx::SectorClear: sweep(Wave::Pulse25, 523, 1568, 520, 1800); break;
        case Sfx::Laser:
            // A short, bright beam tick; the game repeats it while the laser is active.
            sweep(Wave::Saw, 1250, 820, 78, 850);
            sfxSynth_.sweep(SFX_VOICE + (nextSfxVoice_ + 1) % SFX_VOICES, Wave::Noise, 2100, 1300, 55, 550);
            break;
        case Sfx::BossDown: sweep(Wave::Noise, 1100, 40, 1300, 3000); break;
        case Sfx::Tunnel: sweep(Wave::Noise, 1800, 120, 1100, 1100); break;
        case Sfx::MenuMove: sweep(Wave::Pulse25, 1320, 1320, 35, 900); break;
        case Sfx::MenuSelect: sweep(Wave::Pulse25, 880, 1760, 110, 1700); break;
        case Sfx::MenuBack: sweep(Wave::Pulse25, 1100, 550, 110, 1500); break;
        case Sfx::Count: break;
    }
}

void Audio::render(int16_t* out, int frames) {
    // The flags are owned by the game thread; the audio task only mirrors them.
    const bool wantMusic = musicEnabled_.load(std::memory_order_relaxed);
    const bool wantSfx = sfxEnabled_.load(std::memory_order_relaxed);

    if (wantMusic != appliedMusicEnabled_) {
        appliedMusicEnabled_ = wantMusic;
        if (!appliedMusicEnabled_) {
            for (int voice = 0; voice < MUSIC_VOICES; voice++) {
                musicSynth_.stop(voice);
            }
            appliedMusic_ = nullptr;
        }
    }
    if (wantSfx != appliedSfxEnabled_) {
        appliedSfxEnabled_ = wantSfx;
        if (!appliedSfxEnabled_) {
            for (int voice = 0; voice < bleep::Synth::MAX_VOICES; voice++) {
                sfxSynth_.stop(voice);
            }
        }
    }

    // Drain commands even while muted so a stale queue cannot burst on unmute.
    uint32_t tail = queueTail_.load(std::memory_order_relaxed);
    const uint32_t head = queueHead_.load(std::memory_order_acquire);
    while (tail != head) {
        const uint8_t raw = queue_[tail % QUEUE_SIZE];
        tail++;
        if (appliedSfxEnabled_ && raw < static_cast<uint8_t>(Sfx::Count)) {
            startSfx(static_cast<Sfx>(raw));
        }
    }
    queueTail_.store(tail, std::memory_order_release);

    if (!appliedMusicEnabled_ && !appliedSfxEnabled_) {
        for (int i = 0; i < frames; i++) {
            out[i] = 0;
        }
        return;
    }

    if (appliedMusicEnabled_) {
        const bleep::Song* request = musicRequest_.load(std::memory_order_acquire);
        if (request != appliedMusic_) {
            appliedMusic_ = request;
            sequencer_.start(musicSynth_, request);
        }
        for (int i = 0; i < frames; i++) {
            sequencer_.tick(musicSynth_);
            // Separate gains keep the music slightly under the effects.
            int mix = musicSynth_.mix() * MUSIC_GAIN + sfxSynth_.mix() * SFX_GAIN;
            if (mix > 32767) {
                mix = 32767;
            } else if (mix < -32768) {
                mix = -32768;
            }
            out[i] = static_cast<int16_t>(mix);
        }
        return;
    }

    // SFX-only: keep mixing effects, but don't advance the music sequencer.
    for (int i = 0; i < frames; i++) {
        int mix = musicSynth_.mix() * MUSIC_GAIN + sfxSynth_.mix() * SFX_GAIN;
        if (mix > 32767) {
            mix = 32767;
        } else if (mix < -32768) {
            mix = -32768;
        }
        out[i] = static_cast<int16_t>(mix);
    }
}
