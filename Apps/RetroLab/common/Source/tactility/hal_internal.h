// SPDX-License-Identifier: GPL-3.0-only
/* Shared internal state and declarations for the Retro Lab Tactility HAL sources. */
#pragma once

#include <retrolab/hal.h>
#include <retrolab/settings.h>

#include <app/event.h>
#include <app/paths.h>
#include <app/scheduler.h>

#include <gfx/Gfx.h>

#include <tactility/concurrent/task_event_group.h>
#include <tactility/device.h>
#include <tactility/drivers/audio_stream.h>
#include <tactility/drivers/display.h>
#include <tactility/drivers/gamepad.h>
#include <tactility/drivers/keyboard.h>
#include <tactility/drivers/touch.h>
#include <tactility/drivers/trackball.h>
#include <tactility/filesystem/directory.h>
#include <tactility/freertos/freertos.h>
#include <tactility/freertos/queue.h>
#include <tactility/freertos/semphr.h>
#include <tactility/freertos/task.h>
#include <tactility/log.h>
#include <tactility/memory.h>
#include <tactility/time.h>

#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#include <soc/soc_caps.h>
#if defined(SOC_PPA_SUPPORTED) && SOC_PPA_SUPPORTED
#include <driver/ppa.h>
#define RG_HAS_PPA 1
#else
#define RG_HAS_PPA 0
#endif
#else
#define RG_HAS_PPA 0
#endif

#include <algorithm>
#include <atomic>
#include <cinttypes>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#ifndef RETROLAB_APP_ID
#define RETROLAB_APP_ID "tactility.retrolab.launcher"
#endif
#ifndef RETROLAB_PACKAGE_ID
#define RETROLAB_PACKAGE_ID "tactility.retrolab"
#endif

