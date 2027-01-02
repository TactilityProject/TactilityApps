// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
#include <string>

class Config {
public:
    static int DiskCtrl;
    static bool tapFPI;
    static bool flashload;
    static uint8_t lang;
};
