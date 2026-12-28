// SPDX-License-Identifier: GPL-3.0-only
#include "Xpad.h"

#include <tactility/error.h>
#include <tactility/module.h>

extern "C" {

// The drivers are added in this order, and adding xpad_driver can start a controller that is connected already
static Driver* const drivers[] = {
    &xpad_gamepad_driver,
    &xpad_driver,
    nullptr
};

static Module module = {
    .name = "xpad",
    .start = nullptr,
    .stop = nullptr,
    .drivers = drivers,
    .symbols = nullptr,
    .internal = nullptr,
};

// The entry point of a module returns its struct Module. The asm label keeps the symbol name of main for another return type.
// The build renames main to app_main for the ELF loader, which is why the label goes through a macro.
#define ENTRY_NAME_INNER(name) #name
#define ENTRY_NAME(name) ENTRY_NAME_INNER(name)
Module* module_main(int argc, char* argv[]) __asm__(ENTRY_NAME(main));

Module* module_main(int argc, char* argv[]) {
    return &module;
}

}
