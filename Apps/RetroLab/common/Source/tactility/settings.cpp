// SPDX-License-Identifier: GPL-3.0-only
/* Shared package-wide config.txt reader/writer (launcher and all cores). */
#include <retrolab/settings.h>

#include <app/paths.h>
#include <tactility/drivers/gamepad.h>
#include <tactility/error.h>
#include <tactility/filesystem/directory.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {

constexpr auto* PACKAGE_ID = "tactility.retrolab";
constexpr int LAUNCHER_TAB_COUNT = 10;

bool settingsPath(char* path, size_t pathSize) {
    char directory[256] = {};
    if (app_paths_get_user_data_directory(PACKAGE_ID, directory, sizeof(directory)) != ERROR_NONE) {
        return false;
    }
    error_t error = directory_make(directory, true);
    if (error != ERROR_NONE && error != ERROR_ALREADY_EXISTS) {
        return false;
    }
    return app_paths_get_user_data_path(PACKAGE_ID, "config.txt", path, pathSize) == ERROR_NONE;
}

void copyString(char* dst, size_t dstSize, const char* src) {
    if (dst == nullptr || dstSize == 0) {
        return;
    }
    if (src == nullptr) {
        dst[0] = '\0';
        return;
    }
    const size_t len = std::min(std::strlen(src), dstSize - 1);
    std::memcpy(dst, src, len);
    dst[len] = '\0';
}

void stripNewline(char* text) {
    size_t len = std::strlen(text);
    while (len > 0 && (text[len - 1] == '\n' || text[len - 1] == '\r')) {
        text[--len] = '\0';
    }
}

bool validGamepadButton(int value) {
    return value >= 0 && value < GAMEPAD_BUTTON_MAX && value != GAMEPAD_BUTTON_GUIDE;
}

} // namespace

