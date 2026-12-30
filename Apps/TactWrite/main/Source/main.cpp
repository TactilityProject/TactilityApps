#include "TactWrite.h"

#include <app/event.h>
#include <app/scheduler.h>

#include <lvgl/LvglLock.hpp>
#include <lvgl/lvgl.h>
#include <lvgl_window_manager/dialog.h>
#include <lvgl_window_manager/window_manager.h>

#include <tactility/check.h>
#include <tactility/concurrent/task_event_group.h>

#include <memory>

using namespace tactwrite;

extern "C" {

int main(int argc, char* argv[]) {
    AppInstanceId appInstanceId = app_scheduler_current_app_id();

    auto ctx = std::make_unique<Context>();
    ctx->appInstanceId = appInstanceId;

    struct TaskEventGroup eventGroup {};
    task_event_group_construct(&eventGroup);
    ctx->eventGroup = &eventGroup;

    // Bit the close dialogs signal to hand their result back to this loop
    uint32_t closeBit = 0;
    check(task_event_group_claim_bit(&eventGroup, &closeBit) == ERROR_NONE);
    ctx->closeBit = closeBit;

    // Bits the Open dialog and the autosave timer signal to hand work back here
    uint32_t openBit = 0;
    check(task_event_group_claim_bit(&eventGroup, &openBit) == ERROR_NONE);
    ctx->openBit = openBit;

    uint32_t autosaveBit = 0;
    check(task_event_group_claim_bit(&eventGroup, &autosaveBit) == ERROR_NONE);
    ctx->autosaveBit = autosaveBit;

    // Bit the startup restore prompt signals to hand its result back here
    uint32_t restoreBit = 0;
    check(task_event_group_claim_bit(&eventGroup, &restoreBit) == ERROR_NONE);
    ctx->restoreBit = restoreBit;

    struct AppEventSubscription sub {};
    check(app_event_subscribe(&sub, &eventGroup) == ERROR_NONE);

    // The autosave is not loaded up front: once the widgets exist, the loop asks
    // whether to resume it (see the restoreBit handling below).

    WindowId window = 0;
    // Without a window there is no way to close the app, so end
    bool shouldClose = window_manager_open(appInstanceId, &eventGroup, &window, nullptr) != ERROR_NONE;

    while (!shouldClose) {
        uint32_t flags = 0;
        task_event_group_wait_any(&eventGroup, &flags, portMAX_DELAY);

        if (flags & closeBit) {
            // A close dialog resolved; act on its result
            const int32_t result = ctx->closeResult;
            ctx->closeResult = kCloseNone;
            if (result == kCloseSaveDone) {
                // The Save As that completes the pending close succeeded
                ctx->closePromptPending = false;
                shouldClose = true;
            } else if (result == 1) {
                // Discard; the autosave below still preserves the session
                ctx->closePromptPending = false;
                shouldClose = true;
            } else if (result == 0) {
                // Save
                bool hasPath = false;
                bool saved = false;
                {
                    tt::LvglLock lock;
                    hasPath = !ctx->doc.path.empty();
                    if (hasPath) {
                        ctx->closePromptPending = false;
                        saveToPath(ctx.get(), ctx->doc.path);
                        saved = !ctx->doc.dirty;
                    }
                }
                if (hasPath) {
                    shouldClose = saved; // save failed (alerted): stay open
                } else {
                    // No file yet: ask for a name; onSavePicked completes the close.
                    // closePromptPending stays set: the Save As is the pending close.
                    ctx->closePendingSaveAs = true;
                    showSaveAsDialog(ctx.get());
                }
            } else {
                // Cancel or dismissed: stay open
                ctx->closePromptPending = false;
            }
            if (shouldClose) {
                continue;
            }
        }

        if (flags & openBit) {
            // The file dialog handed us a path on the dialog task; load and render
            // it here, on the app task, which has the stack for the parse
            std::string path;
            bool ok = false;
            {
                tt::LvglLock lock;
                path = ctx->openPath;
                ctx->openPath.clear();
                ok = openPickedDocument(ctx.get(), path);
            }
            if (!ok) {
                static const char* const buttons[] = {"OK"};
                window_manager_alert_dialog(appInstanceId, "Open failed", "Could not read that document.",
                                            buttons, 1, nullptr, nullptr);
            }
        }
        if (flags & autosaveBit) {
            // The autosave timer woke us; flush pending edits to the autosave file
            tt::LvglLock lock;
            if (ctx->autosavePending) {
                ctx->autosavePending = false;
                saveAutosave(ctx.get());
            }
        }

        if (flags & restoreBit) {
            // The startup prompt was answered; load the autosave if the user chose to
            if (ctx->restoreResult == 0) {
                tt::LvglLock lock;
                applyAutosaveRestore(ctx.get());
            }
            // "Start fresh" or dismissed: the empty document stays
        }

        WindowContent content {};
        bool widgetsNew = false;
        if (window_manager_begin(window, &content)) {
            widgetsNew = content.is_new;
            if (content.is_new) {
                createWidgets(content.root, ctx.get());
                lv_obj_add_event_cb(content.root, onDestroyWidgets, LV_EVENT_DELETE, ctx.get());
            }
            window_manager_end(window);
        }

        // Now that the widgets exist: offer to resume an autosave that holds content
        if (widgetsNew && !ctx->restorePrompted) {
            ctx->restorePrompted = true;
            if (hasAutosavedContent()) {
                static const char* const buttons[] = {"Load", "Start fresh"};
                if (window_manager_alert_dialog(appInstanceId, "Autosaved document",
                        "An autosaved document was found.\nLoad it?",
                        buttons, 2, onRestorePromptResult, ctx.get()) != ERROR_NONE) {
                    // cannot offer the autosave: the document stays fresh
                }
            }
        }

        struct AppEvent event;
        while (app_event_poll(&sub, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) {
                bool dirty = false;
                {
                    tt::LvglLock lock;
                    dirty = ctx->doc.dirty;
                }
                if (dirty && !ctx->closePromptPending) {
                    // Warn before closing; the dialog result resumes this loop
                    ctx->closePromptPending = true;
                    static const char* const buttons[] = {"Save", "Discard", "Cancel"};
                    if (window_manager_alert_dialog(appInstanceId, "Unsaved changes",
                            "The document has unsaved changes.\nSave before closing?",
                            buttons, 3, onClosePromptResult, ctx.get()) != ERROR_NONE) {
                        ctx->closePromptPending = false;
                        shouldClose = true; // cannot warn: do not trap the user
                    }
                } else if (!dirty) {
                    shouldClose = true;
                }
                // dirty with a prompt already pending: ignore the duplicate close
            }
            if (shouldClose) {
                break;
            }
        }
    }

    // Always autosave the session: the next start resumes from it
    {
        tt::LvglLock lock;
        saveAutosave(ctx.get());
    }

    window_manager_close(window);

    {
        tt::LvglLock lock;
        unloadFonts(ctx.get());
    }

    check(app_event_unsubscribe(&sub) == ERROR_NONE);
    task_event_group_destruct(&eventGroup);

    return 0;
}

}