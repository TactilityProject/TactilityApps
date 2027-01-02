// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Account.h"

namespace auth {

enum class ImportResult { Ok, Invalid, Unsupported };

/** Reads a decimal query parameter. @return false when it's absent, malformed or out of range */
bool findNumber(const char* query, const char* name, uint32_t minimum, uint32_t maximum, uint32_t& value);

/** Builds a TOTP account with the default settings from a typed name and Base32 secret. */
ImportResult importSecret(const char* name, const char* secret, Account& account);

/** Parses an otpauth://totp/ link. */
ImportResult importUri(const char* uri, Account& account);

using AccountSink = void (*)(const Account& account, void* context);

/**
 * Parses an otpauth:// or otpauth-migration:// link and passes each account to the sink.
 * @param[out] skipped accounts of a type or algorithm that isn't supported
 * @return Invalid when the link is malformed, in which case the sink isn't called
 */
ImportResult importLink(const char* link, AccountSink sink, void* context, int& skipped);

/** Imports a value sent by a person: a link, or else a Base32 secret for an account with the given name. */
ImportResult importText(const char* name, const char* value, AccountSink sink, void* context, int& skipped);

}
