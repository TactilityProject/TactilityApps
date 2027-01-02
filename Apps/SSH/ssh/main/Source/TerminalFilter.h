// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Buffer.h"

namespace ssh_app {

/** Handles the "~" escapes in typed input: "~." disconnects, "~~" sends one "~" */
class EscapeFilter {
    bool lineStart = true;
    bool tilde = false;

public:
    /**
     * Appends the bytes to send to `out`.
     * @return false when the user asked to disconnect
     */
    bool process(const uint8_t* data, size_t size, Buffer& out);
};

/** Rewrites a bare LF to IND (ESC D), for a terminal that shows every LF as CRLF */
class LineFeedFilter {
    bool afterReturn = false;

public:
    void process(const uint8_t* data, size_t size, Buffer& out);
};

/** Copies text from the server without control characters. Line feeds are kept. NUL-terminates. */
void sanitize(const uint8_t* text, size_t size, char* out, size_t outSize);

}
