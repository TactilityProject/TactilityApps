// SPDX-License-Identifier: GPL-3.0-or-later
#include "Wire.h"
#include <cassert>
#include <cstdio>

using namespace ssh_app;

static void expectMpint(const uint8_t* in, size_t size, const uint8_t* expected, size_t expectedSize) {
    Buffer out;
    putMpint(out, in, size);
    assert(out.size() == expectedSize);
    assert(memcmp(out.data(), expected, expectedSize) == 0);
}

int main() {
    {
        Buffer out;
        putByte(out, 7);
        putU32(out, 0x01020304);
        putString(out, "abc");
        const uint8_t expected[] = { 7, 1, 2, 3, 4, 0, 0, 0, 3, 'a', 'b', 'c' };
        assert(out.size() == sizeof(expected) && memcmp(out.data(), expected, sizeof(expected)) == 0);
    }
    // RFC 4251 section 5
    {
        const uint8_t plain[] = { 0x09, 0xa3, 0x78, 0xf9, 0xb2, 0xe3, 0x32, 0xa7 };
        const uint8_t plainOut[] = { 0, 0, 0, 8, 0x09, 0xa3, 0x78, 0xf9, 0xb2, 0xe3, 0x32, 0xa7 };
        expectMpint(plain, sizeof(plain), plainOut, sizeof(plainOut));
        const uint8_t high[] = { 0x80 };
        const uint8_t highOut[] = { 0, 0, 0, 2, 0x00, 0x80 };
        expectMpint(high, 1, highOut, sizeof(highOut));
        const uint8_t zeros[] = { 0, 0 };
        const uint8_t zeroOut[] = { 0, 0, 0, 0 };
        expectMpint(zeros, 2, zeroOut, 4);
        const uint8_t leading[] = { 0, 0, 0x12 };
        const uint8_t leadingOut[] = { 0, 0, 0, 1, 0x12 };
        expectMpint(leading, 3, leadingOut, 5);
    }
    {
        const uint8_t data[] = { 9, 0, 0, 0, 2, 'h', 'i' };
        Reader reader(data, sizeof(data));
        assert(reader.byte() == 9);
        size_t size = 0;
        const uint8_t* text = reader.string(&size);
        assert(reader.ok() && size == 2 && memcmp(text, "hi", 2) == 0 && reader.remaining() == 0);
        reader.byte();
        assert(!reader.ok());
    }
    {
        // A length far past the end of the data
        const uint8_t data[] = { 0xff, 0xff, 0xff, 0xff, 'x' };
        Reader reader(data, sizeof(data));
        size_t size = 123;
        reader.string(&size);
        assert(!reader.ok() && size == 0);
        assert(reader.u32() == 0);
    }
    {
        const uint8_t data[] = { 0, 0, 0, 2, 'h', 'i' };
        Reader yes(data, sizeof(data));
        assert(yes.stringEquals("hi"));
        Reader no(data, sizeof(data));
        assert(!no.stringEquals("h"));
    }
    {
        const char* list = "publickey,password";
        auto* bytes = reinterpret_cast<const uint8_t*>(list);
        assert(nameListContains(bytes, strlen(list), "password"));
        assert(nameListContains(bytes, strlen(list), "publickey"));
        assert(!nameListContains(bytes, strlen(list), "pass"));
        assert(!nameListContains(bytes, strlen(list), "keyboard-interactive"));
        assert(!nameListContains(bytes, 0, "password"));
    }
    puts("WireTests passed");
}
