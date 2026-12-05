#include "Profiler.h"

#if VOIDSKIM_PROFILE

#include <tactility/log.h>

#include <atomic>
#include <tactility/time.h>

namespace hd::profile {

constexpr auto* TAG = "VoidskimProfile";
constexpr uint64_t LOG_INTERVAL_MICROS = 3000000;

namespace {

uint64_t totals[(int)Phase::Count] = {};
uint32_t frames = 0;
// Sums over the frames that rendered 3D
uint64_t sceneObjects = 0, sceneDrawnObjects = 0, sceneTriangles = 0, sceneQueued = 0, sceneRasterized = 0;
uint32_t sceneFrames = 0;
// Written by the display task
std::atomic<uint32_t> displayConvert { 0 }, displayWait { 0 }, displayFrames { 0 };
std::atomic<uint32_t> displaySend { 0 }, sentFrames { 0 };
uint64_t periodStart = 0;

double milliseconds(Phase phase) {
    return (double)totals[(int)phase] / 1000.0 / (double)frames;
}

} // namespace

uint64_t now() {
    return get_micros_since_boot();
}

void add(Phase phase, uint64_t micros) {
    totals[(int)phase] += micros;
}

void addScene(const SceneCounts& counts) {
    sceneObjects += (uint64_t)counts.objects;
    sceneDrawnObjects += (uint64_t)counts.drawnObjects;
    sceneTriangles += (uint64_t)counts.triangles;
    sceneQueued += (uint64_t)counts.queuedTriangles;
    sceneRasterized += (uint64_t)counts.rasterizedTriangles;
    sceneFrames++;
}

void logTrack(int vertices, int verticesBeforeMerging, int meshes) {
    LOG_I(TAG, "Track: %d vertices (%d before merging shared corners), %d meshes", vertices, verticesBeforeMerging, meshes);
}

void addDisplay(uint32_t convertMicros, uint32_t waitMicros) {
    displayConvert += convertMicros;
    displayWait += waitMicros;
    displayFrames++;
}

void addDisplaySend(uint32_t sendMicros) {
    displaySend += sendMicros;
    sentFrames++;
}

void frameDone() {
    frames++;
    const uint64_t time = now();
    if (periodStart == 0) {
        periodStart = time;
        return;
    }
    const uint64_t elapsed = time - periodStart;
    if (elapsed < LOG_INTERVAL_MICROS) {
        return;
    }
    // The HUD and menus: whatever Game::render() spends outside the 3D
    const double overlay = milliseconds(Phase::Render) - milliseconds(Phase::World3D) - milliseconds(Phase::ScaleUp);
    LOG_I(TAG, "%.1f fps, ms/frame: update %.2f, 3D %.2f, scale %.2f, overlay %.2f, present %.2f, total %.2f",
        (double)frames * 1000000.0 / (double)elapsed,
        milliseconds(Phase::Update), milliseconds(Phase::World3D), milliseconds(Phase::ScaleUp), overlay,
        milliseconds(Phase::Present), (double)elapsed / 1000.0 / (double)frames);
    if (sceneFrames > 0) {
        const auto average = [](uint64_t sum) { return (unsigned)(sum / sceneFrames); };
        LOG_I(TAG, "3D per frame: objects %u of %u after frustum cull, triangles %u queued, %u rasterised, of %u",
            average(sceneDrawnObjects), average(sceneObjects), average(sceneQueued), average(sceneRasterized),
            average(sceneTriangles));
    }
    const uint32_t converted = displayFrames.exchange(0);
    const uint32_t convert = displayConvert.exchange(0);
    const uint32_t wait = displayWait.exchange(0);
    const uint32_t sent = sentFrames.exchange(0);
    const uint32_t send = displaySend.exchange(0);
    if (converted > 0 && sent > 0) {
        LOG_I(TAG, "Display per frame: convert %.2f ms, waiting %.2f ms, send %.2f ms",
            (double)convert / 1000.0 / converted, (double)wait / 1000.0 / converted, (double)send / 1000.0 / sent);
    }
    sceneObjects = sceneDrawnObjects = sceneTriangles = sceneQueued = sceneRasterized = 0;
    sceneFrames = 0;
    for (auto& total : totals) total = 0;
    frames = 0;
    periodStart = time;
}

} // namespace hd::profile

#endif
