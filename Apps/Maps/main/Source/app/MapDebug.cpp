// SPDX-License-Identifier: GPL-3.0-or-later
// The debug script's steps (Debug.h): the app driven from a file on the card, for tests on the device.
#include "LvglMenu.h"
#include "MapView.h"
#include "MapViewInternal.h"

#include "../platform/Platform.h"
#include "../ui/Metrics.h"

#include <tactility/memory.h>
#include <tactility/freertos/freertos.h>
#include <tactility/freertos/task.h>
#include "EspCompat.h"

#include <algorithm>
#include <cstdio>

namespace maps {

void MapView::pollDebug(uint32_t now) {
    // Mirrored log lines (logmirror) go to scriptlog.txt once a second
    if (now - lastMirrorFlush >= 1000) {
        lastMirrorFlush = now;
        auto* text = static_cast<char*>(largeAlloc(8 * 1024 + 1));
        const size_t length = text != nullptr ? peekMirroredLog(text, 8 * 1024 + 1) : 0;
        if (length > 0) {
            char path[PATH_MAX_LENGTH];
            snprintf(path, sizeof(path), "%s/scriptlog.txt", rootPath);
            // The lines stay kept until they are on the card; a short write lets go of what was written only
            size_t written = 0;
            auto append = [&]() {
                FILE* file = fopen(path, "a");
                if (file == nullptr) {
                    return false;
                }
                written = fwrite(text, 1, length, file);
                const bool closed = fclose(file) == 0;
                if (!closed) {
                    written = 0;
                }
                return written == length;
            };
            runOnCard(io, append);
            dropMirroredLog(written);
        }
        largeFree(text);
    }
    if (waitingRoute && navigator.state() != Navigator::State::Searching) {
        waitingRoute = false;
    }
    if (waitingSearchIndex && searchIndexJob.state() != SearchIndexJob::State::Busy) {
        waitingSearchIndex = false;
    }
    if (waitingTrailsUntil != 0) {
        const Downloader::Status status = downloader.status();
        // A quiet query shows Downloading at once, one asked for Connecting while the server answers
        const bool running = status.trails && (status.state == Downloader::State::Downloading || status.state == Downloader::State::Connecting);
        if (running || static_cast<int32_t>(now - waitingTrailsUntil) >= 0) {
            logInfo("debug: waittrails %s", status.trails ? "a trails query runs" : "timed out");
            waitingTrailsUntil = 0;
        }
    }
    if (!waitingIdle && !waitingRoute && !waitingSearchIndex && waitingTrailsUntil == 0) {
        runDebugStep(script.next(now), now);
    } else if (viewTimed && !dirty) {
        waitingIdle = false;
    }
}

void MapView::runDebugStep(const DebugScript::Step& step, uint32_t now) {
    switch (step.action) {
        case DebugScript::Action::Key:
            markInput(now);
            if (step.key == keys::ENTER) {
                handleEnter(true, now);
                handleEnter(false, now);
            } else if (step.key == 'c') {
                // "key c" in a debug script is a trackball click in mouse mode
                click(true);
            } else {
                handleKey(step.key);
            }
            break;
        case DebugScript::Action::Shot:
            render();
            saveShot(step.name);
            break;
        case DebugScript::Action::Goto:
            centerOn(step.lat, step.lon, step.zoom);
            break;
        case DebugScript::Action::WaitIdle:
            waitingIdle = true;
            break;
        case DebugScript::Action::Exit:
            exitRequested = true;
            break;
        case DebugScript::Action::Touch:
            syntheticTouch = step;
            syntheticTouchStart = now;
            syntheticTouchActive = true;
            syntheticTouchEnded = false;
            break;
        case DebugScript::Action::Squeeze:
            squeezeMemory(static_cast<size_t>(step.zoom) * 1024);
            break;
        case DebugScript::Action::RouteBench: {
            char path[PATH_MAX_LENGTH];
            snprintf(path, sizeof(path), "%s/%s", rootPath, step.name);
            navigator.bench(path, step.zoom >= 3 ? RouteProfile::Count : static_cast<RouteProfile>(step.zoom));
            break;
        }
        case DebugScript::Action::Navigate:
            navigateTo(step.lat, step.lon, static_cast<RouteProfile>(std::min(step.zoom, 2)), false);
            break;
        case DebugScript::Action::WaitRoute:
            waitingRoute = true;
            break;
        case DebugScript::Action::Replay:
            startReplay(step.name, step.values[0], step.values[1], static_cast<uint32_t>(step.values[2]));
            break;
        case DebugScript::Action::SearchIndex:
            startSearchIndex(step.zoom != 0, step.name[0] != '\0' ? step.name : nullptr);
            break;
        case DebugScript::Action::WaitSearchIndex:
            waitingSearchIndex = true;
            break;
        case DebugScript::Action::FileCheck:
            checkFile(step.name);
            break;
        case DebugScript::Action::Heights:
            downloader.downloadTerrain(step.name);
            break;
        case DebugScript::Action::Trails:
            downloader.downloadTrails(step.name);
            break;
        case DebugScript::Action::OffRoute:
            if (setOffRouteTuning(step.name, step.values[0])) {
                logInfo("Off route: %s = %g", step.name, static_cast<double>(step.values[0]));
            } else {
                logError("Off route: no value named %s", step.name);
            }
            break;
        case DebugScript::Action::Menu:
            markInput(now);
            if (lvglView == LvglView::None) {
                logError("debug: menu, but no LVGL menu or page is shown");
            } else {
                LvglMenuEvent event;
                event.kind = step.values[0] < 0 ? LvglMenuEvent::Kind::Back : LvglMenuEvent::Kind::Chosen;
                event.value = step.values[0] < 0 ? 0 : static_cast<uint16_t>(step.values[0]);
                dispatchLvglEvent(event);
            }
            break;
        case DebugScript::Action::Pointer:
            cursorX = std::clamp(static_cast<int>(step.values[0]), 0, width - 1);
            cursorY = std::clamp(static_cast<int>(step.values[1]), 0, height - 1);
            cursorShown = true;
            cursorMovedAt = nowMs();
            dirty = true;
            break;
        case DebugScript::Action::FollowGpx: {
            char path[PATH_MAX_LENGTH];
            snprintf(path, sizeof(path), "%s/%s", rootPath, step.name);
            followGpxFile(path);
            break;
        }
        case DebugScript::Action::WaitTrails:
            waitingTrailsUntil = now + 180000;
            break;
        case DebugScript::Action::LogMirror:
            setLogMirror(step.name);
            break;
        case DebugScript::Action::ShowTrails:
            // Drawing only, whatever the style (they are always downloaded)
            worker.setTrails(step.zoom != 0);
            logInfo("debug: marked trails drawn: %s", step.zoom != 0 ? "yes" : "no");
            break;
        case DebugScript::Action::Restart:
            logInfo("debug: restarting the board");
            saveView();
            vTaskDelay(pdMS_TO_TICKS(300));
            esp_restart();
            break;
        case DebugScript::Action::Memory: {
            logMemory(step.name);
            // The tasks that run now, by their handles (the task list of FreeRTOS is not exported to apps)
            // Of the tasks that only end when this thread stops them, so their handles stay valid here. The index build can
            // end on its own, so it measures itself (stackLeft()).
            struct Named {
                const char* name;
                TaskHandle_t task;
                uint32_t left;
            };
            const auto leftOf = [](TaskHandle_t handle) {
                return handle != nullptr ? static_cast<uint32_t>(uxTaskGetStackHighWaterMark(handle)) : 0u;
            };
            const uint32_t indexLeft = searchIndexJob.stackLeft();
            const Named tasks[] = { { "io", io.taskHandle(), 0 }, { "render0", worker.laneTask(0), 0 }, { "render1", worker.laneTask(1), 0 },
                { "download", downloader.controlTaskHandle(), 0 }, { "browse", downloader.browseTaskHandle(), 0 },
                { "route", navigator.taskHandle(), 0 }, { "search", searchTask.taskHandle(), 0 }, { "sidx", nullptr, indexLeft } };
            char line[240];
            int at = snprintf(line, sizeof(line), "Stack left %s: main %u", step.name,
                static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
            for (const Named& named : tasks) {
                const uint32_t left = named.task != nullptr ? leftOf(named.task) : named.left;
                if (left != 0 && at < static_cast<int>(sizeof(line)) - 24) {
                    at += snprintf(line + at, sizeof(line) - static_cast<size_t>(at), ", %s %u", named.name,
                        static_cast<unsigned>(left));
                }
            }
            logInfo("%s", line);
            // Into the script log too: the serial line is not always there (silent after a restart, 13 Nov)
            scriptLog("Memory %s: internal %u free (largest %u), PSRAM %u free (largest %u)", step.name,
                static_cast<unsigned>(memory_heap_free()),
                static_cast<unsigned>(internalLargestBlock()),
                static_cast<unsigned>(externalFree()),
                static_cast<unsigned>(externalLargestBlock()));
            scriptLog("%s", line);
            break;
        }
        case DebugScript::Action::TouchOnly:
            input->setTouchOnly(true);
            cursorShown = false;
            controls.setInputs({ input->hasKeyboard(), input->hasTouch(), input->hasPointer() });
            metrics::setKeyboard(input->hasKeyboard());
            if (downloadCard.isOpen()) {
                fillDownloadCard();
            }
            dirty = true;
            break;
        default:
            break;
    }
}

} // namespace maps
