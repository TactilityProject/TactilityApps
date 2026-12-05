#pragma once

#include <cstdint>

// Per-phase frame timing in the log, every few seconds. 0 compiles it out.
#ifndef VOIDSKIM_PROFILE
#define VOIDSKIM_PROFILE 1
#endif

namespace hd::profile {

enum class Phase {
    Update, // game logic
    Render, // Game::render() as a whole: the 3D world below, then the HUD and menus
    World3D, // Jet: transform, sort, rasterise
    ScaleUp, // the 3D into the frame, scaled up when its resolution is lower
    Present, // the frame to the display: with a display task, the wait for it to be free
    Count,
};

#if VOIDSKIM_PROFILE

uint64_t now();
void add(Phase phase, uint64_t micros);

/**
 * What the 3D renderer culled in a frame: objects (meshes) in the scene and after the frustum cull,
 * triangles in the scene, queued after per-triangle culling and actually rasterised.
 */
struct SceneCounts {
    int objects = 0;
    int drawnObjects = 0;
    int triangles = 0;
    int queuedTriangles = 0;
    int rasterizedTriangles = 0;
};
void addScene(const SceneCounts& counts);

/**
 * One frame converted to the panel's format, and how long the conversion waited for a free band
 * buffer (the sender being behind). Safe to call from another task than frameDone().
 */
void addDisplay(uint32_t convertMicros, uint32_t waitMicros);

/** One frame sent by the display driver. Safe to call from another task than frameDone(). */
void addDisplaySend(uint32_t sendMicros);

/** Logs the size of a track's meshes once, when it's built. */
void logTrack(int vertices, int verticesBeforeMerging, int meshes);
/** Call once per frame: logs the averages every few seconds. */
void frameDone();

class Scope {
public:
    explicit Scope(Phase phase) : phase(phase), start(now()) {}
    ~Scope() { add(phase, now() - start); }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
private:
    Phase phase;
    uint64_t start;
};

#else

inline uint64_t now() { return 0; }
inline void add(Phase, uint64_t) {}
struct SceneCounts {
    int objects = 0;
    int drawnObjects = 0;
    int triangles = 0;
    int queuedTriangles = 0;
    int rasterizedTriangles = 0;
};
inline void addScene(const SceneCounts&) {}
inline void logTrack(int, int, int) {}
inline void addDisplay(uint32_t, uint32_t) {}
inline void addDisplaySend(uint32_t) {}
inline void frameDone() {}

class Scope {
public:
    explicit Scope(Phase) {}
};

#endif

} // namespace hd::profile
