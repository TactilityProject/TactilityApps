// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Keys.h"
#include "Transport.h"

namespace ssh_app {

/**
 * Logs in with the key (when not null), then keyboard-interactive or password prompts.
 * Prints the reason to stderr on failure.
 */
bool authenticate(Transport& transport, const char* user, const char* host, const KeyPair* key);

}
