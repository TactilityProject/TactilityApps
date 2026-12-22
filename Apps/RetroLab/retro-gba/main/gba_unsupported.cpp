// SPDX-License-Identifier: GPL-3.0-only
/* Game Boy Advance is currently P4/host-only; S3 keeps a tiny placeholder binary so the
 * package manifest stays uniform and the launcher hides the GBA tab on S3. */
#include <tactility/log.h>

extern "C" int main(int, char**) {
    LOG_W("RetroLabGBA", "Game Boy Advance is not supported on ESP32-S3 in this build");
    return 1;
}
