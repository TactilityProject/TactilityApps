// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <tactility/error.h>
#include <tactility/module.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Raised when the API or the automatron command changes, scripts compare it with "automatron --version" */
#define AUTOMATRON_API_VERSION 5
#define AUTOMATRON_PACKAGE_ID "tactility.automatron"
#define AUTOMATRON_MODULE_NAME "automatron"

/**
 * Holds the state of one automation run: the default timeout, the check results, the output and
 * the virtual touch device. The input devices are created on the first action that needs them.
 * The touch device is removed with the session. The keyboard is shared by all sessions and stays
 * until the module stops.
 */
typedef struct AutomatronSession AutomatronSession;

/** Receives every line of output (dump, print, check failures), including its newline. */
typedef void (*AutomatronOutputFn)(const char* text, void* context);

struct AutomatronObjectInfo {
    /** Class name without the "lv_" prefix, e.g. "button", "label", "list_button" */
    char type[32];
    /** Own text, or the text of the first child label of a clickable object. Truncated. */
    char text[128];
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
    bool visible;
    bool clickable;
    bool checked;
    bool disabled;
    bool focused;
};

/**
 * The functions of the module. Call them from an app task, never from the LVGL thread or while
 * holding the LVGL lock. A timeout of 0 uses the default timeout of the session.
 * Functions that fail describe the reason in get_last_error().
 */
struct AutomatronApi {
    uint32_t version;

    error_t (*session_create)(AutomatronOutputFn output, void* context, AutomatronSession** out_session);
    void (*session_destroy)(AutomatronSession* session);
    void (*set_timeout)(AutomatronSession* session, uint32_t timeout_ms);
    const char* (*get_last_error)(AutomatronSession* session);

    error_t (*app_start)(AutomatronSession* session, const char* app_id, int argc, const char* const argv[]);
    error_t (*app_stop)(AutomatronSession* session, const char* app_id);
    /** Waits until the app runs and no newer app with a window was started. */
    error_t (*wait_app)(AutomatronSession* session, const char* app_id, uint32_t timeout_ms);
    bool (*is_app_shown)(AutomatronSession* session, const char* app_id);

    /** Finds the first object that matches. @retval ERROR_NOT_FOUND nothing matches */
    error_t (*find)(AutomatronSession* session, const char* selector, struct AutomatronObjectInfo* out_info);
    error_t (*count)(AutomatronSession* session, const char* selector, size_t* out_count);
    error_t (*wait_for)(AutomatronSession* session, const char* selector, bool present, uint32_t timeout_ms);
    /** Waits until the topmost app and the visible objects didn't change for @a quiet_ms */
    error_t (*wait_settled)(AutomatronSession* session, uint32_t quiet_ms, uint32_t timeout_ms);

    error_t (*click)(AutomatronSession* session, const char* selector);
    error_t (*long_press)(AutomatronSession* session, const char* selector);
    error_t (*tap)(AutomatronSession* session, int32_t x, int32_t y);
    error_t (*swipe)(AutomatronSession* session, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t duration_ms);
    error_t (*type_text)(AutomatronSession* session, const char* text);
    /** @param codepoint a character or a CodePoint of <tactility/drivers/keyboard.h> */
    error_t (*key)(AutomatronSession* session, uint32_t codepoint);
    /** Sets the text of a textarea without focusing it */
    error_t (*set_text)(AutomatronSession* session, const char* selector, const char* text);

    /** Prints the tree below the matches of @a selector, or below the screen and top layer when NULL */
    error_t (*dump)(AutomatronSession* session, const char* selector);

    /** Counts a check as passed or failed. A failure prints "FAIL <description>". @return ok */
    bool (*check)(AutomatronSession* session, bool ok, const char* description);
    void (*get_results)(AutomatronSession* session, uint32_t* out_passed, uint32_t* out_failed);

    /**
     * Runs a script (see README.md). Failed checks don't stop it.
     * @param source_name used in messages, e.g. the file name
     * @retval ERROR_NONE the script ran to the end (checks may have failed)
     */
    error_t (*run_script)(AutomatronSession* session, const char* script, const char* source_name);

    /**
     * Stops every running app with a window except the oldest one (the launcher), so a test starts from the launcher.
     * Waits until they stopped.
     */
    error_t (*close_apps)(AutomatronSession* session);
};

/** The only symbol that the module exports. */
const struct AutomatronApi* automatron_get_api(void);

/**
 * Resolves the API and takes a reference on the module, so it can't stop while the API is used.
 * @return false when the module isn't started. Release with automatron_api_release() otherwise.
 */
static inline bool automatron_api_acquire(const struct AutomatronApi** out_api, struct Module** out_module) {
    uintptr_t address = 0;
    struct Module* module = NULL;
    if (!module_resolve_symbol_global_get("automatron_get_api", &address, &module)) {
        return false;
    }
    // Symbol lookup also finds stopped modules
    if (!module_is_started(module)) {
        module_put(module);
        return false;
    }
    const struct AutomatronApi* api = ((const struct AutomatronApi* (*)(void))address)();
    if (api == NULL || api->version != AUTOMATRON_API_VERSION) {
        module_put(module);
        return false;
    }
    *out_api = api;
    *out_module = module;
    return true;
}

static inline void automatron_api_release(struct Module* module) {
    module_put(module);
}

#ifdef __cplusplus
}
#endif