extern "C" {

uint32_t rg_settings_default_key_binding(rg_keymap_action_t action) {
    switch (action) {
        case RG_KEYMAP_UP: return 'w';
        case RG_KEYMAP_DOWN: return 's';
        case RG_KEYMAP_LEFT: return 'a';
        case RG_KEYMAP_RIGHT: return 'd';
        case RG_KEYMAP_A: return 'z';
        case RG_KEYMAP_B: return 'x';
        case RG_KEYMAP_X: return 'c';
        case RG_KEYMAP_Y: return 'v';
        case RG_KEYMAP_L: return 'f';
        case RG_KEYMAP_R: return 'g';
        case RG_KEYMAP_START: return 10;
        case RG_KEYMAP_SELECT: return '\b';
        default: return 0;
    }
}

uint8_t rg_settings_default_gamepad_binding(rg_keymap_action_t action) {
    switch (action) {
        case RG_KEYMAP_UP: return GAMEPAD_BUTTON_DPAD_UP;
        case RG_KEYMAP_DOWN: return GAMEPAD_BUTTON_DPAD_DOWN;
        case RG_KEYMAP_LEFT: return GAMEPAD_BUTTON_DPAD_LEFT;
        case RG_KEYMAP_RIGHT: return GAMEPAD_BUTTON_DPAD_RIGHT;
        case RG_KEYMAP_A: return GAMEPAD_BUTTON_SOUTH;
        case RG_KEYMAP_B: return GAMEPAD_BUTTON_EAST;
        case RG_KEYMAP_X: return GAMEPAD_BUTTON_WEST;
        case RG_KEYMAP_Y: return GAMEPAD_BUTTON_NORTH;
        case RG_KEYMAP_L: return GAMEPAD_BUTTON_LEFT_SHOULDER;
        case RG_KEYMAP_R: return GAMEPAD_BUTTON_RIGHT_SHOULDER;
        case RG_KEYMAP_START: return GAMEPAD_BUTTON_START;
        case RG_KEYMAP_SELECT: return GAMEPAD_BUTTON_BACK;
        default: return GAMEPAD_BUTTON_SOUTH;
    }
}

void rg_settings_defaults(rg_settings_t* settings) {
    if (settings == nullptr) {
        return;
    }
    std::memset(settings, 0, sizeof(*settings));
    settings->volume = 100;
    settings->gb_palette = 0;
    settings->nes_palette = 4; /* PVM (nofrendo default) */
    settings->audio_muted = 0;
    settings->sega_fm = 1;
    settings->sega_sprite_limit = 1;
    settings->touch_overlay = 0; /* auto */
    settings->touch_left_handed = 0;
    settings->video_scale_mode = 0; /* FIT */
    settings->video_smooth = 0; /* auto */
    settings->video_frame_skip = 0; /* auto */
    settings->launcher_tab = 0;
    for (int action = 0; action < RG_SETTINGS_KEYMAP_COUNT; action++) {
        settings->key_bindings[action] =
            rg_settings_default_key_binding(static_cast<rg_keymap_action_t>(action));
        settings->gamepad_bindings[action] =
            rg_settings_default_gamepad_binding(static_cast<rg_keymap_action_t>(action));
    }
}

bool rg_settings_load(rg_settings_t* settings) {
    if (settings == nullptr) {
        return false;
    }
    rg_settings_defaults(settings);
    char path[256] = {};
    if (!settingsPath(path, sizeof(path))) {
        return false;
    }
    FILE* file = std::fopen(path, "r");
    if (file == nullptr) {
        return false;
    }
    char line[384] = {};
    while (std::fgets(line, sizeof(line), file) != nullptr) {
        int value = 0;
        unsigned keyValue = 0;
        if (std::sscanf(line, "volume=%d", &value) == 1) {
            settings->volume = static_cast<uint8_t>(std::clamp(value, 0, 100));
        } else if (std::sscanf(line, "gb_palette=%d", &value) == 1) {
            settings->gb_palette = static_cast<uint8_t>(std::clamp(value, 0, 7));
        } else if (std::sscanf(line, "nes_palette=%d", &value) == 1) {
            settings->nes_palette = static_cast<uint8_t>(std::clamp(value, 0, 5));
        } else if (std::sscanf(line, "audio_muted=%d", &value) == 1) {
            settings->audio_muted = value != 0 ? 1 : 0;
        } else if (std::sscanf(line, "sega_fm=%d", &value) == 1) {
            settings->sega_fm = value != 0 ? 1 : 0;
        } else if (std::sscanf(line, "sega_sprite_limit=%d", &value) == 1) {
            settings->sega_sprite_limit = value != 0 ? 1 : 0;
        } else if (std::sscanf(line, "touch_overlay=%d", &value) == 1) {
            settings->touch_overlay = static_cast<uint8_t>(std::clamp(value, 0, 2));
        } else if (std::sscanf(line, "touch_left_handed=%d", &value) == 1) {
            settings->touch_left_handed = value != 0 ? 1 : 0;
        } else if (std::sscanf(line, "video_scale_mode=%d", &value) == 1) {
            settings->video_scale_mode = static_cast<uint8_t>(std::clamp(value, 0, 1));
        } else if (std::sscanf(line, "video_smooth=%d", &value) == 1) {
            settings->video_smooth = static_cast<uint8_t>(std::clamp(value, 0, 2));
        } else if (std::sscanf(line, "video_frame_skip=%d", &value) == 1) {
            settings->video_frame_skip = static_cast<uint8_t>(std::clamp(value, 0, 2));
        } else if (std::sscanf(line, "key_up=%u", &keyValue) == 1) {
            settings->key_bindings[RG_KEYMAP_UP] = keyValue != 0 ? keyValue : static_cast<uint32_t>('w');
        } else if (std::sscanf(line, "key_down=%u", &keyValue) == 1) {
            settings->key_bindings[RG_KEYMAP_DOWN] = keyValue != 0 ? keyValue : static_cast<uint32_t>('s');
        } else if (std::sscanf(line, "key_left=%u", &keyValue) == 1) {
            settings->key_bindings[RG_KEYMAP_LEFT] = keyValue != 0 ? keyValue : static_cast<uint32_t>('a');
        } else if (std::sscanf(line, "key_right=%u", &keyValue) == 1) {
            settings->key_bindings[RG_KEYMAP_RIGHT] = keyValue != 0 ? keyValue : static_cast<uint32_t>('d');
        } else if (std::sscanf(line, "key_a=%u", &keyValue) == 1) {
            settings->key_bindings[RG_KEYMAP_A] = keyValue != 0 ? keyValue : static_cast<uint32_t>('z');
        } else if (std::sscanf(line, "key_b=%u", &keyValue) == 1) {
            settings->key_bindings[RG_KEYMAP_B] = keyValue != 0 ? keyValue : static_cast<uint32_t>('x');
        } else if (std::sscanf(line, "key_x=%u", &keyValue) == 1) {
            settings->key_bindings[RG_KEYMAP_X] = keyValue != 0 ? keyValue : static_cast<uint32_t>('c');
        } else if (std::sscanf(line, "key_y=%u", &keyValue) == 1) {
            settings->key_bindings[RG_KEYMAP_Y] = keyValue != 0 ? keyValue : static_cast<uint32_t>('v');
        } else if (std::sscanf(line, "key_l=%u", &keyValue) == 1) {
            settings->key_bindings[RG_KEYMAP_L] = keyValue != 0 ? keyValue : static_cast<uint32_t>('f');
        } else if (std::sscanf(line, "key_r=%u", &keyValue) == 1) {
            settings->key_bindings[RG_KEYMAP_R] = keyValue != 0 ? keyValue : static_cast<uint32_t>('g');
        } else if (std::sscanf(line, "key_start=%u", &keyValue) == 1) {
            settings->key_bindings[RG_KEYMAP_START] = keyValue != 0 ? keyValue : 10u;
        } else if (std::sscanf(line, "key_select=%u", &keyValue) == 1) {
            settings->key_bindings[RG_KEYMAP_SELECT] = keyValue != 0 ? keyValue : static_cast<uint32_t>('\b');
        } else if (std::sscanf(line, "pad_up=%d", &value) == 1) {
            settings->gamepad_bindings[RG_KEYMAP_UP] = validGamepadButton(value)
                ? static_cast<uint8_t>(value) : rg_settings_default_gamepad_binding(RG_KEYMAP_UP);
        } else if (std::sscanf(line, "pad_down=%d", &value) == 1) {
            settings->gamepad_bindings[RG_KEYMAP_DOWN] = validGamepadButton(value)
                ? static_cast<uint8_t>(value) : rg_settings_default_gamepad_binding(RG_KEYMAP_DOWN);
        } else if (std::sscanf(line, "pad_left=%d", &value) == 1) {
            settings->gamepad_bindings[RG_KEYMAP_LEFT] = validGamepadButton(value)
                ? static_cast<uint8_t>(value) : rg_settings_default_gamepad_binding(RG_KEYMAP_LEFT);
        } else if (std::sscanf(line, "pad_right=%d", &value) == 1) {
            settings->gamepad_bindings[RG_KEYMAP_RIGHT] = validGamepadButton(value)
                ? static_cast<uint8_t>(value) : rg_settings_default_gamepad_binding(RG_KEYMAP_RIGHT);
        } else if (std::sscanf(line, "pad_a=%d", &value) == 1) {
            settings->gamepad_bindings[RG_KEYMAP_A] = validGamepadButton(value)
                ? static_cast<uint8_t>(value) : rg_settings_default_gamepad_binding(RG_KEYMAP_A);
        } else if (std::sscanf(line, "pad_b=%d", &value) == 1) {
            settings->gamepad_bindings[RG_KEYMAP_B] = validGamepadButton(value)
                ? static_cast<uint8_t>(value) : rg_settings_default_gamepad_binding(RG_KEYMAP_B);
        } else if (std::sscanf(line, "pad_x=%d", &value) == 1) {
            settings->gamepad_bindings[RG_KEYMAP_X] = validGamepadButton(value)
                ? static_cast<uint8_t>(value) : rg_settings_default_gamepad_binding(RG_KEYMAP_X);
        } else if (std::sscanf(line, "pad_y=%d", &value) == 1) {
            settings->gamepad_bindings[RG_KEYMAP_Y] = validGamepadButton(value)
                ? static_cast<uint8_t>(value) : rg_settings_default_gamepad_binding(RG_KEYMAP_Y);
        } else if (std::sscanf(line, "pad_l=%d", &value) == 1) {
            settings->gamepad_bindings[RG_KEYMAP_L] = validGamepadButton(value)
                ? static_cast<uint8_t>(value) : rg_settings_default_gamepad_binding(RG_KEYMAP_L);
        } else if (std::sscanf(line, "pad_r=%d", &value) == 1) {
            settings->gamepad_bindings[RG_KEYMAP_R] = validGamepadButton(value)
                ? static_cast<uint8_t>(value) : rg_settings_default_gamepad_binding(RG_KEYMAP_R);
        } else if (std::sscanf(line, "pad_start=%d", &value) == 1) {
            settings->gamepad_bindings[RG_KEYMAP_START] = validGamepadButton(value)
                ? static_cast<uint8_t>(value) : rg_settings_default_gamepad_binding(RG_KEYMAP_START);
        } else if (std::sscanf(line, "pad_select=%d", &value) == 1) {
            settings->gamepad_bindings[RG_KEYMAP_SELECT] = validGamepadButton(value)
                ? static_cast<uint8_t>(value) : rg_settings_default_gamepad_binding(RG_KEYMAP_SELECT);
        } else if (std::sscanf(line, "launcher_tab=%d", &value) == 1) {
            settings->launcher_tab = std::clamp(value, 0, LAUNCHER_TAB_COUNT - 1);
        } else if (std::strncmp(line, "rom_root=", 9) == 0) {
            char* text = line + 9;
            stripNewline(text);
            copyString(settings->rom_root, sizeof(settings->rom_root), text);
        } else if (std::strncmp(line, "launcher_rom=", 13) == 0) {
            char* text = line + 13;
            stripNewline(text);
            copyString(settings->launcher_rom, sizeof(settings->launcher_rom), text);
        }
    }
    std::fclose(file);
    return true;
}

bool rg_settings_save(const rg_settings_t* settings) {
    if (settings == nullptr) {
        return false;
    }
    char path[256] = {};
    if (!settingsPath(path, sizeof(path))) {
        return false;
    }
    FILE* file = std::fopen(path, "w");
    if (file == nullptr) {
        return false;
    }
    std::fprintf(file,
        "volume=%u\n"
        "gb_palette=%u\n"
        "nes_palette=%u\n"
        "audio_muted=%u\n"
        "sega_fm=%u\n"
        "sega_sprite_limit=%u\n"
        "touch_overlay=%u\n"
        "touch_left_handed=%u\n"
        "video_scale_mode=%u\n"
        "video_smooth=%u\n"
        "video_frame_skip=%u\n"
        "key_up=%u\n"
        "key_down=%u\n"
        "key_left=%u\n"
        "key_right=%u\n"
        "key_a=%u\n"
        "key_b=%u\n"
        "key_x=%u\n"
        "key_y=%u\n"
        "key_l=%u\n"
        "key_r=%u\n"
        "key_start=%u\n"
        "key_select=%u\n"
        "pad_up=%u\n"
        "pad_down=%u\n"
        "pad_left=%u\n"
        "pad_right=%u\n"
        "pad_a=%u\n"
        "pad_b=%u\n"
        "pad_x=%u\n"
        "pad_y=%u\n"
        "pad_l=%u\n"
        "pad_r=%u\n"
        "pad_start=%u\n"
        "pad_select=%u\n"
        "launcher_tab=%d\n"
        "rom_root=%s\n"
        "launcher_rom=%s\n",
        static_cast<unsigned>(settings->volume),
        static_cast<unsigned>(settings->gb_palette),
        static_cast<unsigned>(settings->nes_palette),
        static_cast<unsigned>(settings->audio_muted),
        static_cast<unsigned>(settings->sega_fm),
        static_cast<unsigned>(settings->sega_sprite_limit),
        static_cast<unsigned>(settings->touch_overlay),
        static_cast<unsigned>(settings->touch_left_handed),
        static_cast<unsigned>(settings->video_scale_mode),
        static_cast<unsigned>(settings->video_smooth),
        static_cast<unsigned>(settings->video_frame_skip),
        static_cast<unsigned>(settings->key_bindings[RG_KEYMAP_UP]),
        static_cast<unsigned>(settings->key_bindings[RG_KEYMAP_DOWN]),
        static_cast<unsigned>(settings->key_bindings[RG_KEYMAP_LEFT]),
        static_cast<unsigned>(settings->key_bindings[RG_KEYMAP_RIGHT]),
        static_cast<unsigned>(settings->key_bindings[RG_KEYMAP_A]),
        static_cast<unsigned>(settings->key_bindings[RG_KEYMAP_B]),
        static_cast<unsigned>(settings->key_bindings[RG_KEYMAP_X]),
        static_cast<unsigned>(settings->key_bindings[RG_KEYMAP_Y]),
        static_cast<unsigned>(settings->key_bindings[RG_KEYMAP_L]),
        static_cast<unsigned>(settings->key_bindings[RG_KEYMAP_R]),
        static_cast<unsigned>(settings->key_bindings[RG_KEYMAP_START]),
        static_cast<unsigned>(settings->key_bindings[RG_KEYMAP_SELECT]),
        static_cast<unsigned>(settings->gamepad_bindings[RG_KEYMAP_UP]),
        static_cast<unsigned>(settings->gamepad_bindings[RG_KEYMAP_DOWN]),
        static_cast<unsigned>(settings->gamepad_bindings[RG_KEYMAP_LEFT]),
        static_cast<unsigned>(settings->gamepad_bindings[RG_KEYMAP_RIGHT]),
        static_cast<unsigned>(settings->gamepad_bindings[RG_KEYMAP_A]),
        static_cast<unsigned>(settings->gamepad_bindings[RG_KEYMAP_B]),
        static_cast<unsigned>(settings->gamepad_bindings[RG_KEYMAP_X]),
        static_cast<unsigned>(settings->gamepad_bindings[RG_KEYMAP_Y]),
        static_cast<unsigned>(settings->gamepad_bindings[RG_KEYMAP_L]),
        static_cast<unsigned>(settings->gamepad_bindings[RG_KEYMAP_R]),
        static_cast<unsigned>(settings->gamepad_bindings[RG_KEYMAP_START]),
        static_cast<unsigned>(settings->gamepad_bindings[RG_KEYMAP_SELECT]),
        static_cast<int>(settings->launcher_tab),
        settings->rom_root,
        settings->launcher_rom);
    std::fclose(file);
    return true;
}

} // extern "C"
