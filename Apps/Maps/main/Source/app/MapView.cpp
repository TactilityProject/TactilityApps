// SPDX-License-Identifier: GPL-3.0-or-later
#include "MapView.h"
#include "MapViewInternal.h"
#include "LvglMenu.h"

#include "../ui/Metrics.h"
#include "../search/TextFold.h"

#include <tactility/memory.h>
#include <app/paths.h>

#include "../platform/Platform.h"
#include "../render/Compose.h"
#include "../render/PoiTypes.h"

#include <lvgl.h>
#include <lvgl/fonts.h>
#include <tactility/drivers/display.h>
#include <tactility/drivers/power_supply.h>
#include <tactility/paths.h>

#include <tactility/freertos/freertos.h>
#include <tactility/freertos/task.h>
#include "EspCompat.h"
#include <tactility/time.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace maps {

namespace {

/** The tile cache takes at most this share of the PSRAM that is free when the map starts. */
constexpr size_t TILE_CACHE_MAX_SHARE_PERCENT = 40;
/** When that share can't hold the tiles of the screen, the cache takes more, but leaves this much for the renderers. */
constexpr size_t TILE_CACHE_KEEP_FREE = 1600 * 1024;

/** The density the map's pixel sizes were made for: the T-Deck's display. */
constexpr float REFERENCE_DPI = 143.0f;

/**
 * Rendered tiles (128 KB each) for this screen: every tile that a view turned any way can show (the box around the
 * screen's diagonal, tiles not aligned with it), the spare slots for the magnified ancestors while tiles render, and a
 * few of the ring around the screen, for panning. 17 on the T-Deck (was a fixed 20: 2.5 MB), 35 on 800 x 480, 47 on 1024 x 600.
 * Limited by the PSRAM that is free. With fewer slots than the screen needs, only the tiles nearest to its centre are drawn.
 */
int tileCacheSlots(int width, int height, size_t freePsram) {
    const double diagonal = std::sqrt(static_cast<double>(width) * width + static_cast<double>(height) * height);
    const int span = static_cast<int>(std::ceil(diagonal / TILE_SIZE)) + 1;
    const int visible = span * span;
    const int wanted = std::max(TileWorker::MIN_CACHE_SLOTS, visible + TileWorker::CACHE_SPARE_SLOTS + span - 1);
    const int affordable = static_cast<int>(freePsram / 100 * TILE_CACHE_MAX_SHARE_PERCENT / TileCache::TILE_BYTES);
    const int floor = std::max(TileWorker::MIN_CACHE_SLOTS, visible + TileWorker::CACHE_SPARE_SLOTS);
    if (affordable >= floor) {
        return std::min(wanted, affordable);
    }
    const int available = freePsram > TILE_CACHE_KEEP_FREE ? static_cast<int>((freePsram - TILE_CACHE_KEEP_FREE) / TileCache::TILE_BYTES) : 0;
    const int slots = std::clamp(available, TileWorker::MIN_CACHE_SLOTS, floor);
    if (slots < floor) {
        logInfo("Tile cache: %d slots wanted for %dx%d, PSRAM (%u KB free) allows %d", floor, width, height, static_cast<unsigned>(freePsram / 1024), slots);
    }
    return slots;
}
constexpr uint32_t LOOP_INTERVAL_MS = 15;
constexpr uint32_t POINTER_HIDE_MS = 3000;
/** Idle-time updates start after this long without input, on Wi-Fi, charging or above UPDATE_MIN_BATTERY percent. */
constexpr uint32_t UPDATE_IDLE_MS = 30000;
constexpr uint32_t POWER_CHECK_MS = 10000;
constexpr int UPDATE_MIN_BATTERY = 40;
/** The map opens at ESA ESTEC, Noordwijk, the first time, then where it was left. */
constexpr double DEFAULT_LAT = 52.2186;
constexpr double DEFAULT_LON = 4.4206;
constexpr int DEFAULT_ZOOM = 14;
/** Prefetch and other idle work start after this long without input. */
constexpr uint32_t IDLE_AFTER_MS = 1000;
/** Location is read on each signal of the location service, and every few seconds to notice it being switched off. */
constexpr uint32_t LOCATION_CHECK_MS = 3000;
constexpr uint32_t TOAST_SHOW_MS = 3500;
constexpr uint32_t ENTER_RELEASE_MS = 150;
constexpr uint32_t SLOW_LOOP_MS = 150;
constexpr uint32_t LONG_PRESS_MS = 600;
constexpr const char* NORMAL_FONTS[] = { "text_default_", "mono_mono_", "text_small_" };
constexpr const char* SMALL_FONTS[] = { "text_small_" };
/** Text at least 12 px high: a smaller font is only used when its lines are this tall. */
constexpr int MIN_LINE_HEIGHT = 15;

} // namespace

void MapView::setStartView(bool hasPosition, double lat, double lon, int zoomLevel) {
    hasStartPosition = hasPosition;
    launchLat = std::clamp(lat, -MAX_LATITUDE, MAX_LATITUDE);
    launchLon = std::clamp(lon, -180.0, 180.0);
    startZoom = zoomLevel < 0 ? -1 : std::min(zoomLevel, MAX_VIEW_ZOOM);
}

bool MapView::begin(FrameOutput& frameOutput, Input& inputSource, const char* root, const char* dataPath) {
    // Idle time is counted from the start, not from boot
    lastInputAt = nowMs();
    snprintf(rootPath, sizeof(rootPath), "%s", root);
    output = &frameOutput;
    input = &inputSource;
    lvglMenu = output->lvglMenu();
    if (!openDisplay()) {
        return false;
    }
    // From here on only the I/O task touches the SD card
    if (!io.start()) {
        logError("I/O task not started");
        return false;
    }
    loadSavedState(root, dataPath);
    loadWaypoints();
    // Known before any download resumes: a region with a catalog outline needs it for its tile list
    app_paths_get_assets_path(APP_ID, "regions.bin", catalogPath, sizeof(catalogPath));
    downloader.setCatalogPath(catalogPath);
    TrackRecorder::closeUnfinished(io, rootPath);
    findGpxFolder();
    loadShownGpx();
    overlay.setFonts(&normalFont, smallFont.isOpen() && smallFont.lineHeight() >= MIN_LINE_HEIGHT ? &smallFont : &normalFont);
    worker.setDeflatePrepared(settings.deflatePrepared);
    worker.setSdCache(settings.sdCache);
    worker.setTerrain(settings.terrain);
    // Marked trails are drawn in the outdoor style only (decided 23 Nov 2026)
    worker.setTrails(palette->outdoor);
    startLabels(root);
    // The cache holds the tiles of the screen in map pixels
    const int mapWidth = static_cast<int>(std::ceil(width / magnify));
    const int mapHeight = static_cast<int>(std::ceil(height / magnify));
    if (!worker.start(&store, &io, palette, tileCacheSlots(mapWidth, mapHeight, externalFree()), root)) {
        return false;
    }
    startServices(root);

    {
        double lat = hasSavedView ? savedView.lat : DEFAULT_LAT;
        double lon = hasSavedView ? savedView.lon : DEFAULT_LON;
        int viewZoom = hasSavedView ? savedView.zoom : DEFAULT_ZOOM;
        if (hasStartPosition) {
            lat = launchLat;
            lon = launchLon;
            launchPinShown = true;
        }
        if (startZoom >= 0) {
            viewZoom = startZoom;
        }
        if (hasStartPosition || startZoom >= 0) {
            logInfo("Opening at %.6f, %.6f, zoom %d (command line)", lat, lon, viewZoom);
        }
        centerOn(lat, lon, viewZoom);
    }
    viewReady = true;

    task_event_group_construct(&eventGroup);
    eventGroupReady = true;
    subscribed = app_event_subscribe(&appEvents, &eventGroup) == ERROR_NONE;
    location.subscribe(&eventGroup);
    readLocation();
    attribution.expand(nowMs());
    logMemory("map ready");
    return true;
}

