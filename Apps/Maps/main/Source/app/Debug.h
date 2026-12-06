// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstdio>

namespace maps {

/** Writes an RGB565 frame as a 24-bit BMP file, for screenshots while LVGL is stopped. */
bool saveBmp(const char* path, const uint16_t* pixels, int width, int height);

/**
 * Plays <root>/debug.txt when it exists, so the app can be tested without touching the device.
 * Lines: "key <char|esc|enter|bs>", "wait <ms>", "shot <name>", "goto <lat> <lon> <zoom>", "idle" (waits until the view is complete), "exit".
 * Touch, fed to the same gesture code as the touch screen (the script waits until a touch has ended):
 * "tap <x> <y>", "hold <x> <y> <ms>", "drag <x1> <y1> <x2> <y2> <ms>", "pinch <cx> <cy> <d1> <d2> <ms>" (finger distance
 * from d1 to d2), "twist <cx> <cy> <r> <a1> <a2> <ms>" (two fingers at distance 2r turning from a1 to a2 degrees).
 * "touchonly": from then on the app acts as a board with only a touch screen (keyboards and pointers ignored).
 * "squeeze <KB>": PSRAM is held in 64 KB pieces until no free block is that large, to test drawing with little memory.
 * Navigation (M5c): "routebench <file> <walk|bike|car|all>" runs the route search over the pairs of a file in the app's
 * folder (host/routing/export_pairs.py) and logs each; "navigate <lat> <lon> <walk|bike|car>" asks for a route from the
 * position (or the screen centre) as "Navigate here" does; "waitroute" waits until no search runs; "replay <file>"
 * plays a GPX track from the app's folder as positions, one point per second ("replay stop" ends it);
 * "replay <file> <accuracy> <noise> [seed]" reports that accuracy in metres and moves the points by correlated random
 * noise of that many metres (0.4.1). "offroute <name> <value>" sets a value of the off-route rule (OffRouteTuning).
 * Search (M6): "searchindex [force [region]]" starts building the search indexes now ("force" also rebuilds current
 * ones, of that region only when one is named),
 * "waitsearchindex" waits until the build is over, "filecheck <path>" logs the size and CRC-32 of a file under the
 * app's folder (to compare an index built on the device with the PC's). "terrain <region>" (or "heights") downloads the region's
 * elevation now (Download heights), "trails <region>" its marked trails, "showtrails <0|1>" draws trails in any style,
 * "logmirror <word>" copies log lines with the word into scriptlog.txt.
 */
class DebugScript {
public:
    enum class Action {
        None,
        Key,
        Shot,
        Goto,
        WaitIdle,
        Exit,
        Touch,
        TouchOnly,
        /** "squeeze <KB>": PSRAM is held in pieces until no free block is that large, as after a long session. */
        Squeeze,
        RouteBench,
        Navigate,
        WaitRoute,
        Replay,
        OffRoute,
        SearchIndex,
        WaitSearchIndex,
        FileCheck,
        Heights,
        Trails,
        /** "pointer <x> <y>": shows the trackball pointer there, as if rolled to it ("key c" clicks). */
        Pointer,
        /** "memory <label>": logs free memory and the stack left of every task of the app. */
        Memory,
        /** "restart": restarts the board. */
        Restart,
        /** "showtrails <0|1>": marked trails drawn or not, whatever the style, until the style changes. */
        ShowTrails,
        /** "logmirror <word|word...>": log lines with one of the words also go to scriptlog.txt (no serial log needed). */
        LogMirror,
        /** "waittrails": waits until a trails query runs (at most 3 minutes). */
        WaitTrails,
        /** "followgpx <file>": follows the track of a GPX file in the app's folder. */
        FollowGpx,
        /**
         * "menu <n>" chooses tile or row n of the LVGL menu or page that is shown (a main menu tile: its MenuAction
         * number), "menu back" goes back. LVGL reads keys and the pointer itself, so "key" and "pointer" don't reach it.
         */
        Menu
    };

    enum class TouchKind : uint8_t { Tap, Hold, Drag, Pinch, Twist };

    struct Step {
        Action action;
        uint32_t key;
        char name[48];
        double lat;
        double lon;
        int zoom;
        TouchKind touch;
        /** Tap, hold: x, y. Drag: x1, y1, x2, y2. Pinch: cx, cy, d1, d2. Twist: cx, cy, r, a1, a2. */
        float values[5];
        uint32_t durationMs;
    };

    ~DebugScript();
    /** Reads the whole script into memory. Call it on the I/O task. */
    bool open(const char* root);
    bool isActive() const { return text != nullptr; }
    /** Returns the next step once its wait is over, or Action::None. */
    Step next(uint32_t now);

private:
    char* text = nullptr;
    size_t position = 0;
    uint32_t resumeAt = 0;
};

} // namespace maps
