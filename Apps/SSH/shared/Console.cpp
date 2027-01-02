// SPDX-License-Identifier: GPL-3.0-or-later
#include "Console.h"
#include "Buffer.h"

#include <stdio.h>
#include <termios.h>
#include <unistd.h>

namespace ssh_app {

void disableSignalKeys() {
    termios attributes {};
    if (tcgetattr(STDIN_FILENO, &attributes) == 0) {
        attributes.c_lflag &= ~ISIG;
        tcsetattr(STDIN_FILENO, TCSANOW, &attributes);
    }
}

bool readLine(const char* prompt, bool echo, char* out, size_t outSize) {
    fputs(prompt, stdout);
    fflush(stdout);
    size_t used = 0;
    // Characters typed beyond the capacity, so that backspace removes them first
    size_t excess = 0;
    while (true) {
        char c;
        if (read(STDIN_FILENO, &c, 1) != 1 || c == 0x03 || c == 0x04) {
            fputs("\n", stdout);
            fflush(stdout);
            Buffer::wipe(out, outSize);
            return false;
        }
        if (c == '\r' || c == '\n') break;
        const bool continuation = (c & 0xc0) == 0x80;
        if (c == 0x7f || c == 0x08) {
            if (excess > 0) {
                excess--;
                continue;
            }
            if (used == 0) continue;
            // A UTF-8 character is removed as a whole
            do {
                used--;
            } while (used > 0 && (out[used] & 0xc0) == 0x80);
            if (echo) fputs("\b \b", stdout);
        } else if (static_cast<unsigned char>(c) >= 0x20) {
            // A character is only taken when all of its bytes fit, so no part of it is echoed
            const auto byte = static_cast<unsigned char>(c);
            const size_t needed = continuation || byte < 0xc0 ? 1 : byte < 0xe0 ? 2 : byte < 0xf0 ? 3 : 4;
            if (excess == 0 && used + needed < outSize) {
                out[used++] = c;
                if (echo) fputc(c, stdout);
            } else if (!continuation || excess == 0) {
                excess++;
            }
        }
        fflush(stdout);
    }
    fputs("\n", stdout);
    if (excess > 0) {
        fflush(stdout);
        Buffer::wipe(out, outSize);
        fputs("The input is too long.\n", stderr);
        return false;
    }
    out[used] = '\0';
    fflush(stdout);
    return true;
}

}