bool MapView::openDisplay() {
    width = output->width();
    height = output->height();
    // The T-Deck's 143 dpi is the map's own size; denser screens magnify it in quarter steps, up to three times
    if (output->dpi() > 0) {
        const float steps = std::floor(output->dpi() / REFERENCE_DPI * 4.0f + 0.5f);
        magnify = std::clamp(steps / 4.0f, 1.0f, 3.0f);
    }
    logInfo("Magnify %.2f (%d dpi)", static_cast<double>(magnify), output->dpi());
    metrics::setScale(magnify);
    monochrome = output->isMonochrome();
    palette = monochrome ? &monochromePalette() : &colorPalette();
    theme = uiTheme(*palette, monochrome);
    frame = output->drawBuffer();
    preview = static_cast<uint16_t*>(largeAlloc(TileCache::TILE_BYTES));
    scratch = static_cast<AffineScratch*>(largeAlloc(sizeof(AffineScratch)));
    if (frame == nullptr || preview == nullptr || scratch == nullptr) {
        logError("Out of memory");
        return false;
    }
    canvas = { frame, width, height };
    return true;
}

void MapView::loadSavedState(const char* root, const char* dataPath) {
    browsedCounter.configure(io, root);
    int regionsFound = 0;
    auto loadState = [&] {
        char settingsPath[PATH_MAX_LENGTH];
        snprintf(settingsPath, sizeof(settingsPath), "%s/settings.txt", root);
        readSettings(settingsPath, settings);
        snprintf(settingsPath, sizeof(settingsPath), "%s/view.txt", root);
        // The palette can be forced to monochrome, to check its contrast on a colour display
        if (settings.devMonochrome && !monochrome) {
            monochrome = true;
            palette = &monochromePalette();
            theme = uiTheme(*palette, monochrome);
        } else if (settings.outdoorStyle && !monochrome) {
            palette = &outdoorPalette();
            theme = uiTheme(*palette, monochrome);
        }
        hasSavedView = readSavedView(settingsPath, savedView);
        store.setRoot(root);
        regionsFound = store.scanRegions();
        char folder[160];
        snprintf(folder, sizeof(folder), "%s/cache/fonts", dataPath);
        // A frame the PPA scales up would show the system's fonts (sized for the screen) too large: it takes the
        // label fonts made for its own density instead, once they exist
        if (!openFrameFonts(root)) {
            if (!normalFont.borrow(FONT_SIZE_DEFAULT) && !normalFont.open(folder, NORMAL_FONTS, 3)) {
                logError("No font from the system or in %s, the map shows no text", folder);
            }
            if (!smallFont.borrow(FONT_SIZE_SMALL)) {
                smallFont.open(folder, SMALL_FONTS, 1);
            }
            largeFont.borrow(FONT_SIZE_LARGE);
        }
        // The label fonts made on an earlier run; the ones missing are made in the background after the labels start
        for (int i = 0; i < LabelFontMaker::COUNT; i++) {
            char fontPath[200];
            LabelFontMaker::cachePath(root, i, magnify, fontPath, sizeof(fontPath));
            if (!fileExists(fontPath) || !labelFonts[i].openFile(fontPath)) {
                missingLabelFonts |= 1u << i;
            }
        }
        script.open(root);
        return true;
    };
    runOnCard(io, loadState);
    logInfo("Map root %s, %d regions", root, regionsFound);
}

void MapView::findGpxFolder() {
    // GPX files are dropped into gpx/ at the top of the data volume (the SD card), where users find it
    char volume[PATH_MAX_LENGTH] = "";
    if (paths_get_root_path(volume, sizeof(volume)) == ERROR_NONE) {
        snprintf(gpxFolder, sizeof(gpxFolder), "%s/gpx", volume);
    } else {
        const char* second = strchr(rootPath + 1, '/');
        snprintf(gpxFolder, sizeof(gpxFolder), "%.*s/gpx", second != nullptr ? static_cast<int>(second - rootPath) : 0, rootPath);
    }
    logInfo("GPX folder %s", gpxFolder);
}

void MapView::startLabels(const char* root) {
    // Labels: sections copied by the render lanes, placed by the map loop; without memory the map has none
    labelsReady = labelStore.begin() && labels.begin(largeAlloc, largeFree);
    if (labelsReady) {
        worker.setLabelStore(&labelStore);
        labels.setClock([] { return static_cast<uint32_t>(get_micros_since_boot()); });
        applyLabelFonts();
        applyLabelSettings();
    } else {
        logError("No memory for labels");
    }
    if (labelsReady && missingLabelFonts != 0) {
        char ttfPath[260];
        app_paths_get_assets_path(APP_ID, "fonts/LabelSans.ttf", ttfPath, sizeof(ttfPath));
        fontMaker.configure(io, root, ttfPath, magnify);
        fontMaker.start(missingLabelFonts);
    }
}

void MapView::startServices(const char* root) {
    input->begin();
    haptic.begin();
    pointerAcceleration.setSpeed(settings.pointerSpeed);
    cursorX = width / 2;
    cursorY = height / 2;
    // The overlay adapts to the inputs the board has: key hints with a keyboard, focus without touch or pointer
    controls.setStyleButton(!monochrome);
    controls.setInputs({ input->hasKeyboard(), input->hasTouch(), input->hasPointer() });
    metrics::setKeyboard(input->hasKeyboard());
    layoutControls();
    downloadView = downloadLayout(width, height, overlay.font().lineHeight());
    downloader.setTiming(settings.devProbe);
    downloader.setMemoryRelief([](void* context, size_t bytes) { return static_cast<TileWorker*>(context)->relieveMemory(bytes); }, &worker);
    downloader.setTerrainWithDownloads(settings.terrain);
    // Marked trails are always downloaded (decided 23 Nov 2026): with each region, for the browsed map, and in idle time
    // for the regions without them, so that the outdoor style has them at once
    downloader.setTrailsWithDownloads(true);
    if (!downloader.start(root, &store, &io)) {
        logError("Downloader not started");
    }
    routeProfile = static_cast<RouteProfile>(std::clamp(settings.routeProfile, 0, 2));
    navigatorStarted = navigator.start(io, store, worker, root);
    navigator.setPreferTrails(settings.walkTrails);
    if (!navigatorStarted) {
        logError("Route search not started");
    }
    probe.watch(xTaskGetCurrentTaskHandle(), "main");
    probe.watch(worker.laneTask(0), "lane0");
    probe.watch(worker.laneTask(1), "lane1");
    probe.watch(io.taskHandle(), "io");
    probe.watch(downloader.controlTaskHandle(), "download");
    probe.watch(downloader.browseTaskHandle(), "browse");
    if (!(settings.devProbe ? probe.start() : probe.startWatchdog())) {
        logError("Stall probes not started");
    }
}