namespace retrolab_hal {

constexpr auto* TAG = "RetroLabHal";

// Set when the direct SPI presentation path is active (T-Deck Plus and similar panels).
inline bool gDirectMode = false;
// Set when the async hardware-framebuffer presentation path is active (Tab5 and similar panels).
inline bool gHwFbMode = false;

constexpr uint32_t TRACKBALL_HOLD_MS = 140;
constexpr int MAX_POINTS = 5;
constexpr uint32_t TOUCH_RELEASE_FRAMES = 0;

// --- audio ---------------------------------------------------------------------------------------

constexpr size_t AUDIO_RING_FRAMES = 8192; // 32 KiB at 32 kHz stereo s16 (125-185 ms) 
constexpr uint32_t AUDIO_RING_MASK = AUDIO_RING_FRAMES - 1;
constexpr size_t AUDIO_CHUNK_FRAMES = 256;
constexpr uint32_t AUDIO_TASK_STACK = 6144;
constexpr UBaseType_t AUDIO_TASK_PRIORITY = configMAX_PRIORITIES > 10 ? 10 : configMAX_PRIORITIES - 1;

constexpr uint32_t AUDIO_STREAM_RATE = 44100;

struct AudioState {
    int16_t* ring = nullptr;
    uint8_t channels = 1;
    uint32_t inputRate = AUDIO_STREAM_RATE;
    std::atomic<uint8_t> volume { 100 };
    std::atomic<bool> muted { false };
    std::atomic<uint32_t> writeIndex { 0 };
    std::atomic<uint32_t> readIndex { 0 };
    // Core-reported emulation speed for the adaptive resampler, in Q16 (65536 = 1.0).
    std::atomic<uint32_t> rateScaleQ16 { 65536 };
    std::atomic<bool> stopRequested { false };
    std::atomic<bool> running { false };
    bool warnedDrop = false;
    SemaphoreHandle_t wake = nullptr;
    SemaphoreHandle_t stopped = nullptr;
    TaskHandle_t task = nullptr;
    Device* streamDevice = nullptr;
    AudioStreamConfig streamConfig {};
};

inline AudioState gAudio;

struct HeldKey {
    uint32_t identity;
    uint32_t code;
    uint32_t keyBit;
    uint8_t modifiers;
    uint8_t hidKeycode;
    uint8_t releaseFrames;
    bool pressed;
};

struct InputState {
    Device* touch = nullptr;
    HeldKey heldKeys[16] {};
    int heldKeyCount = 0;
    uint32_t keyMask = 0;
    uint32_t trackballLeftUntil = 0;
    uint32_t trackballRightUntil = 0;
    uint32_t trackballUpUntil = 0;
    uint32_t trackballDownUntil = 0;
    uint32_t controllerMask = 0;
    bool trackballButton = false;
    uint32_t touchMask = 0;
    bool touchExit = false;
    int touchPoints[MAX_POINTS][2] {};
    int touchPointCount = 0;
};

struct TouchLayout {
    int spaceW = 0;
    int spaceH = 0;
    int unit = 0;
    int margin = 0;
    int dpadCell = 0;
    int dpadX = 0;
    int dpadY = 0;
    int aCx = 0, aCy = 0, aR = 0;
    int bCx = 0, bCy = 0, bR = 0;
    int selX = 0, selY = 0, selW = 0, selH = 0;
    int startX = 0, startY = 0, startW = 0, startH = 0;
    int lX = 0, lY = 0, lW = 0, lH = 0;
    int rX = 0, rY = 0, rW = 0, rH = 0;
    int exitX = 0, exitY = 0, exitW = 0, exitH = 0;
    int textScale = 1;
    int buttonTextScale = 1;
    bool sideMargins = false;
};

inline InputState gInput;
inline bool gInitialized = false;
inline bool gExitRequested = false;

struct TouchLayoutParams {
    int spaceW = 0;
    int spaceH = 0;
    bool hasGameRect = false;
    gfx::Rect gameRect {};
};
inline TouchLayoutParams gTouchLayoutParams {};

inline uint32_t gKeyBindings[RG_SETTINGS_KEYMAP_COUNT] = {
    'w', 's', 'a', 'd', 'z', 'x', 10, '\b'
};
inline uint8_t gGamepadBindings[RG_SETTINGS_KEYMAP_COUNT] = {
    11, 12, 13, 14, 0, 1, 6, 4
};
inline uint8_t gTouchOverlayMode = 0; // 0 auto, 1 always, 2 off
inline bool gTouchShoulders = false;
inline bool gTouchLeftHanded = false;
// While the shared pause menu owns the display, the game touch overlay is suppressed and touch
// is routed to direct menu taps (core-frame coordinates) instead of virtual game buttons.
inline bool gMenuMode = false;
inline bool gMenuTouchDown = false;
inline bool gMenuTouchIgnore = false;
inline int gMenuTouchStartX = 0;
inline int gMenuTouchStartY = 0;
inline int gMenuTouchLastX = 0;
inline int gMenuTouchLastY = 0;
inline uint32_t gMenuTouchStartMs = 0;
inline uint8_t gVideoScaleMode = 0; // 0 fit, 1 integer
inline uint8_t gVideoSmoothMode = 0; // 0 auto, 1 on, 2 off
inline uint8_t gFrameSkipMode = 0; // 0 auto, 1 off, 2 half

constexpr int RAW_KEY_QUEUE_SIZE = 8;
inline uint32_t gRawKeyQueue[RAW_KEY_QUEUE_SIZE] {};
inline int gRawKeyHead = 0;
inline int gRawKeyCount = 0;

constexpr uint16_t OVERLAY_WHITE = 0xFFFF;
constexpr uint16_t OVERLAY_RED = 0xF800;
constexpr uint16_t OVERLAY_PRESSED = 0x9000;

inline TaskEventGroup gEventGroup {};
inline AppEventSubscription gEventSubscription {};
inline bool gEventSubscribed = false;

inline uint16_t* gFramebuffer = nullptr;
inline PixelBuffer* gFrameView = nullptr;
inline uint16_t gWidth = 0;  // emulator frame
inline uint16_t gHeight = 0;
// Logical presentation coordinates for overlay drawing and touch hit-testing. On the fallback
// path this is the core frame itself; on the direct SPI path it is the composed game rectangle.
inline int gPresentWidth = 0;
inline int gPresentHeight = 0;
inline gfx::Rect gFrameRect {};
inline gfx::Rect gHwFbViewGameRect {};
inline int gRotationTurns = 0;
inline int gPanelWidth = 0;
inline int gPanelHeight = 0;
inline int gViewWidth = 0;
inline int gViewHeight = 0;
inline TouchLayout gTouchLayout {};
inline bool gTouchPanelOverlay = false;
inline bool gTouchOverlayVisible = false;
inline bool gOverlayErasePending = false;
inline int gOverlayEraseFrames = 0;
inline uint32_t gLastTouchMs = 0;
constexpr uint32_t TOUCH_OVERLAY_HIDE_MS = 3000;

// --- generic fallback presenter (own software scale/rotate; no Gfx Target) ---------------------
inline Device* gFallbackDisplay = nullptr;
inline PixelBuffer* gFallbackOutput = nullptr;
inline int gFallbackPanelW = 0;
inline int gFallbackPanelH = 0;
inline enum DisplayColorFormat gFallbackFormat = DISPLAY_COLOR_FORMAT_RGB565;
inline bool gFallbackSmooth = false;
inline bool gFallbackSwapAxes = false;
inline int* gFallbackMapX = nullptr;
inline int* gFallbackMapY = nullptr;
inline float* gFallbackMapXF = nullptr;
inline float* gFallbackMapYF = nullptr;
inline uint32_t gFallbackFrameCount = 0;
inline uint64_t gFallbackPresentTotalUs = 0;

// Direct SPI-panel path (native landscape, RGB565-family panel): our own render buffers and an
// async display worker, bypassing Gfx's full-frame/band copies so presentation overlaps
// emulation. Used on T-Deck Plus (S3 + ST7789); PPA/hardware-framebuffer panels keep Gfx.
inline Device* gDirectDisplay = nullptr;
inline int gDirectPanelWidth = 0;
inline int gDirectPanelHeight = 0;
inline int gDirectOutX = 0;
inline int gDirectOutY = 0;
inline int gDirectOutW = 0;
inline int gDirectOutH = 0;
inline bool gDirectOneToOne = false;
inline int gDirectAcquiredSlot = -1;
inline enum DisplayColorFormat gDirectFormat = DISPLAY_COLOR_FORMAT_RGB565;
inline uint16_t* gDirectFrames[2] = {};
inline PixelBuffer* gDirectViews[2] = {};
// For scaled direct output (e.g. GB 160x144 -> 240x216 on T-Deck), the core renders into these
// double-buffered source frames and the worker scales into the internal DMA band while pushing.
// This keeps the expensive scaled/output writes off the emulator's core.
inline uint16_t* gDirectSrcFrames[2] = {};
inline PixelBuffer* gDirectSrcViews[2] = {};
inline bool gDirectScaledFrames = false;
inline int gDirectSrcNextSlot = 0;
inline int gDirectSrcAcquiredSlot = -1;
// Pre-rasterized direct-path overlay: compact per-row spans rebuilt only when the touch state
// changes, then blended into each internal DMA band (never into PSRAM frame slots).
constexpr uint8_t OVL_NONE = 0;
constexpr uint8_t OVL_BLACK70 = 1;
constexpr uint8_t OVL_RED120 = 2;
constexpr uint8_t OVL_WHITE_OPAQUE = 3;
constexpr uint8_t OVL_RED_OPAQUE = 4;
struct OverlaySpan {
    uint16_t x;
    uint16_t len;
    uint8_t kind;
    uint8_t pad;
};
inline uint8_t* gDirectOverlayDesc = nullptr;
inline OverlaySpan* gDirectOverlaySpans = nullptr;
inline uint16_t* gDirectOverlayRowStart = nullptr;
inline int gDirectOverlaySpanCapacity = 0;
inline uint32_t gDirectOverlayCachedMask = 0;
inline bool gDirectOverlayCachedExit = false;
inline bool gDirectOverlayCacheValid = false;
struct DirectJob {
    int slot;
    bool scaled;
    bool overlayVisible;
    uint32_t touchMask;
    bool touchExit;
};
inline uint16_t* gDirectXMap = nullptr;
inline uint16_t* gDirectYMap = nullptr;
inline uint8_t* gDirectBand = nullptr;
inline int gDirectBandRows = 0;
inline SemaphoreHandle_t gDirectFree[2] = {};
inline SemaphoreHandle_t gDirectSrcFree[2] = {};
inline QueueHandle_t gDirectQueue = nullptr;
inline SemaphoreHandle_t gDirectStopped = nullptr;
inline TaskHandle_t gDirectTask = nullptr;
inline std::atomic<bool> gDirectStop { false };
inline int gDirectNextSlot = 0;
inline std::atomic<uint32_t> gDirectDropped { 0 };
// App-task-only compose stats and worker-task-only push stats (plain fields: each has one writer;
// only approximate values are printed, so torn 64-bit reads on 32-bit cores are harmless).
inline uint32_t gDirectComposeCount = 0;
inline uint64_t gDirectComposeUs = 0;
inline uint64_t gDirectScaleUs = 0;

// Hardware-framebuffer async path (e.g. MIPI DSI panels such as the Tab5): the emulator writes
// its core frame, then a worker task scales/rotates it into one of the panel's own frame buffers
// and hands that buffer to the display while the emulator starts the next frame.
inline Device* gHwFbDisplay = nullptr;
inline int gHwFbPanelW = 0;
inline int gHwFbPanelH = 0;
inline void* gHwFbBuffers[2] = {};
inline PixelBuffer* gHwFbViews[2] = {};
inline uint16_t* gHwFbSrcFrames[2] = {};
inline PixelBuffer* gHwFbSrcViews[2] = {};
inline uint16_t* gHwFbRow = nullptr;
inline int gHwFbScale = 0;
inline int gHwFbDstX = 0;
inline int gHwFbDstY = 0;
inline int gHwFbDstW = 0;
inline int gHwFbDstH = 0;
inline SemaphoreHandle_t gHwFbSrcFree[2] = {};
inline QueueHandle_t gHwFbQueue = nullptr;
inline SemaphoreHandle_t gHwFbStopped = nullptr;
inline TaskHandle_t gHwFbTask = nullptr;
inline std::atomic<bool> gHwFbStop { false };
inline int gHwFbNextSlot = 0;
inline int gHwFbNextFb = 0;
inline int gHwFbAcquiredSlot = -1;
inline std::atomic<uint32_t> gHwFbDropped { 0 };
inline uint32_t gHwFbJobCount = 0;
inline uint64_t gHwFbComposeUs = 0;
inline uint64_t gHwFbPresentUs = 0;
inline bool gHwFbOverlayOn[2] = {};
inline uint32_t gHwFbOverlayMask[2] = {};
inline bool gHwFbOverlayExit[2] = {};
inline bool gHwFbOverlayEraseAll[2] = {};
inline void* gHwFbPpaClient = nullptr;

struct HwFbJob {
    int srcSlot;
    int fbIndex;
    bool overlayVisible;
    bool overlayErase;
    uint32_t touchMask;
    bool touchExit;
};

inline bool isRgb565Format(enum DisplayColorFormat format) {
    return format == DISPLAY_COLOR_FORMAT_RGB565 || format == DISPLAY_COLOR_FORMAT_BGR565 ||
        format == DISPLAY_COLOR_FORMAT_RGB565_SWAPPED || format == DISPLAY_COLOR_FORMAT_BGR565_SWAPPED;
}

// --- audio ---------------------------------------------------------------------------------------
bool startAudio(uint32_t sampleRate, uint8_t channels);
void stopAudio();

// --- input and touch layout -----------------------------------------------------------------------
void loadInputOptions();
void pollInput();
void pollEvents();
void hideTouchOverlay();
void invalidateTouchOverlayCaches();
void rebuildTouchLayout();
void applyTouchLayout(int spaceW, int spaceH, const gfx::Rect* gameRect);
TouchLayout computeTouchLayout(int spaceW, int spaceH, const gfx::Rect* gameRect);
bool mapPanelToCore(uint16_t panelX, uint16_t panelY, int& outX, int& outY);
bool readFirstTouchPoint(uint16_t& outX, uint16_t& outY);
int clampInt(int value, int low, int high);
int textWidth(const char* text, int scale);
gfx::Rect viewRectToPanel(const gfx::Rect& rect, int panelW, int panelH, int rotation);

// --- overlay drawing ------------------------------------------------------------------------------
void drawTouchOverlayPanel(gfx::Surface& surface, uint32_t mask, bool exitPressed);
void drawTouchOverlayPanelMargins(gfx::Surface& surface, uint32_t mask, bool exitPressed);
void eraseTouchOverlayPanelMargins(gfx::Surface& surface);
void drawTouchOverlayAlpha(gfx::Surface& surface, const TouchLayout& layout, uint32_t mask, bool exitPressed);
void drawHwFbOverlayInSource(PixelBuffer* sourceView, uint32_t mask, bool exitPressed);
void alignHwFbOverlappingControlsToSource(const gfx::Rect& game, int srcW, int srcH);
bool touchControlOverlapsGame(int x, int y, int w, int h);

// --- presentation backends ------------------------------------------------------------------------
void freeFallbackBuffers();
void releaseFallbackResources();
bool setupFallbackPresent(Device* display, int panelW, int panelH, enum DisplayColorFormat format, bool smooth);
void presentFallbackFrame();

bool setupDirectPresent(Device* display, int panelW, int panelH, enum DisplayColorFormat format);
void shutdownDirectPresent();
void releaseDirectResources();
void buildDirectOverlayCache(int width, int height, const TouchLayout& layout, uint32_t mask, bool exitPressed);
void applyDirectOverlayBand(uint16_t* band, int width, int bandY0, int bandRows);
void composeDirectFrame(uint16_t* dst);

bool setupHwFbPresent(Device* display, int panelW, int panelH);
void shutdownHwFbPresent();
void releaseHwFbResources();
void presentHwFbFrame();

} // namespace retrolab_hal
