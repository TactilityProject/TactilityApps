// SPDX-License-Identifier: Apache-2.0
#include <AppLocalisation.h>

#include <app/paths.h>

#include <stddef.h>

struct L10nDomain* app_l10n_domain = NULL;
static int users = 0;

void app_l10n_open(const char* app_id) {
    if (users++ > 0) {
        return;
    }
    char directory[256];
    // Without translations the texts stay in English
    if (app_paths_get_assets_path(app_id, "lang", directory, sizeof(directory)) == ERROR_NONE) {
        localisation_domain_open(directory, &app_l10n_domain);
    }
}

void app_l10n_close(void) {
    if (users == 0 || --users > 0) {
        return;
    }
    if (app_l10n_domain != NULL) {
        localisation_domain_close(app_l10n_domain);
        app_l10n_domain = NULL;
    }
}
