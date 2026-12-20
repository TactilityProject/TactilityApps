// SPDX-License-Identifier: GPL-3.0-or-later
#include "../platform/Version.h"

#include <app/manager.h>
#include <app/package_manifest.h>

#include <cstdio>

namespace maps {

namespace {

char version[PACKAGE_MANIFEST_VERSION_NAME_LENGTH + 1] = "";
char agent[96] = "TactilityMaps (+https://github.com/TactilityProject/TactilityApps)";

} // namespace

void loadAppVersion(const char* packageId) {
    PackageSummary package {};
    if (app_manager_find_package(packageId, &package) != ERROR_NONE) {
        return;
    }
    snprintf(version, sizeof(version), "%s", package.version_name);
    snprintf(agent, sizeof(agent), "TactilityMaps/%s (+https://github.com/TactilityProject/TactilityApps)", version);
}

const char* appVersion() {
    return version;
}

const char* userAgent() {
    return agent;
}

} // namespace maps
