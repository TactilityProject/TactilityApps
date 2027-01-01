// SPDX-License-Identifier: GPL-3.0-only
#include "streamer.hpp"

#include <tactility/error.h>
#include <tactility/module.h>

extern "C" {

static error_t start() {
    // The USB transport starts on demand from the app.
    return ERROR_NONE;
}

static error_t stop() {
    return screenstreamer::stop();
}

static const ModuleSymbol symbols[] = {
    DEFINE_MODULE_SYMBOL(screenstreamer_start),
    DEFINE_MODULE_SYMBOL(screenstreamer_start_with_options),
    DEFINE_MODULE_SYMBOL(screenstreamer_stop),
    DEFINE_MODULE_SYMBOL(screenstreamer_get_status),
    MODULE_SYMBOL_TERMINATOR
};

static Module module = {
    .name = "screenstreamer",
    .start = start,
    .stop = stop,
    .drivers = nullptr,
    .symbols = symbols,
    .internal = nullptr,
};

// The entry point of a module returns its struct Module. The asm label keeps the symbol name of main for another return type.
#define ENTRY_NAME_INNER(name) #name
#define ENTRY_NAME(name) ENTRY_NAME_INNER(name)
Module* module_main(int argc, char* argv[]) __asm__(ENTRY_NAME(main));

Module* module_main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    return &module;
}

}
