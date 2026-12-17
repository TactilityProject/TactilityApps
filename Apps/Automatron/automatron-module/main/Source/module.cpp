// SPDX-License-Identifier: GPL-3.0-or-later
#include "Actions.h"
#include "Input.h"
#include "Script.h"
#include "Ui.h"

#include <automatron.h>

#include <tactility/error.h>
#include <tactility/log.h>
#include <tactility/module.h>

extern "C" {

static constexpr auto* TAG = "Automatron";

static const AutomatronApi api = {
    .version = AUTOMATRON_API_VERSION,
    .session_create = actionSessionCreate,
    .session_destroy = actionSessionDestroy,
    .set_timeout = actionSetTimeout,
    .get_last_error = actionGetLastError,
    .app_start = actionAppStart,
    .app_stop = actionAppStop,
    .wait_app = actionWaitApp,
    .is_app_shown = actionIsAppShown,
    .find = actionFind,
    .count = actionCount,
    .wait_for = actionWaitFor,
    .wait_settled = actionWaitSettled,
    .click = actionClick,
    .long_press = actionLongPress,
    .tap = actionTap,
    .swipe = actionSwipe,
    .type_text = actionTypeText,
    .key = actionKey,
    .set_text = actionSetText,
    .dump = actionDump,
    .check = actionCheck,
    .get_results = actionGetResults,
    .run_script = scriptRun,
    .close_apps = actionCloseApps,
};

const AutomatronApi* automatron_get_api() {
    return &api;
}

static error_t start() {
    const error_t error = inputRegisterDrivers();
    if (error != ERROR_NONE) {
        LOG_E(TAG, "Could not register the input drivers: %s", error_to_string(error));
        return error;
    }
    return uiStart();
}

static error_t stop() {
    const error_t error = inputUnregisterDrivers();
    if (error != ERROR_NONE) {
        LOG_E(TAG, "Could not remove the virtual keyboard: %s", error_to_string(error));
        return error;
    }
    uiStop();
    return ERROR_NONE;
}

static const ModuleSymbol symbols[] = {
    DEFINE_MODULE_SYMBOL(automatron_get_api),
    MODULE_SYMBOL_TERMINATOR
};

static Module module = {
    .name = AUTOMATRON_MODULE_NAME,
    .start = start,
    .stop = stop,
    .drivers = nullptr,
    .symbols = symbols,
    .internal = nullptr,
};

// The entry point of a module returns its struct Module. The asm label keeps the symbol name of
// main for another return type.
#define ENTRY_NAME_INNER(name) #name
#define ENTRY_NAME(name) ENTRY_NAME_INNER(name)
Module* module_main(int argc, char* argv[]) __asm__(ENTRY_NAME(main));

Module* module_main(int, char*[]) {
    return &module;
}

}
