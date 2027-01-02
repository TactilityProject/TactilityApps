// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

namespace mastodon {

struct Credentials {
    std::string origin;
    std::string clientId;
    std::string clientSecret;
    std::string token;
};

enum class LoadResult { Missing, Loaded, Error };
LoadResult loadCredentials(Credentials& credentials);
bool saveCredentials(const Credentials& credentials);
/** Also removes the saved timeline position */
bool removeCredentials();

/**
 * The home timeline post to resume at, the newest post that was seen, and the version of the server's marker
 * when it was last read (empty when it never was).
 * @return whether a position is saved for the owner, which names one sign-in
 */
bool loadPosition(const std::string& owner, std::string& id, std::string& seen, std::string& markerVersion);
bool savePosition(const std::string& owner, const std::string& id, const std::string& seen,
                  const std::string& markerVersion);

}
