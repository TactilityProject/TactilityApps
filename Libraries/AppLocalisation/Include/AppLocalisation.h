// SPDX-License-Identifier: Apache-2.0
#pragma once

/**
 * The translations of an app package: translations/<locale>.po, which "tt app build" packages as assets/lang/.
 * Include this header in every source file that translates, and use tr() for the texts.
 * Use tr_noop() for texts in constant tables and tr() where they are shown.
 */
#include <localisation/localisation.h>

#ifdef __cplusplus
extern "C" {
#endif

extern struct L10nDomain* app_l10n_domain;

/** Opens the translations. Reads a file: call it on the app's task, before creating widgets. */
void app_l10n_open(const char* app_id);

/** Closes the translations. Call it after the widgets are gone. */
void app_l10n_close(void);

#ifdef __cplusplus
}

/** Keeps the translations open while it exists: declare it first in main() */
struct AppL10nScope {
    explicit AppL10nScope(const char* app_id) { app_l10n_open(app_id); }
    ~AppL10nScope() { app_l10n_close(); }
    AppL10nScope(const AppL10nScope&) = delete;
    AppL10nScope& operator=(const AppL10nScope&) = delete;
};
#endif

#define L10N_DOMAIN app_l10n_domain
#include <localisation/tr.h>
