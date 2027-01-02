// SPDX-License-Identifier: GPL-3.0-or-later
#include "TerminalFilter.h"
#include <cassert>
#include <cstdio>

using namespace ssh_app;

// Feeds the chunks in order. Returns false when a chunk asked to disconnect.
static bool type(EscapeFilter& filter, const char* text, Buffer& out) {
    return filter.process(reinterpret_cast<const uint8_t*>(text), strlen(text), out);
}

static bool is(const Buffer& out, const char* expected) {
    return out.size() == strlen(expected) && (out.size() == 0 || memcmp(out.data(), expected, out.size()) == 0);
}

int main() {
    { EscapeFilter f; Buffer out; assert(type(f, "ls\r", out) && is(out, "ls\r")); }
    { EscapeFilter f; Buffer out; assert(!type(f, "~.", out) && is(out, "")); }
    { EscapeFilter f; Buffer out; assert(type(f, "ls\r~", out)); assert(!type(f, ".", out) && is(out, "ls\r")); }
    { EscapeFilter f; Buffer out; assert(type(f, "a~.", out) && is(out, "a~.")); }
    { EscapeFilter f; Buffer out; assert(type(f, "~~.", out) && is(out, "~.")); }
    { EscapeFilter f; Buffer out; assert(type(f, "~/x", out) && is(out, "~/x")); }
    { EscapeFilter f; Buffer out; assert(type(f, "\x03", out) && is(out, "\x03")); }

    auto feed = [](LineFeedFilter& f, const char* text, Buffer& out) {
        f.process(reinterpret_cast<const uint8_t*>(text), strlen(text), out);
    };
    { LineFeedFilter f; Buffer out; feed(f, "a\r\nb", out); assert(is(out, "a\r\nb")); }
    { LineFeedFilter f; Buffer out; feed(f, "a\nb", out); assert(is(out, "a\x1b" "Db")); }
    { LineFeedFilter f; Buffer out; feed(f, "a\r", out); feed(f, "\nb", out); assert(is(out, "a\r\nb")); }
    { LineFeedFilter f; Buffer out; feed(f, "\n\n", out); assert(is(out, "\x1b" "D\x1b" "D")); }

    char text[16];
    const uint8_t hostile[] = "hi\x1b[2J\x07\r\nok\x7f";
    sanitize(hostile, sizeof(hostile) - 1, text, sizeof(text));
    assert(strcmp(text, "hi[2J\nok") == 0);
    sanitize(reinterpret_cast<const uint8_t*>("abcdef"), 6, text, 4);
    assert(strcmp(text, "abc") == 0);

    auto clean = [](const char* input, const char* expected, size_t outSize) {
        char out[32];
        sanitize(reinterpret_cast<const uint8_t*>(input), strlen(input), out, outSize);
        return strcmp(out, expected) == 0;
    };
    // Removing a byte must not join its neighbours into a C1 control character
    assert(clean("\xc2\x1b\x9b" "2J", "2J", 32));
    assert(clean("\xc2\xc2\x9b\x9b" "x", "x", 32));
    assert(clean("a\x9b" "b", "ab", 32));
    assert(clean("\xc3\xa9 \xe6\x97\xa5 \xf0\x9f\x98\x80\n", "\xc3\xa9 \xe6\x97\xa5 \xf0\x9f\x98\x80\n", 32));
    assert(clean("a\xe6\x97", "a", 32));
    assert(clean("\xc0\x9b" "a\xed\xa0\x80" "b", "ab", 32));
    // A character that doesn't fit is left out as a whole
    assert(clean("ab\xe6\x97\xa5", "ab", 5));

    puts("TerminalFilterTests passed");
}