void MapView::end() {
    // Closing can take long (a request that waits for the server): the log says which part, when it does
    uint32_t stepStart = nowMs();
    const uint32_t endStart = stepStart;
    char slowSteps[160] = "";
    auto step = [&](const char* name) {
        const uint32_t now = nowMs();
        if (now - stepStart >= 200) {
            const size_t used = strlen(slowSteps);
            snprintf(slowSteps + used, sizeof(slowSteps) - used, "%s%s %u ms", used > 0 ? ", " : "", name, static_cast<unsigned>(now - stepStart));
        }
        stepStart = now;
    };
    // The index build stops first (its scratch files are removed), while the I/O task still runs
    searchIndexJob.stop();
    step("search index");
    searchIndexJob.acknowledge();
    releaseSearch();
    if (searchEngine != nullptr) {
        searchEngine->~SearchEngine();
        largeFree(searchEngine);
        searchEngine = nullptr;
        largeFree(searchResults);
        searchResults = nullptr;
        recentSearches->~RecentSearches();
        largeFree(recentSearches);
        recentSearches = nullptr;
    }
    searchTask.stop();
    step("search");
    if (viewReady) {
        saveView();
        viewReady = false;
    }
    // The track file gets its end tags; recording only runs while the app is open
    recorder.stop(io, nowMs());
    step("track");
    for (int wait = 0; gpxImport.state() == GpxImport::State::Busy && wait < 500; wait++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    gpxImport.acknowledge();
    for (int i = 0; i < gpxFileCount; i++) {
        if (gpxFiles[i].layer != nullptr) {
            gpxFiles[i].layer->~GpxLayer();
            largeFree(gpxFiles[i].layer);
            gpxFiles[i].layer = nullptr;
        }
    }
    fontMaker.stop();
    step("fonts");
    // The probe first: it reads the state of the download, browse, I/O and render tasks, which are deleted below
    probe.stop();
    browsedCounter.stop();
    step("browsed counter");
    downloader.stop();
    step("downloader");
    if (navigatorStarted) {
        navigator.stop();
        navigatorStarted = false;
    }
    worker.stop();
    step("render lanes");
    io.stop();
    step("I/O");
    location.unsubscribe();
    if (subscribed) {
        app_event_unsubscribe(&appEvents);
        subscribed = false;
    }
    if (eventGroupReady) {
        task_event_group_destruct(&eventGroup);
        eventGroupReady = false;
    }
    if (nowMs() - endStart >= 1000) {
        logInfo("Closing took %u ms: %s", static_cast<unsigned>(nowMs() - endStart), slowSteps);
    }
    input->end();
    haptic.end();
    labels.end();
    releaseLabelIcons();
    labelStore.end();
    normalFont.close();
    smallFont.close();
    largeFont.close();
    for (BinFontText& font : labelFonts) {
        font.close();
    }
    frame = nullptr;
    largeFree(preview);
    preview = nullptr;
    largeFree(scratch);
    scratch = nullptr;
    largeFree(aboutBuffer);
    aboutBuffer = nullptr;
    for (int i = 0; i < squeezedCount; i++) {
        largeFree(squeezed[i]);
    }
    squeezedCount = 0;
}

void MapView::squeezeMemory(size_t largest) {
    // Blocks of 64 KB are taken until no free block is as large as asked, then every other one is given back: much
    // PSRAM stays free, but only in small pieces, like after a long session
    constexpr size_t BLOCK = 64 * 1024;
    int taken = 0;
    void* blocks[MAX_SQUEEZED * 2];
    while (taken < MAX_SQUEEZED * 2 && externalLargestBlock() >= largest) {
        void* block = largeAlloc(BLOCK);
        if (block == nullptr) {
            break;
        }
        blocks[taken++] = block;
    }
    for (int i = 0; i < taken; i++) {
        if (i % 2 == 0 || squeezedCount >= MAX_SQUEEZED) {
            largeFree(blocks[i]);
        } else {
            squeezed[squeezedCount++] = blocks[i];
        }
    }
    logInfo("debug: squeeze: %d blocks of 64 KB held, PSRAM %u KB free, largest block %u KB", squeezedCount,
        static_cast<unsigned>(externalFree() / 1024),
        static_cast<unsigned>(externalLargestBlock() / 1024));
}

void MapView::layoutControls() {
    controls.layout(width, height, overlay.scaleBarTop(canvas), navigating ? navBar.height(sheetFont()) : 0);
}

void MapView::updateWanted() {
    // The visible tiles first, nearest to the centre first, then a ring around them; a turned view needs the tiles
    // of the box around it (up to its 400 px diagonal on the T-Deck)
    double left;
    double top;
    double right;
    double bottom;
    viewBounds(left, top, right, bottom);
    const int firstX = static_cast<int>(std::floor(left / TILE_SIZE)) - 1;
    const int firstY = static_cast<int>(std::floor(top / TILE_SIZE)) - 1;
    const int lastX = static_cast<int>(std::floor((right - 1) / TILE_SIZE)) + 1;
    const int lastY = static_cast<int>(std::floor((bottom - 1) / TILE_SIZE)) + 1;
    // Not on the stack (1 KB): the app task's is tight
    static TileKey tiles[TileWorker::MAX_WANTED];
    static double distances[TileWorker::MAX_WANTED];
    int count = 0;
    const int tileCount = 1 << zoom;
    for (int y = firstY; y <= lastY; y++) {
        if (y < 0 || y >= tileCount) {
            continue;
        }
        for (int x = firstX; x <= lastX; x++) {
            const double tileCenterX = (x + 0.5) * TILE_SIZE;
            const double tileCenterY = (y + 0.5) * TILE_SIZE;
            const bool visible = x > firstX && x < lastX && y > firstY && y < lastY;
            double distance = std::sqrt((tileCenterX - centerX) * (tileCenterX - centerX) + (tileCenterY - centerY) * (tileCenterY - centerY));
            if (!visible) {
                distance += 1e6;
            }
            if (count == TileWorker::MAX_WANTED) {
                // Full (a very large screen): the farthest goes, so no visible tile of a later row is left out
                if (distance >= distances[count - 1]) {
                    continue;
                }
                count--;
            }
            int slot = count;
            while (slot > 0 && distances[slot - 1] > distance) {
                tiles[slot] = tiles[slot - 1];
                distances[slot] = distances[slot - 1];
                slot--;
            }
            tiles[slot] = { zoom, wrapTileX(x, zoom), y };
            distances[slot] = distance;
            count++;
        }
    }
    int visibleCount = 0;
    while (visibleCount < count && distances[visibleCount] < 1e6) {
        visibleCount++;
    }
    worker.want(tiles, count, visibleCount);
    // Detail asked for an earlier view is not fetched any more once the view has moved on from it
    const int sourceZoom = std::min(zoom, MAX_SOURCE_ZOOM);
    const int shift = zoom - sourceZoom;
    // A view as wide as the world keeps every column
    const bool allColumns = lastX - firstX + 1 >= tileCount;
    downloader.keepBrowse(sourceZoom, allColumns ? 0 : wrapTileX(firstX, zoom) >> shift, std::max(firstY, 0) >> shift,
        allColumns ? (1 << sourceZoom) - 1 : wrapTileX(lastX, zoom) >> shift, std::min(lastY, tileCount - 1) >> shift);
    downloader.setView({ worldXToLon(left, zoom), worldYToLat(bottom, zoom), worldXToLon(right, zoom), worldYToLat(top, zoom) });
    viewChangedAt = nowMs();
    viewTimed = false;
}

const uint16_t* MapView::lookupTile(const TileKey& tile, void* context) {
    return static_cast<MapView*>(context)->findTile(tile);
}

const uint16_t* MapView::lookupCached(const TileKey& tile, void* context) {
    return static_cast<MapView*>(context)->worker.cache().find(tile);
}

const uint16_t* MapView::findTile(const TileKey& tile) {
    TileCache& cache = worker.cache();
    if (const uint16_t* pixels = cache.find(tile)) {
        return pixels;
    }
    // A magnified part of a cached ancestor stands in until the tile is ready
    for (int level = 1; level <= 4 && tile.z - level >= 0; level++) {
        const TileKey parent = ancestorOf(tile, tile.z - level);
        const uint16_t* pixels = cache.find(parent);
        if (pixels == nullptr) {
            continue;
        }
        const int size = TILE_SIZE >> level;
        const int originX = (tile.x - (parent.x << level)) * size;
        const int originY = (tile.y - (parent.y << level)) * size;
        for (int y = 0; y < TILE_SIZE; y++) {
            const uint16_t* source = pixels + (originY + (y >> level)) * TILE_SIZE + originX;
            uint16_t* target = preview + y * TILE_SIZE;
            for (int x = 0; x < TILE_SIZE; x++) {
                target[x] = source[x >> level];
            }
        }
        return preview;
    }
    // After zooming out, the finer tiles that were just on screen stand in, shrunk, instead of an empty screen
    for (int level = 1; level <= 2 && tile.z + level <= MAX_VIEW_ZOOM; level++) {
        const int span = 1 << level;
        const int size = TILE_SIZE >> level;
        bool any = false;
        for (int childY = 0; childY < span; childY++) {
            for (int childX = 0; childX < span; childX++) {
                const TileKey child { tile.z + level, (tile.x << level) + childX, (tile.y << level) + childY };
                const uint16_t* pixels = cache.find(child);
                for (int y = 0; y < size; y++) {
                    uint16_t* target = preview + (childY * size + y) * TILE_SIZE + childX * size;
                    if (pixels == nullptr) {
                        for (int x = 0; x < size; x++) {
                            target[x] = palette->placeholder;
                        }
                        continue;
                    }
                    // Average of two pixels on a row: halves aliasing for little work
                    const uint16_t* source = pixels + (y << level) * TILE_SIZE;
                    for (int x = 0; x < size; x++) {
                        const uint16_t a = source[x << level];
                        const uint16_t b = source[(x << level) + 1];
                        target[x] = static_cast<uint16_t>(((a & 0xF7DE) >> 1) + ((b & 0xF7DE) >> 1) + (a & b & 0x0821));
                    }
                }
                any = any || pixels != nullptr;
            }
        }
        if (any) {
            return preview;
        }
    }
    return nullptr;
}

bool MapView::isViewComplete() {
    double left;
    double top;
    double right;
    double bottom;
    viewBounds(left, top, right, bottom);
    const int tileCount = 1 << zoom;
    worker.lock();
    bool complete = true;
    for (int y = static_cast<int>(std::floor(top / TILE_SIZE)); y <= static_cast<int>(std::floor((bottom - 1) / TILE_SIZE)) && complete; y++) {
        for (int x = static_cast<int>(std::floor(left / TILE_SIZE)); x <= static_cast<int>(std::floor((right - 1) / TILE_SIZE)) && complete; x++) {
            if (y < 0 || y >= tileCount) {
                continue;
            }
            const TileKey tile = { zoom, wrapTileX(x, zoom), y };
            complete = worker.isSettled(tile) || worker.isLeftOut(tile);
        }
    }
    worker.unlock();
    return complete;
}

bool MapView::markerScreenPosition(int& x, int& y) const {
    if (!position.hasFix()) {
        return false;
    }
    const double worldSize = std::ldexp(static_cast<double>(TILE_SIZE), zoom);
    double dx = lonToWorldX(position.fix().longitude, zoom) - centerX;
    if (dx > worldSize / 2) {
        dx -= worldSize;
    } else if (dx < -worldSize / 2) {
        dx += worldSize;
    }
    double sx;
    double sy;
    worldToScreenOffset(dx, latToWorldY(position.fix().latitude, zoom) - centerY, sx, sy);
    x = static_cast<int>(std::floor(width / 2.0 + sx + 0.5));
    y = static_cast<int>(std::floor(height / 2.0 + sy + 0.5));
    // Far outside the screen only the accuracy circle can still show
    const int reach = 4 * (width + height);
    return x > -reach && y > -reach && x < width + reach && y < height + reach;
}

void MapView::drawStatus() {
    char text[96];
    const Downloader::Status& status = lastStatus;
    pillRect = {};
    statusShown = false;
    bool progress = true;
    if (status.state == Downloader::State::Downloading && status.trails) {
        // One query, then its files: no tile count (done/total count the two steps)
        if (strcmp(status.region, BROWSE_REGION) == 0) {
            snprintf(text, sizeof(text), "Downloading trails");
        } else {
            snprintf(text, sizeof(text), "Downloading %s trails", statusTitle);
        }
    } else if (status.state == Downloader::State::Downloading && status.total > 0 && status.terrain) {
        // Terrain counts elevation tiles: "Downloading terrain" for browsed areas, else with the region
        char title[64];
        const char* what = "terrain";
        if (strcmp(status.region, BROWSE_REGION) == 0) {
            snprintf(title, sizeof(title), "%s", what);
        } else {
            snprintf(title, sizeof(title), "%s %s", statusTitle, what);
        }
        formatProgressPill(TransferKind::Download, title, status.done, status.total, text, sizeof(text));
    } else if (status.state == Downloader::State::Downloading && status.total > 0) {
        formatProgressPill(TransferKind::Download, statusTitle, status.done, status.total, text, sizeof(text));
    } else if (status.state == Downloader::State::Updating && status.total > 0) {
        formatProgressPill(TransferKind::Update, statusTitle, status.done, status.total, text, sizeof(text));
    } else if (downloader.isBrowsing() && browseTotal > 0) {
        formatProgressPill(TransferKind::Browse, "", std::min(browseDone + 1, browseTotal), browseTotal, text, sizeof(text));
    } else if (downloader.isBrowsing()) {
        snprintf(text, sizeof(text), "Downloading map");
    } else if (status.state == Downloader::State::Connecting || status.state == Downloader::State::Deleting) {
        snprintf(text, sizeof(text), "%s", status.message);
    } else if (static_cast<int32_t>(nowMs() - messageUntil) < 0) {
        snprintf(text, sizeof(text), "%s", status.message);
    } else if (store.regionCount() == 0) {
        snprintf(text, sizeof(text), "No maps yet: Menu, Download");
        progress = false;
    } else {
        return;
    }
    // Under the navigation bar while navigating: on top of it, it hid the next turn (15 Nov)
    const Rect rect = overlay.drawPill(canvas, text, *palette, navigating ? navBar.height(sheetFont()) + 2 : 2);
    statusShown = true;
    if (progress) {
        pillRect = rect;
    }
}

Rect MapView::attributionMark() const {
    if (screen == Screen::Download) {
        return downloadView.mark;
    }
    return { 0, height - MapOverlay::MARK_SIZE, MapOverlay::MARK_SIZE, MapOverlay::MARK_SIZE };
}

PositionButton MapView::positionButton() const {
    if (!position.hasFix()) {
        return PositionButton::Unavailable;
    }
    if (!following) {
        return PositionButton::Free;
    }
    return headingUp ? PositionButton::FollowingHeading : PositionButton::Following;
}

void MapView::drawMap() {
    const uint32_t start = nowMs();
    probe.phase("map lock");
    worker.lock();
    const uint32_t locked = nowMs();
    probe.phase("compose");
    if (isRotated() || magnify != 1.0f) {
        // Turned or magnified: every pixel through the transform, tiles not ready stood in for by cached ancestors or
        // children; nearest pixel while it moves, bilinear once it settled
        const bool bilinear = isSmoothView();
        composeAffine(frame, width, height, scaledView(centerX, centerY, zoom, magnify, width / 2.0f, height / 2.0f, width, height, bearingCos, bearingSin),
            lookupCached, this, palette->placeholder, *scratch, bilinear);
        if (bilinear && !smooth.logged) {
            smooth.logged = true;
            logInfo("Bilinear frame %u ms (z%d, %d degrees)", static_cast<unsigned>(nowMs() - locked), zoom, static_cast<int>(bearing));
        }
    } else {
        composeView(frame, width, height, centerX, centerY, zoom, lookupTile, this, palette->placeholder);
    }
    worker.unlock();
    frameLockMs = locked - start;
    frameComposeMs = nowMs() - locked;
    drawRoute();
    // Labels placed for this zoom and bearing move with the pixels while panning, until they are placed again
    if (labelsReady && labelZoom == zoom && labelBearing == bearing && labels.count() > 0) {
        double moveX;
        double moveY;
        worldToScreenOffset(labelCenterX - centerX, labelCenterY - centerY, moveX, moveY);
        const auto offsetX = static_cast<int>(std::floor(moveX + 0.5));
        const auto offsetY = static_cast<int>(std::floor(moveY + 0.5));
        probe.phase("label draw");
        labels.draw(canvas, offsetX, offsetY, true);
        probe.phase("overlays");
    }
    int markerX;
    int markerY;
    drawPlaces();
    if (markerScreenPosition(markerX, markerY)) {
        if (position.state() == PositionState::Approximate) {
            overlay.drawApproximateMarker(canvas, markerX, markerY, position.fix().accuracy, *palette);
        } else {
            const float radius = position.accuracyRadius(metresPerPixel(position.fix().latitude, zoom) / magnify);
            overlay.drawAccuracyCircle(canvas, markerX, markerY, radius, *palette);
            overlay.drawMarker(canvas, markerX, markerY, position.showsArrow(), position.fix().course - bearing, *palette);
        }
    }
}

void MapView::hideIdleControls(uint32_t now) {
    // The buttons go after 10 s without input; the map moving with the position is no input
    if (controls.isVisible() && screen == Screen::Map && !menuOpen && !dialog.isOpen() && !sheet.isOpen() &&
        !searchSheet.isOpen() && !pickingStart && now - lastInputAt >= CONTROLS_HIDE_MS) {
        controls.hide();
        cursorShown = false;
        dirty = true;
    }
    // A download's card closes a few seconds after the download ended (its last line can be read), the work card
    // as soon as nothing runs in the background any more
    const bool downloading = lastStatus.state == Downloader::State::Connecting || lastStatus.state == Downloader::State::Downloading ||
        lastStatus.state == Downloader::State::Updating || lastStatus.state == Downloader::State::Deleting;
    if (downloadCard.isOpen() && !downloading && !downloader.isBrowsing()) {
        if (downloadCardIdleSince == 0) {
            downloadCardIdleSince = now == 0 ? 1 : now;
        } else if (now - downloadCardIdleSince >= CARD_CLOSE_MS) {
            downloadCard.close();
            downloadCardIdleSince = 0;
            dirty = true;
        }
    } else {
        downloadCardIdleSince = 0;
    }
    if (workCard.isOpen() && !work.any()) {
        workCard.close();
        dirty = true;
    }
}

void MapView::updateWork(uint32_t now) {
    const uint32_t before = work.generation();
    auto set = [&](WorkKind kind, bool running, int32_t done, int32_t total) {
        if (running && !work.isRunning(kind)) {
            work.start(kind, total);
        }
        if (running) {
            work.progress(kind, done, total);
        } else if (work.isRunning(kind)) {
            work.finish(kind);
        }
    };
    int prepared = 0;
    int waiting = 0;
    int splitting = 0;
    worker.preparation(prepared, waiting, splitting);
    // Older tiles with labels inside are split into their new files: shown as such while they are the most of the queue
    const bool split = splitting > 0 && splitting * 2 >= waiting;
    set(WorkKind::SplitTiles, waiting > 0 && split, prepared, prepared + waiting);
    set(WorkKind::PrepareTiles, waiting > 0 && !split, prepared, prepared + waiting);
    set(WorkKind::Fonts, labelsReady && missingLabelFonts != 0 && !labelFontsApplied, 0, 0);
    set(WorkKind::IdleUpdate, lastStatus.state == Downloader::State::Updating, static_cast<int32_t>(lastStatus.done),
        static_cast<int32_t>(lastStatus.total));
    set(WorkKind::GpxImport, gpxImport.state() == GpxImport::State::Busy, 0, 0);
    set(WorkKind::AddressIndex, searchIndexJob.state() == SearchIndexJob::State::Busy, searchIndexJob.done(), searchIndexJob.total());
    // The index build has the idle time: no tiles are prepared in the background meanwhile (only those on screen)
    worker.setIndexing(searchIndexJob.state() == SearchIndexJob::State::Busy);
    const int moved = downloader.movedTiles();
    set(WorkKind::MoveBrowsed, lastStatus.state == Downloader::State::Downloading && moved > 0, moved, 0);
    if (work.generation() != before) {
        dirty = true;
    }
    // The open card follows the counts
    if (workCard.isOpen() && now - lastWorkPulse >= 500) {
        lastWorkPulse = now;
        dirty = true;
    }
}

void MapView::drawWorkDot() {
    // Amber, not red: red is track recording. Drawn only with full frames, so menus and their dimming cover it
    ::maps::drawWorkDot(canvas, WORK_DOT_X, WORK_DOT_Y, monochrome ? palette->text : static_cast<uint16_t>(0xFD20));
}

bool MapView::wantsTouchKeyboard() const {
    if (input->hasKeyboard() || !input->hasTouch()) {
        return false;
    }
    return searchSheet.isOpen() || (sheet.isOpen() && sheet.mode() == WaypointSheet::Mode::New && sheet.isEditable());
}

const char* MapView::touchKeyboardField() const {
    return searchSheet.isOpen() ? searchSheet.text() : sheet.name();
}

int MapView::rowsAboveKeyboard() {
    LvglTextInput* keyboard = output->textInput();
    return keyboard != nullptr ? keyboard->visibleRows(height) : height;
}

void MapView::syncTouchKeyboard() {
    LvglTextInput* keyboard = output->textInput();
    if (keyboard == nullptr) {
        return;
    }
    if (!wantsTouchKeyboard()) {
        if (keyboard->isShown()) {
            keyboard->hide();
        }
        return;
    }
    const char* field = touchKeyboardField();
    if (!keyboard->isShown()) {
        snprintf(keyboardText, sizeof(keyboardText), "%s", field);
    } else if (strcmp(field, keyboardText) != 0) {
        // Changed by other means than typing, e.g. a category that was chosen
        snprintf(keyboardText, sizeof(keyboardText), "%s", field);
        keyboard->setText(keyboardText);
    }
    // Also after the keyboard's OK hid it: the field is still open
    keyboard->show(keyboardText);
    // The text field moves up above the keyboard
    const int above = rowsAboveKeyboard();
    if (sheet.isOpen()) {
        sheet.layout(width, above, sheetFont(), true);
    }
    if (searchSheet.isOpen()) {
        searchSheet.layout(width, above, sheetFont(), true);
    }
}

void MapView::pollTouchKeyboard() {
    LvglTextInput* keyboard = output->textInput();
    if (keyboard == nullptr || !keyboard->isShown()) {
        return;
    }
    char typed[LvglTextInput::TEXT_SIZE];
    bool ready = false;
    bool cancelled = false;
    keyboard->poll(typed, sizeof(typed), ready, cancelled);
    if (strcmp(typed, keyboardText) != 0) {
        dirty = true;
        markInput(nowMs());
        // The field edits at its end: what differs after the common start is erased and typed again
        char before[LvglTextInput::TEXT_SIZE];
        snprintf(before, sizeof(before), "%s", keyboardText);
        size_t common = 0;
        while (typed[common] != '\0' && typed[common] == before[common]) {
            common++;
        }
        while (common > 0 && ((static_cast<uint8_t>(before[common]) & 0xC0) == 0x80 || (static_cast<uint8_t>(typed[common]) & 0xC0) == 0x80)) {
            common--;
        }
        uint32_t codePoint = 0;
        for (const char* at = before + common; *at != '\0' && wantsTouchKeyboard();) {
            at += utf8Decode(at, strlen(at), codePoint);
            handleKey(keys::BACKSPACE);
        }
        for (const char* at = typed + common; *at != '\0' && wantsTouchKeyboard();) {
            at += utf8Decode(at, strlen(at), codePoint);
            handleKey(codePoint);
        }
        if (wantsTouchKeyboard()) {
            // The field can refuse characters: the textarea shows what it kept
            snprintf(keyboardText, sizeof(keyboardText), "%s", touchKeyboardField());
            if (strcmp(keyboardText, typed) != 0) {
                keyboard->setText(keyboardText);
            }
        }
    }
    if (ready && wantsTouchKeyboard()) {
        markInput(nowMs());
        handleKey(keys::ENTER);
    }
    if (cancelled && wantsTouchKeyboard()) {
        markInput(nowMs());
        handleKey(keys::ESCAPE);
    }
    syncTouchKeyboard();
}

void MapView::drawScaledMap() {
    const uint32_t start = nowMs();
    AffineView view {};
    float scale = 1.0f;
    double worldX = 0.0;
    double worldY = 0.0;
    float anchorX = 0.0f;
    float anchorY = 0.0f;
    if (pinching) {
        // Drawn from the nearest whole zoom level, so the cached tiles are never scaled by more than 1.4 either way
        const int base = snapZoom(zoom, pinchScale, MAX_VIEW_ZOOM);
        const auto factor = static_cast<float>(std::ldexp(1.0, base - zoom));
        scale = pinchScale / factor;
        worldX = pinchWorldX * factor;
        worldY = pinchWorldY * factor;
        anchorX = static_cast<float>(pinchX);
        anchorY = static_cast<float>(pinchY);
        view = scaledView(worldX, worldY, base, scale * magnify, anchorX, anchorY, width, height, bearingCos, bearingSin);
    } else if (turn.active) {
        // Turning around the screen centre at the current zoom
        const float t = std::min(1.0f, static_cast<float>(start - turn.startMs) / TURN_ANIMATION_MS);
        const float eased = 1.0f - (1.0f - t) * (1.0f - t);
        const float radians = (turn.from + (turn.to - turn.from) * eased) * 0.017453292f;
        view = scaledView(centerX, centerY, zoom, magnify, width / 2.0f, height / 2.0f, width, height, std::cos(radians), std::sin(radians));
    } else {
        const float t = std::min(1.0f, static_cast<float>(start - animation.startMs) / ZOOM_ANIMATION_MS);
        const float eased = 1.0f - (1.0f - t) * (1.0f - t);
        scale = powf(animation.fromScale, 1.0f - eased);
        worldX = animation.worldX;
        worldY = animation.worldY;
        anchorX = animation.anchorX;
        anchorY = animation.anchorY;
        view = scaledView(worldX, worldY, zoom, scale * magnify, anchorX, anchorY, width, height, bearingCos, bearingSin);
    }
    worker.lock();
    const uint32_t locked = nowMs();
    composeAffine(frame, width, height, view, lookupCached, this, palette->placeholder, *scratch);
    worker.unlock();
    const uint32_t composed = nowMs();
    animation.frameLockMs = locked - start;
    animation.frameComposeMs = composed - locked;
    if (turn.active) {
        turn.frames++;
        turn.composeMs += composed - start;
    } else if (!pinching) {
        animation.frames++;
        animation.composeMs += composed - start;
    }
    int markerX;
    int markerY;
    if (!pinching && !turn.active && markerScreenPosition(markerX, markerY)) {
        // The marker moves with the map: its offset from the anchor scales like the map does; turned offsets need no
        // change, the zoom animation keeps the bearing
        const float x = anchorX + (static_cast<float>(markerX) - anchorX) * scale;
        const float y = anchorY + (static_cast<float>(markerY) - anchorY) * scale;
        overlay.drawMarker(canvas, static_cast<int>(x), static_cast<int>(y), position.showsArrow(), position.fix().course - bearing, *palette);
    }
}

void MapView::render() {
    const uint32_t start = nowMs();
    syncTouchKeyboard();
    probe.phase("render");
    endAnimations(start);
    if (pinching || animation.active || turn.active) {
        drawAnimationFrame(start);
        return;
    }
    if (isFullScreen()) {
        if (screen == Screen::About) {
            drawAbout();
        } else {
            activeList()->draw(canvas, overlay.font(), theme);
            if (screen == Screen::Waypoints && waypoints.count() == 0) {
                drawWaypointsEmpty(canvas, theme);
            }
        }
    } else {
        drawMap();
        overlay.setBottomInset(screen == Screen::Download ? downloadView.bar.height : 0);
        if (screen == Screen::Map) {
            const double lat = worldYToLat(centerY, zoom);
            overlay.drawScaleBar(canvas, metresPerPixel(lat, zoom) / magnify, *palette);
        }
        // The full attribution shows for a few seconds, then collapses into a mark that opens it again
        if (screen == Screen::Download) {
            drawDownloadFrame();
        }
        if (attribution.isExpanded()) {
            overlay.drawAttribution(canvas, *palette, attributionBar.x, attributionBar.y, attributionBar.width, attributionBar.height,
                worker.terrainShown() && zoom >= TERRAIN_ZOOM);
        } else if (screen == Screen::Map) {
            overlay.drawAttributionMark(canvas, *palette);
        }
        if (screen == Screen::Map) {
            drawMapUi();
            drawStatus();
            drawRecording();
        }
        workDotShown = screen == Screen::Map && work.any() && !statusShown && !controls.isVisible() && !sheet.isOpen() && !navigating;
        if (workDotShown) {
            drawWorkDot();
        }
        if (screen == Screen::Map && searchSheet.isOpen()) {
            // Over the navigation bar and the status: the search's field and rows are where those are
            searchSheet.draw(canvas, sheetFont(), theme);
        }
    }
    drawOverlays();
    const uint32_t presentStart = nowMs();
    probe.phase("display");
    presentFrame();
    probe.phase("after display");
    dirty = false;
    const uint32_t frameEnd = nowMs();
    if (frameEnd - start > SLOW_LOOP_MS) {
        logInfo("Slow frame %u ms: lock %u, compose %u, overlays %u, display %u", frameEnd - start, frameLockMs, frameComposeMs,
            presentStart - start - frameLockMs - frameComposeMs, frameEnd - presentStart);
    }
    frameLockMs = 0;
    frameComposeMs = 0;
    noteViewComplete(start);
}

void MapView::presentFrame() {
    output->present();
    // The output can hand out another buffer for the next frame
    frame = output->drawBuffer();
    canvas.pixels = frame;
}

void MapView::endAnimations(uint32_t start) {
    if (animation.active && (pinching || isFullScreen() || start - animation.startMs >= ZOOM_ANIMATION_MS)) {
        animation.active = false;
        io.hold(false);
        updateWanted();
        logInfo("Zoom animation: %d frames in %u ms, compose %u ms per frame, slowest frame %u ms (lock %u, compose %u, rest display)",
            animation.frames, static_cast<unsigned>(start - animation.startMs),
            animation.frames > 0 ? static_cast<unsigned>(animation.composeMs / animation.frames) : 0, static_cast<unsigned>(animation.slowestFrameMs),
            static_cast<unsigned>(animation.slowestLockMs), static_cast<unsigned>(animation.slowestComposeMs));
    }
    if (turn.active && (pinching || isFullScreen() || start - turn.startMs >= TURN_ANIMATION_MS)) {
        turn.active = false;
        io.hold(false);
        logInfo("Turn to %d degrees: %d frames in %u ms, compose %u ms per frame", static_cast<int>(turn.to), turn.frames,
            static_cast<unsigned>(start - turn.startMs), turn.frames > 0 ? static_cast<unsigned>(turn.composeMs / turn.frames) : 0);
        applyBearing(turn.to);
    }
}

void MapView::drawAnimationFrame(uint32_t start) {
    // The cached tiles scaled live, sharp tiles follow when the animation ends or the fingers lift
    drawScaledMap();
    if (screen == Screen::Download) {
        // The frame and its bar stay put while the map scales under them
        overlay.setBottomInset(downloadView.bar.height);
        drawDownloadFrame();
    } else {
        overlay.setBottomInset(0);
    }
    overlay.drawAttributionMark(canvas, *palette);
    presentFrame();
    if (animation.active || turn.active) {
        if (animation.active && nowMs() - start > animation.slowestFrameMs) {
            animation.slowestFrameMs = nowMs() - start;
            animation.slowestLockMs = animation.frameLockMs;
            animation.slowestComposeMs = animation.frameComposeMs;
        }
        // The next frame comes with the next loop pass
        dirty = true;
    } else {
        dirty = false;
    }
}

void MapView::drawMapUi() {
    if (isRotated() || turn.active) {
        drawCompass();
    }
    controls.draw(canvas, overlay.font(), theme, positionButton());
    if (controls.isVisible() && !sheet.isOpen() && !cursorShown) {
        // The crosshair Enter picks places from: dark with a light rim, like the pointer
        const auto x = static_cast<float>(width / 2);
        const auto y = static_cast<float>(height / 2);
        canvas.line(x - metrics::px(7.0f), y, x + metrics::px(7.0f), y, metrics::px(3.0f), theme.panel);
        canvas.line(x, y - metrics::px(7.0f), x, y + metrics::px(7.0f), metrics::px(3.0f), theme.panel);
        canvas.line(x - metrics::px(6.0f), y, x + metrics::px(6.0f), y, metrics::px(1.5f), theme.text);
        canvas.line(x, y - metrics::px(6.0f), x, y + metrics::px(6.0f), metrics::px(1.5f), theme.text);
    }
    if (sheet.isOpen() && searchPinShown) {
        // The place of the chosen search result
        double sx;
        double sy;
        worldToScreenOffset(lonToWorldX(searchPinLon, zoom) - centerX, latToWorldY(searchPinLat, zoom) - centerY, sx, sy);
        const auto px = static_cast<float>(sx + width / 2.0);
        const auto py = static_cast<float>(sy + height / 2.0);
        canvas.fillCircle(px, py, metrics::px(7.0f), theme.panel);
        canvas.fillCircle(px, py, metrics::px(5.0f), theme.danger);
    }
    if (sheet.isOpen()) {
        sheet.draw(canvas, sheetFont(), theme);
    }
    if (routeCard.isOpen()) {
        routeCard.draw(canvas, sheetFont(), theme);
    }
    if (navigating) {
        navBar.draw(canvas, sheetFont(), theme, width);
    }
    if (pickingStart && !menuOpen) {
        drawPickStart();
    }
}

void MapView::drawOverlays() {
    syncTouchKeyboard();
    if (downloadCard.isOpen() && !dialog.isOpen()) {
        downloadCard.draw(canvas, overlay.font(), theme);
    }
    if (workCard.isOpen() && !dialog.isOpen()) {
        workCard.set(work);
        workCard.layout(width, height, overlay.font());
        workCard.draw(canvas, overlay.font(), theme);
    }
    if (static_cast<int32_t>(nowMs() - toastUntil) < 0) {
        overlay.drawToast(canvas, toastText, theme);
    }
    if (cursorShown && input->hasPointer()) {
        // An arrow pointer, dark with a light rim so it shows on any map and screen
        const auto x = static_cast<float>(cursorX);
        const auto y = static_cast<float>(cursorY);
        canvas.line(x, y, x, y + metrics::px(13.0f), metrics::px(4.0f), theme.panel);
        canvas.line(x, y, x + metrics::px(9.0f), y + metrics::px(9.0f), metrics::px(4.0f), theme.panel);
        canvas.line(x, y, x, y + metrics::px(13.0f), metrics::px(2.0f), theme.text);
        canvas.line(x, y, x + metrics::px(9.0f), y + metrics::px(9.0f), metrics::px(2.0f), theme.text);
    }
}

void MapView::noteViewComplete(uint32_t start) {
    if (!viewTimed && !isFullScreen() && isViewComplete()) {
        viewTimed = true;
        // The first connection to OpenFreeMap stalls the device for about 1.5 s: after the first view, not during it
        if (!browsingPrepared && settings.browseDownload) {
            browsingPrepared = true;
            downloader.prepareBrowsing();
        }
        logInfo("View z%d complete %u ms after the change (frame %u ms)", zoom, nowMs() - viewChangedAt, nowMs() - start);
        logMemory("view complete");
        // How close each task came to the end of its stack, so stack sizes can be set from measurements
        logInfo("Stack left: main %u, io %u, render0 %u, render1 %u bytes", static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)),
            static_cast<unsigned>(io.stackLeft()), static_cast<unsigned>(worker.stackLeft(0)), static_cast<unsigned>(worker.stackLeft(1)));
    }
}

