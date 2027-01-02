// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>

namespace mastodon {

// 32 random bytes produce a 43-character verifier.
void makePkce(const uint8_t random[32], std::string& verifier, std::string& challenge);

}
