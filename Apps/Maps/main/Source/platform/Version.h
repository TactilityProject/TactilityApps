// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace maps {

/** Reads the app's version from its installed package (version.name in manifest.properties). Called once at start. */
void loadAppVersion(const char* packageId);
/** The app's version: shown in About, written into GPX files, sent in the User-Agent. Empty when it could not be read. */
const char* appVersion();
/** The User-Agent of the app's HTTP requests, with its version. */
const char* userAgent();

} // namespace maps