bool MapView::powerAllowsUpdates() {
    Device* supply = nullptr;
    if (device_get_first_active_by_type(&POWER_SUPPLY_TYPE, &supply) != ERROR_NONE) {
        // No battery to look at (powered by USB, or the board reports nothing): Wi-Fi alone decides
        return true;
    }
    bool allowed = true;
    PowerSupplyPropertyValue value {};
    if (power_supply_supports_property(supply, POWER_SUPPLY_PROP_IS_CHARGING) &&
        power_supply_get_property(supply, POWER_SUPPLY_PROP_IS_CHARGING, &value) == ERROR_NONE && value.int_value != 0) {
        allowed = true;
    } else if (power_supply_supports_property(supply, POWER_SUPPLY_PROP_CAPACITY) &&
        power_supply_get_property(supply, POWER_SUPPLY_PROP_CAPACITY, &value) == ERROR_NONE) {
        allowed = value.int_value >= UPDATE_MIN_BATTERY;
    }
    device_put(supply);
    return allowed;
}

void MapView::showToast(const char* text) {
    snprintf(toastText, sizeof(toastText), "%s", text);
    toastUntil = nowMs() + TOAST_SHOW_MS;
    dirty = true;
}

void MapView::toggleLocation() {
    const bool enable = !LocationSource::isEnabled();
    if (!LocationSource::setEnabled(enable)) {
        showToast("Could not change the location setting");
        return;
    }
    showToast(enable ? "Location on" : "Location off");
    readLocation();
}

