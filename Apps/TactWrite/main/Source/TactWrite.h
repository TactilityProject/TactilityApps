// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Document.h"

#include <app/instance.h>
#include <tactility/concurrent/task_event_group.h>

#include <lvgl.h>

namespace tactwrite {

/** Must match manifest.properties' id. */
inline constexpr const char* kAppId = "tactility.tactwrite";

/**
 * Close-flow result codes. The unsaved-changes prompt answers with its button
 * index (0 = Save, 1 = Discard, 2 = Cancel, -1 = dismissed); the negative codes
 * below are internal hand-offs between the close dialogs and the main loop.
 */
inline constexpr int32_t kCloseNone = -100;
inline constexpr int32_t kCloseSaveDone = -101;

/**
 * Shared state between the app task and the LVGL task. Everything here is
 * guarded by the LVGL lock, except the event group plumbing.
 */
struct Context {
    AppInstanceId appInstanceId = 0;
    TaskEventGroup* eventGroup = nullptr;

    // Widgets. Null while the window is not shown; the destroy handler nulls them.
    lv_obj_t* root = nullptr;
    lv_obj_t* toolbar = nullptr;
    lv_obj_t* docScroll = nullptr;
    lv_obj_t* docPage = nullptr;
    lv_obj_t* editor = nullptr; // textarea for the selected paragraph
    lv_obj_t* saveButton = nullptr;
    lv_obj_t* btnBold = nullptr;
    lv_obj_t* btnItalic = nullptr;
    lv_obj_t* btnAlign[3] = {nullptr, nullptr, nullptr};
    lv_obj_t* btnSmaller = nullptr;
    lv_obj_t* btnLarger = nullptr;
    lv_obj_t* btnAdd = nullptr;
    lv_obj_t* btnDelete = nullptr;

    // Margins overlay widgets, valid while the overlay is shown.
    lv_obj_t* marginSliders[4] = {nullptr, nullptr, nullptr, nullptr};
    lv_obj_t* marginValues[4] = {nullptr, nullptr, nullptr, nullptr};

    // Runtime-loaded fonts: [size 0=16px, 1=20px, 2=28px][style 0=regular, 1=bold, 2=italic, 3=bold_italic].
    lv_font_t* fonts[3][4] = {};
    bool fontsLoaded = false;

    Document doc;
    /** Index of the paragraph being edited; the editor shows and edits this one. */
    int32_t selected = 0;
    /** Set while the editor text is set programmatically, so VALUE_CHANGED does not write back. */
    bool settingEditor = false;
    /** Write state: formatting applied to text typed from now on. */
    bool curBold = false;
    bool curItalic = false;
    /** The editor text as of the last processed change; the base for diffs. */
    std::string lastEditorText;
    /** True when the editor text changed during the current key press. The KEY
     *  handler uses it to tell a backspace that emptied the paragraph from one
     *  pressed on an already-empty paragraph (the latter deletes the paragraph). */
    bool editorValueJustChanged = false;

    // --- Close flow (see main.cpp): the dialogs hand their result to the main
    // loop through these fields and wake it by signalling closeBit. ---
    /** True while the unsaved-changes prompt or its follow-up Save As is pending. */
    bool closePromptPending = false;
    /** True while the Save As dialog that completes a pending close is shown. */
    bool closePendingSaveAs = false;
    /** Result code handed to the main loop by a close dialog. */
    int32_t closeResult = kCloseNone;
    /** Event-group bit the close dialogs signal; claimed and owned by the main loop. */
    uint32_t closeBit = 0;

    // --- Open flow: the file dialog hands the picked path to the main loop,
    // which performs the load and render on the app task. Parsing a document
    // plus rebuilding the widget tree overflows the dialog task's small stack. ---
    /** Path picked in the Open dialog, waiting for the main loop to load it. */
    std::string openPath;
    /** Event-group bit the Open dialog signals; claimed and owned by the main loop. */
    uint32_t openBit = 0;

    // --- Periodic autosave: an LVGL timer wakes the main loop to flush edits
    // to the autosave file, so a crash loses at most a few seconds of work. ---
    /** True while the document holds changes not yet written to the autosave file. */
    bool autosavePending = false;
    /** Event-group bit the autosave timer signals; claimed and owned by the main loop. */
    uint32_t autosaveBit = 0;
    /** Periodic autosave timer; created with the widgets, deleted with them. */
    lv_timer_t* autosaveTimer = nullptr;

    // --- Startup restore: the main loop offers to load an autosave that holds
    // content. The dialog hands its result back here and wakes the loop by
    // signalling restoreBit. ---
    /** Restore prompt result: 0 = load, 1 = start fresh, -1 = dismissed. */
    int32_t restoreResult = -1;
    /** Event-group bit the restore dialog signals; claimed and owned by the main loop. */
    uint32_t restoreBit = 0;
    /** True once the startup restore prompt has been offered. */
    bool restorePrompted = false;
};

// --- main.cpp ---

/** Loads the autosave of the previous session into @a ctx->doc, if there is one. */
void loadAutosave(Context* ctx);

/** Writes @a ctx->doc to the autosave file. The LVGL lock must be held. */
void saveAutosave(Context* ctx);

/** Saves @a ctx->doc to @a path (.tdoc or .docx by extension). The LVGL lock must be held. */
void saveToPath(Context* ctx, const std::string& path);

/** Shows the Save As file dialog; picking a name runs onSavePicked. Any task, no lock needed. */
void showSaveAsDialog(Context* ctx);

/** Result callback of the unsaved-changes close prompt. Runs on the dialog task, no lock. */
void onClosePromptResult(int32_t index, void* userData);
/** Loads @a path into the document and re-renders it. The LVGL lock must be
 *  held. Returns false when the file cannot be read or parsed. */
bool openPickedDocument(Context* ctx, const std::string& path);

/** True when the autosave file exists and holds at least one non-empty
 *  paragraph. Reads the file only; no LVGL lock needed. Runs on the app task. */
bool hasAutosavedContent();

/** Loads the autosave into the document and re-renders it (the "load" choice of
 *  the startup prompt). The LVGL lock must be held. */
void applyAutosaveRestore(Context* ctx);

/** Result callback of the startup restore prompt. Runs on the dialog task, no lock. */
void onRestorePromptResult(int32_t index, void* userData);

// --- TactWrite.cpp ---

void createWidgets(lv_obj_t* root, Context* ctx);
void onDestroyWidgets(lv_event_t* e);

/** Frees the runtime-loaded fonts. The LVGL lock must be held. */
void unloadFonts(Context* ctx);

} // namespace tactwrite