#pragma once

#include <Tactility/Thread.h>

#include <lvgl.h>
#include <stdint.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

constexpr uint32_t MIN_WORDS = 4;
constexpr uint32_t MAX_WORDS = 12;
constexpr uint32_t DEFAULT_WORDS = 6;
/** One meter segment per possible word count */
constexpr uint32_t METER_SEGMENTS = MAX_WORDS - MIN_WORDS + 1;

struct Context {
    uint32_t appInstanceId;

    // Guarded by the LVGL lock
    uint32_t wordCount = DEFAULT_WORDS;
    std::vector<std::string> words;
    bool failed = false; // the word list couldn't be read

    // UI pointers (nulled when the widgets are destroyed)
    lv_obj_t* phraseLabel = nullptr;
    lv_obj_t* meter[METER_SEGMENTS] = {};
    lv_obj_t* strengthLabel = nullptr;
    lv_obj_t* countLabel = nullptr;

    // Picking words reads the word list, so it runs on its own thread
    std::unique_ptr<tt::Thread> jobThread = nullptr;
    std::atomic<bool> busy { false };
};

/** Builds the widgets of the window. Requires the LVGL lock. */
void dicewareCreateWidgets(lv_obj_t* parent, Context* ctx);
/** For LV_EVENT_DELETE of the window's root, before the other widgets are deleted */
void dicewareDestroyWidgets(lv_event_t* event);

/** Joins the background word-picking job, if any. Call once the window is torn down. */
void dicewareTeardown(Context* ctx);