void MapView::readLocation() {
    lastLocationCheck = nowMs();
    const bool hadFix = position.hasFix();
    const PositionState before = position.state();
    PositionSource& source = replaying ? static_cast<PositionSource&>(replay) : static_cast<PositionSource&>(location);
    if (!position.update(source)) {
        return;
    }
    if (!hadFix && position.hasFix()) {
        logInfo("First position, accuracy %d m", static_cast<int>(position.fix().accuracy));
    }
    if (recorder.isActive() && position.hasFix()) {
        recorder.addFix(position.fix());
    }
    if (following && position.hasFix()) {
        // The turn first: the position's place on the screen depends on it while navigating
        if (headingUp && headingFilter.update(position.fix().course, position.fix().speed, nowMs())) {
            setBearing(headingFilter.heading(), false);
        }
        centerOnPosition();
    }
    if (before != position.state() && !position.hasFix()) {
        following = false;
        headingUp = false;
    }
    followRoute(nowMs());
    dirty = true;
}

void MapView::saveView() {
    SavedView view;
    view.lat = worldYToLat(centerY, zoom);
    view.lon = worldXToLon(centerX, zoom);
    view.zoom = zoom;
    char path[PATH_MAX_LENGTH];
    snprintf(path, sizeof(path), "%s/view.txt", rootPath);
    auto save = [&] { return writeSavedView(path, view); };
    if (!runOnCard(io, save)) {
        logError("View not saved to %s", path);
    }
}

