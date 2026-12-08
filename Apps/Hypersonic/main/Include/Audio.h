#pragma once

#include <Bleep/AudioOutput.h>
#include <Bleep/AudioSource.h>
#include <Bleep/Sequencer.h>
#include <Bleep/Song.h>
#include <Bleep/Synth.h>

#include <atomic>
#include <cstdint>

/**
 * Music and sound effects for hypersonic, built on Bleep.
 *
 * A music synth plays one of the nine .bleep songs through a Sequencer on voices 0-3. A separate SFX
 * synth uses voices 0-2 for effects and voice 3 for the boss siren, so music and effects can be
 * balanced and muted independently. The game thread pushes SFX commands into a small lock-free
 * queue and switches songs with an atomic pointer, so nothing blocks the audio task. Without an
 * audio device everything is a no-op and the game runs silently.
 */
class Audio : public bleep::AudioSource {
public:
    enum class Music : uint8_t {
        Title,
        Sector1,
        Sector2,
        Sector3,
        Sector4,
        Sector5,
        Clear,
        Tunnel,
        Boss,
        Count,
    };

    enum class Sfx : uint8_t {
        Shoot,
        EnemyHit,
        Explosion,
        PlayerHit,
        ShieldBreak,
        PowerUp,
        Bomb,
        Warning,
        Laser,
        SectorClear,
        BossDown,
        Tunnel,
        MenuMove,
        MenuSelect,
        MenuBack,
        Count,
    };

    bool init();
    void shutdown();

    void setMusic(Music music);
    void setMusicEnabled(bool enabled);
    void setSfxEnabled(bool enabled);

    /** Queues a sound effect. Safe to call from the game thread. */
    void play(Sfx sfx);

    /** Audio thread: renders mono samples. */
    void render(int16_t* out, int frames) override;

private:
    static constexpr int MUSIC_VOICES = 4;
    static constexpr int SFX_VOICE = 0;
    static constexpr int SFX_VOICES = 3;
    static constexpr int SIREN_VOICE = 3;
    static constexpr int QUEUE_SIZE = 32;
    /** Music is deliberately a little quieter than the effects. */
    static constexpr int MUSIC_GAIN = 11;
    static constexpr int SFX_GAIN = 12;

    bleep::Synth musicSynth_;
    bleep::Synth sfxSynth_;
    bleep::Sequencer sequencer_ { 0 };
    bleep::AudioOutput output_;
    bleep::Song songs_[static_cast<int>(Music::Count)];
    bool songsLoaded_ = false;

    std::atomic<const bleep::Song*> musicRequest_ { nullptr };
    std::atomic<bool> musicEnabled_ { true };
    std::atomic<bool> sfxEnabled_ { true };

    uint8_t queue_[QUEUE_SIZE] {};
    std::atomic<uint32_t> queueHead_ { 0 };
    std::atomic<uint32_t> queueTail_ { 0 };

    // Audio thread only.
    const bleep::Song* appliedMusic_ = nullptr;
    bool appliedMusicEnabled_ = true;
    bool appliedSfxEnabled_ = true;
    int nextSfxVoice_ = 0;

    void startSfx(Sfx sfx);
};
