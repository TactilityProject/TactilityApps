// SPDX-License-Identifier: GPL-3.0-or-later
#include "Console.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>
#include <cstring>
#include <unistd.h>

using namespace ssh_app;

static bool read8(const char* typed, char out[8]) {
    int fds[2];
    assert(pipe(fds) == 0);
    assert(write(fds[1], typed, strlen(typed)) == static_cast<ssize_t>(strlen(typed)));
    close(fds[1]);
    assert(dup2(fds[0], STDIN_FILENO) == STDIN_FILENO);
    close(fds[0]);
    return readLine("", false, out, 8);
}

static bool echoes(const char* typed, const char* expected) {
    FILE* capture = tmpfile();
    assert(capture != nullptr);
    fflush(stdout);
    const int console = dup(STDOUT_FILENO);
    assert(dup2(fileno(capture), STDOUT_FILENO) == STDOUT_FILENO);
    int fds[2];
    assert(pipe(fds) == 0);
    assert(write(fds[1], typed, strlen(typed)) == static_cast<ssize_t>(strlen(typed)));
    close(fds[1]);
    assert(dup2(fds[0], STDIN_FILENO) == STDIN_FILENO);
    close(fds[0]);
    char out[8];
    readLine("", true, out, sizeof(out));
    fflush(stdout);
    assert(dup2(console, STDOUT_FILENO) == STDOUT_FILENO);
    close(console);
    char shown[64] {};
    rewind(capture);
    const size_t size = fread(shown, 1, sizeof(shown) - 1, capture);
    fclose(capture);
    // The line ending follows the echoed input
    return size == strlen(expected) + 1 && memcmp(shown, expected, size - 1) == 0;
}

int main() {
    assert(echoes("ab\xc3\xa9\r", "ab\xc3\xa9"));
    assert(echoes("123456\xc3\xa9\r", "123456"));
    assert(echoes("12345\xe6\x97\xa5\r", "12345"));
    assert(echoes("123456\xc3\xa9\x7f\x7f\r", "123456\b \b"));

    char out[8];
    assert(read8("abc\r", out) && strcmp(out, "abc") == 0);
    assert(read8("1234567\r", out) && strcmp(out, "1234567") == 0);
    assert(read8("abX\x7f" "c\r", out) && strcmp(out, "abc") == 0);

    // Input that doesn't fit is an error, unless it was deleted again
    assert(!read8("12345678\r", out));
    assert(read8("12345678\x7f\r", out) && strcmp(out, "1234567") == 0);
    assert(read8("123456789\x7f\x7f\r", out) && strcmp(out, "1234567") == 0);
    assert(!read8("123456\xc3\xa9\r", out));
    assert(read8("123456\xc3\xa9\x7f\r", out) && strcmp(out, "123456") == 0);

    // Nothing that was typed stays behind after a failure
    const char zeros[8] {};
    for (const char* typed : { "secret\x03", "secret\x7f\x7f\x04", "secret", "12345678\r" }) {
        memset(out, 'z', sizeof(out));
        assert(!read8(typed, out));
        assert(memcmp(out, zeros, sizeof(out)) == 0);
    }
    puts("ConsoleTests passed");
}