void MapView::saveShot(const char* name) {
    char path[PATH_MAX_LENGTH];
    snprintf(path, sizeof(path), "%s/%s.bmp", rootPath, name);
    const uint16_t* shown = output->shownBuffer();
    auto save = [&] { return saveBmp(path, shown, width, height); };
    logInfo("Screenshot %s: %s", path, runOnCard(io, save) ? "saved" : "failed");
}

// ---------------------------------------------------------------------------------------------------------------
// The steps of one pass of the map loop (run)

void MapView::pollKeys(uint32_t now) {
    KeyEvent events[8];
    const int count = input->readKeys(events, 8);
    bool enterThisPoll = false;
    if (count > 0) {
        markInput(now);
    }
    for (int i = 0; i < count; i++) {
        if (events[i].key == keys::ENTER) {
            handleEnter(events[i].pressed, now);
            enterThisPoll = enterThisPoll || events[i].pressed;
        } else if (events[i].pressed) {
            handleKey(events[i].key);
        }
    }
    if (enterHeld && !enterThisPoll && now - enterSeenAt > ENTER_RELEASE_MS) {
        handleEnter(false, now);
    }
    if (enterHeld && !enterLong && now - enterDownAt >= LONG_PRESS_MS) {
        enterLong = true;
        longClick();
    }
    if (input->takeDevicesChanged()) {
        // The trackball was switched between keyboard and mouse mode
        controls.setInputs({ input->hasKeyboard(), input->hasTouch(), input->hasPointer() });
        metrics::setKeyboard(input->hasKeyboard());
        cursorShown = false;
        pointerAcceleration.reset();
        // The download card's key hint comes or goes: laid out again so it does not overlap the buttons
        if (downloadCard.isOpen()) {
            fillDownloadCard();
        }
        dirty = true;
    }
}

