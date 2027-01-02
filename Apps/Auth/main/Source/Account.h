// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace auth {

constexpr size_t NAME_SIZE = 96;
constexpr size_t SECRET_MAX = 128;
constexpr size_t CODE_SIZE = 9;

enum class Algorithm : uint8_t { Sha1, Sha256, Sha512 };

struct Account {
    char name[NAME_SIZE] = {};
    uint8_t secret[SECRET_MAX] = {};
    uint8_t secretLength = 0;
    Algorithm algorithm = Algorithm::Sha1;
    uint8_t digits = 6;
    uint32_t period = 30;
};

/** Two accounts with the same name and secret are stored once. */
inline bool isSameAccount(const Account& first, const Account& second) {
    return strcmp(first.name, second.name) == 0 && first.secretLength == second.secretLength &&
        memcmp(first.secret, second.secret, first.secretLength) == 0;
}

}
