// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

namespace mastodon {

// Accept an HTTPS origin only, never a URL containing credentials, a path or a query.
bool serverOrigin(const std::string& input, std::string& origin);
/** "https://social.example" becomes "social.example" */
std::string host(const std::string& origin);
std::string formEncode(const std::string& input);
/**
 * Reads a parameter of a URL query ("a=1&b=x%20y", without "?"), percent-decoded and with "+" as a space.
 * @return false when it is missing, present more than once, or not validly encoded
 */
bool queryParam(const std::string& query, const char* name, std::string& out);

enum class RedirectOutcome {
    /** An authorization code for this sign-in */
    Code,
    /** The server reports that access wasn't allowed, or another error */
    Error,
    /** Not for this sign-in: no state, another state, or no sign-in waiting */
    WrongState,
    /** Neither a code nor an error */
    Incomplete,
};

/**
 * Reads the query of an OAuth redirect ("code=...&state=..." or "error=...&state=...").
 * @param[out] value the code, or a short description of the error
 */
RedirectOutcome parseRedirect(const std::string& query, const std::string& expectedState, std::string& value);

/** Like snprintf(), for a format that can be translated */
std::string format(const char* text, ...);

// What a failed HTTP status means to the user. serverMessage is the "error" of the response, or empty.
std::string httpStatusMessage(int status, const std::string& serverMessage);

// Mastodon status content is HTML, not plain text.
std::string htmlToText(const std::string& html);

}