void MapView::updateIdle(uint32_t now) {
    if (!idle && now - lastInputAt >= IDLE_AFTER_MS) {
        idle = true;
        worker.setIdle(true);
        downloader.setIdle(true);
    }
    if (!updatesAllowed && now - lastInputAt >= UPDATE_IDLE_MS && now - lastPowerCheck >= POWER_CHECK_MS) {
        // Outdated regions update quietly once the map has been left alone, on Wi-Fi and with enough power
        lastPowerCheck = now;
        if (Downloader::isOnline() && powerAllowsUpdates()) {
            updatesAllowed = true;
            downloader.setUpdatesAllowed(true);
        }
    }
    // A replay has no fix event to wake the loop: it is read every second, as a GPS sends fixes
    if (now - lastLocationCheck >= (replaying ? ReplaySource::STEP_MS : LOCATION_CHECK_MS)) {
        readLocation();
    }
}

void MapView::pollServices(uint32_t now) {
    pollDownloader(now);
    if (mainMenuOpen()) {
        refreshMainMenu();
    }
    pollGpxImport();
    pollSearchIndex(now);
    recorder.flushIfDue(io, now);
    if (recorder.state() == TrackRecorder::State::Recording && now - lastRecordingDraw >= 1000 && screen == Screen::Map) {
        // The elapsed time on the indicator
        lastRecordingDraw = now;
        dirty = true;
    }
}

