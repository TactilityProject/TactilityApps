// SPDX-License-Identifier: GPL-3.0-or-later
#include "../main/Source/Random.h"

#include <crypt/primitives.h>

#include <cassert>

int main() {
    uint8_t bytes[40] = {};
    assert(mastodon::secureRandom(bytes, sizeof(bytes)));
    assert(bytes[0] == 0xab && bytes[39] == 0xab);
    assert(mastodon::randomKey() == "abababababababababababababababab");

    hostRandomFails = true;
    assert(!mastodon::secureRandom(bytes, sizeof(bytes)));
    assert(mastodon::randomKey().empty());
}
