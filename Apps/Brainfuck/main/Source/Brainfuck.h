#pragma once

#include <app/instance.h>
#include <tactility/concurrent/task_event_group.h>

#include <lvgl.h>
#include <stdint.h>

#include <atomic>
#include <string>
#include <vector>

constexpr int TAPE_SIZE = 4096;
constexpr int MAX_OUTPUT = 2048;
constexpr int MAX_CYCLES = 2000000;

struct BfVM {
    uint8_t tape[TAPE_SIZE];
    int ptr;
    int pc;
    int cycles;
    char output[MAX_OUTPUT];
    int outLen;
    bool error;
    char errorMsg[64];
};

/** The items of the overflow menu */
enum class BfAction { New, Open, Save, SaveAs, Examples };

/** The dialog that is shown, if any */
enum class BfDialog { None, Menu, Examples };

struct Context {
    AppInstanceId appInstanceId = 0;
    BfVM vm = {};

    // The editor's text while the window has no widgets
    std::string code;
    /** The file that is being edited, empty for an unsaved one */
    std::string filePath;

    // A dialog's result is handled on the app task, which dialogBit wakes
    TaskEventGroup* eventGroup = nullptr;
    uint32_t dialogBit = 0;
    std::atomic<BfDialog> dialog { BfDialog::None };
    std::atomic<int32_t> dialogResult { -1 };
    /** The actions of the items of the menu that is shown */
    std::vector<BfAction> menuActions;

    // The file dialog. Its result is handled on the app task, which fileBit wakes.
    uint32_t fileBit = 0;
    bool fileSaving = false;
    /** Set from showing the file dialog until its result was used. Only used by the app task. */
    bool filePending = false;
    std::string pickedPath;

    // UI pointers (nulled when the widgets are destroyed)
    lv_obj_t* toolbar = nullptr;
    lv_obj_t* inputTa = nullptr;
    lv_obj_t* outputTa = nullptr;
    lv_obj_t* statusline = nullptr;
};

/** Builds the widgets of the window. Requires the LVGL lock. */
void brainfuckCreateWidgets(lv_obj_t* parent, Context* ctx);
/** For LV_EVENT_DELETE of the window's root, before the other widgets are deleted */
void brainfuckDestroyWidgets(lv_event_t* event);

// Call on the app task, without the LVGL lock

void brainfuckDialogResult(Context* ctx);
void brainfuckFileResult(Context* ctx);