void MapView::updateViewState(uint32_t now) {
    pollLabelFonts();
    updateLabels(now);
    downloader.setViewComplete(!isFullScreen() && isViewComplete());
    hideIdleControls(now);
    pollElevation();
    // The hillshade's light follows the turn once it settled (in 45 degree steps): from the top left of the screen
    if (!turn.active && !animation.active && !pinching && now - lastInputAt >= 300) {
        worker.setLightStep(terrainLightStep(bearing));
    }
    updateSmooth(now);
    if (browsedCounter.poll(now) && screen == Screen::Download) {
        dirty = true;
    }
    updateWork(now);
    updateNavigation(now);
}

void MapView::pollAppEvents() {
    if (subscribed) {
        AppEvent event;
        while (app_event_poll(&appEvents, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) {
                exitRequested = true;
            }
        }
    }
}

void MapView::expireOverlays(uint32_t now) {
    if (cursorShown && now - cursorMovedAt >= POINTER_HIDE_MS) {
        // A pointer that is not used does not cover the map
        cursorShown = false;
        controls.setHover(Control::None);
        dirty = true;
    }
    if (worker.takeChanged() && !isFullScreen()) {
        dirty = true;
    }
    if (attribution.update(now)) {
        dirty = true;
    }
    if (static_cast<int32_t>(now - toastUntil) >= 0 && toastUntil != 0) {
        toastUntil = 0;
        dirty = true;
    }
}

void MapView::waitForNextPass() {
    // Sleeps until the next input poll, waking early for app events and new positions
    uint32_t flags = 0;
    if (animation.active || turn.active) {
        // Animation frames come as fast as they can be drawn, one tick lets the render lanes on this core go on
        vTaskDelay(1);
    } else if (!subscribed && location.bit() == 0) {
        // Without a claimed bit the wait would return at once
        vTaskDelay(pdMS_TO_TICKS(LOOP_INTERVAL_MS));
    } else if (task_event_group_wait_any(&eventGroup, &flags, pdMS_TO_TICKS(LOOP_INTERVAL_MS)) == ERROR_NONE &&
        (flags & location.bit()) != 0) {
        readLocation();
    }
}

void MapView::run() {
    while (!exitRequested) {
        const uint32_t now = nowMs();
        probe.heartbeat(now);
        probe.phase("keys");
        output->update();
        syncLvgl();
        pollDialog();
        pollTouchKeyboard();
        // The window manager's dialogs are LVGL: LVGL gets the input while one is open
        const bool lvglMenuInput = lvglMenu->isShown() || dialog.isOpen();
        input->setUiActive(lvglMenuInput);
        if (lvglMenuInput) {
            pollLvglMenu();
        } else {
            pollKeys(now);
        }
        const uint32_t afterKeys = nowMs();
        probe.phase("pointer");
        if (!lvglMenuInput) {
            handleMouse(now);
            handleTouch(now);
        }
        const uint32_t afterInput = nowMs();
        updateIdle(now);
        const uint32_t afterLocation = nowMs();
        probe.phase("downloader");
        pollServices(now);
        const uint32_t afterDownloader = nowMs();
        probe.phase("gaps");
        pollGaps(now);
        probe.phase("labels");
        updateViewState(now);
        probe.phase("loop");
        const uint32_t afterGaps = nowMs();
        pollDebug(now);
        pollAppEvents();
        expireOverlays(now);
        const uint32_t beforeRender = nowMs();
        if (dirty && !exitRequested) {
            render();
        }
        // A pass that takes long is a freeze the user feels, the log says where the time went
        const uint32_t done = nowMs();
        if (done - now > SLOW_LOOP_MS) {
            logInfo("Slow loop %u ms: keys %u, mouse+touch %u, location %u, downloader %u, gaps %u, other %u, render %u", done - now,
                afterKeys - now, afterInput - afterKeys, afterLocation - afterInput, afterDownloader - afterLocation, afterGaps - afterDownloader,
                beforeRender - afterGaps, done - beforeRender);
        }
        waitForNextPass();
    }
}

} // namespace maps
