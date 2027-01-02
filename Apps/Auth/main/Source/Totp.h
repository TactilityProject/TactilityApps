// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Account.h"

namespace auth {

/** Writes the RFC 6238 code of the account at the given UTC time. */
[[nodiscard]] bool totpCode(const Account& account, uint64_t unixSeconds, char code[CODE_SIZE]);

}
