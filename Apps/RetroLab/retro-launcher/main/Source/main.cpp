// SPDX-License-Identifier: GPL-3.0-only
/* Direct-rendered Retro Lab launcher: scans ROM folders, draws the picker with Gfx and starts a core app. */
#include <app/event.h>
#include <app/paths.h>
#include <app/scheduler.h>
#include <app/start.h>

#include <gfx/Gfx.h>
#include <gfx/Text.h>

#include <retrolab/hal.h>
#include <retrolab/settings.h>
#include <retrolab/theme.h>

#include <lvgl/module.h>

#include <tactility/concurrent/task_event_group.h>
#include <tactility/device.h>
#include <tactility/drivers/display.h>
#include <tactility/drivers/gamepad.h>
#include <tactility/drivers/keyboard.h>
#include <tactility/drivers/touch.h>
#include <tactility/drivers/trackball.h>
#include <tactility/filesystem/directory.h>
#include <tactility/freertos/task.h>
#include <tactility/log.h>
#include <tactility/module.h>
#include <tactility/paths.h>
#include <tactility/time.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

namespace th = retrolab::theme;

constexpr auto* TAG = "RetroLabLauncher";
constexpr auto* GB_APP_ID = "tactility.retrolab.gb";
constexpr auto* NES_APP_ID = "tactility.retrolab.nes";
constexpr auto* SEGA_APP_ID = "tactility.retrolab.sega";
constexpr auto* POKEMINI_APP_ID = "tactility.retrolab.pokemini";
constexpr auto* GBA_APP_ID = "tactility.retrolab.gba";
constexpr auto* ZX_APP_ID = "tactility.retrolab.zx";

#if defined(ESP_PLATFORM) && defined(CONFIG_IDF_TARGET_ESP32S3)
constexpr bool kGbaSupported = false;
#else
constexpr bool kGbaSupported = true;
#endif

constexpr int TAB_COUNT = 10;
constexpr int TAB_ALL = 0;
constexpr int TAB_GB = 1;
constexpr int TAB_GBC = 2;
constexpr int TAB_NES = 3;
constexpr int TAB_SMS = 4;
constexpr int TAB_GG = 5;
constexpr int TAB_SG = 6;
constexpr int TAB_PM = 7;
constexpr int TAB_GBA = 8;
constexpr int TAB_ZX = 9;
const char* const kTabNames[TAB_COUNT] = { "ALL", "GB", "GBC", "NES", "SMS", "GG", "SG", "PM", "GBA", "ZX" };
const char* const kFolderNames[TAB_COUNT - 1] = { "gb", "gbc", "nes", "sms", "gg", "sg", "pokemini", "gba", "zx" };

struct RomEntry {
    std::string name;
    std::string path;
    const char* appId;
    const char* systemLabel;
    int tab;
};

struct Layout {
    int width = 0;
    int height = 0;
    int ui = 1;
    int margin = 0;
    int titleScale = 2;
    int bodyScale = 2;
    int smallScale = 1;
    int listScale = 1;
    int actionH = 18;
    int headerBottom = 0;
    int tabTop = 0;
    int tabHeight = 0;
    int tabRows = 0;
    int listTop = 0;
    int listBottom = 0;
    int rowHeight = 0;
    int visibleRows = 0;
    int footerTop = 0;
    gfx::Rect romsRect {};
    gfx::Rect controlsRect {};
    gfx::Rect exitRect {};
    gfx::Rect tabRects[TAB_COUNT] {};
    gfx::Rect playRect {};
    gfx::Rect cancelRect {};
    gfx::Rect useRect {};
};

enum class LauncherScreen {
    LIST,
    FOLDER_PICKER,
    CONTROLS,
    CAPTURE,
};

enum class CaptureKind {
    KEY,
    PAD,
};

enum class Focus {
    HEADER,
    TABS,
    LIST,
    FOOTER,
};

struct Launcher {
    std::vector<RomEntry> entries;
    std::vector<int> visible;
    std::vector<int> visibleTabs;
    int tab = TAB_ALL;
    int selection = 0;
    Focus focus = Focus::LIST;
    int headerFocus = 0; // 0 = ROMS, 1 = INPUT, 2 = EXIT
    int footerFocus = 0; // LIST: 0 = PLAY; folder picker: 0 = CANCEL, 1 = USE
    int folderAction = 1; // 0 = CANCEL, 1 = USE
    bool hasKeyboard = false;
    int controlsSelection = 0;
    CaptureKind captureKind = CaptureKind::PAD;
    int captureAction = 0;
    uint32_t capturePrevButtons = 0;
    uint32_t captureBlockKey = 0;
    bool capturePadArmed = false;
    std::string selectedPath;
    rg_settings_t settings {};
    std::string storageRoot;
    std::string defaultRomRoot;
    std::string romRoot;
    LauncherScreen screen = LauncherScreen::LIST;
    std::string folderDir;
    std::vector<std::string> folderNames;
    int folderSelection = 0;
    gfx::Rect frameRect {};
    int rotationTurns = 0;
    bool hasTouch = false;
    bool touchDown = false;
    uint16_t touchStartX = 0;
    uint16_t touchStartY = 0;
    int touchLastX = 0;
    int touchLastY = 0;
    uint32_t touchStartMs = 0;
    Device* touch = nullptr;
    bool trackballPressed = false;
    uint32_t gamepadButtons = 0;
    uint32_t gamepadDirMask = 0;
    uint32_t gamepadNextRepeatMs = 0;
    bool dirty = true;
    bool quit = false;
    bool play = false;
    std::string error;
};

const char* const kActionLabels[RG_SETTINGS_KEYMAP_COUNT] = {
    "UP", "DOWN", "LEFT", "RIGHT", "A", "B", "X", "Y", "L", "R", "START", "SELECT",
};

enum class ControlRowKind {
    PAD,
    KEY,
    RESET,
    BACK,
};

struct ControlRow {
    ControlRowKind kind;
    int action;
};

std::string gamepadButtonName(uint8_t button) {
    switch (button) {
        case GAMEPAD_BUTTON_SOUTH: return "SOUTH";
        case GAMEPAD_BUTTON_EAST: return "EAST";
        case GAMEPAD_BUTTON_WEST: return "WEST";
        case GAMEPAD_BUTTON_NORTH: return "NORTH";
        case GAMEPAD_BUTTON_BACK: return "BACK";
        case GAMEPAD_BUTTON_GUIDE: return "GUIDE";
        case GAMEPAD_BUTTON_START: return "START";
        case GAMEPAD_BUTTON_LEFT_STICK: return "L3";
        case GAMEPAD_BUTTON_RIGHT_STICK: return "R3";
        case GAMEPAD_BUTTON_LEFT_SHOULDER: return "LB";
        case GAMEPAD_BUTTON_RIGHT_SHOULDER: return "RB";
        case GAMEPAD_BUTTON_DPAD_UP: return "DPAD UP";
        case GAMEPAD_BUTTON_DPAD_DOWN: return "DPAD DOWN";
        case GAMEPAD_BUTTON_DPAD_LEFT: return "DPAD LEFT";
        case GAMEPAD_BUTTON_DPAD_RIGHT: return "DPAD RIGHT";
        case GAMEPAD_BUTTON_MISC: return "MISC";
        default: {
            char buf[16] = {};
            if (button >= GAMEPAD_BUTTON_EXTRA_1 && button < GAMEPAD_BUTTON_MAX) {
                std::snprintf(buf, sizeof(buf), "EXTRA %u",
                              static_cast<unsigned>(button - GAMEPAD_BUTTON_EXTRA_1 + 1));
            } else {
                std::snprintf(buf, sizeof(buf), "BTN %u", static_cast<unsigned>(button));
            }
            return buf;
        }
    }
}

void keyName(uint32_t code, char* out, size_t outSize) {
    if (code == CODEPOINT_ARROW_UP) { std::snprintf(out, outSize, "UP"); return; }
    if (code == CODEPOINT_ARROW_DOWN) { std::snprintf(out, outSize, "DOWN"); return; }
    if (code == CODEPOINT_ARROW_LEFT) { std::snprintf(out, outSize, "LEFT"); return; }
    if (code == CODEPOINT_ARROW_RIGHT) { std::snprintf(out, outSize, "RIGHT"); return; }
    if (code == CODEPOINT_ENTER || code == '\r') { std::snprintf(out, outSize, "ENTER"); return; }
    if (code == CODEPOINT_BACKSPACE) { std::snprintf(out, outSize, "BACKSPACE"); return; }
    if (code == CODEPOINT_ESCAPE) { std::snprintf(out, outSize, "ESC"); return; }
    if (code == ' ') { std::snprintf(out, outSize, "SPACE"); return; }
    if (code >= 32 && code <= 126) {
        char c = static_cast<char>(code);
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        std::snprintf(out, outSize, "%c", c);
        return;
    }
    std::snprintf(out, outSize, "#%u", static_cast<unsigned>(code));
}

bool hasReadyKeyboard() {
    Device* device = nullptr;
    if (device_get_first_active_by_type(&KEYBOARD_TYPE, &device) == ERROR_NONE) {
        if (device != nullptr) {
            device_put(device);
        }
        return true;
    }
    return false;
}

int controlRowCount(const Launcher& state) {
    return RG_SETTINGS_KEYMAP_COUNT * (state.hasKeyboard ? 2 : 1) + 2;
}

ControlRow controlRowAt(const Launcher& state, int index) {
    if (index < RG_SETTINGS_KEYMAP_COUNT) {
        return { ControlRowKind::PAD, index };
    }
    index -= RG_SETTINGS_KEYMAP_COUNT;
    if (state.hasKeyboard) {
        if (index < RG_SETTINGS_KEYMAP_COUNT) {
            return { ControlRowKind::KEY, index };
        }
        index -= RG_SETTINGS_KEYMAP_COUNT;
    }
    return index == 0 ? ControlRow { ControlRowKind::RESET, 0 }
                      : ControlRow { ControlRowKind::BACK, 0 };
}

std::string controlRowLabel(const ControlRow& row) {
    switch (row.kind) {
        case ControlRowKind::PAD:
            return std::string("GAMEPAD ") + kActionLabels[row.action];
        case ControlRowKind::KEY:
            return std::string("KEYBOARD ") + kActionLabels[row.action];
        case ControlRowKind::RESET:
            return "RESET DEFAULTS";
        case ControlRowKind::BACK:
            return "BACK";
    }
    return {};
}

std::string controlRowValue(const Launcher& state, const ControlRow& row) {
    if (row.kind == ControlRowKind::PAD) {
        return gamepadButtonName(state.settings.gamepad_bindings[row.action]);
    }
    if (row.kind == ControlRowKind::KEY) {
        char value[24] = {};
        keyName(state.settings.key_bindings[row.action], value, sizeof(value));
        return value;
    }
    return {};
}

int textWidthFont(const char* text, const gfx::Font& font, int scale) {
    int width = 0;
    for (const char* p = text; p != nullptr && *p != '\0'; p++) {
        width += font.advanceFor(*p) * scale;
    }
    return width;
}

std::string fitText(const std::string& text, const gfx::Font& font, int scale, int maxWidth) {
    if (text.empty() || textWidthFont(text.c_str(), font, scale) <= maxWidth) {
        return text;
    }
    if (maxWidth <= 0) {
        return {};
    }
    const char* suffix = "..";
    const int suffixWidth = textWidthFont(suffix, font, scale);
    if (suffixWidth > maxWidth) {
        return {};
    }
    int width = 0;
    std::string result;
    for (char c : text) {
        const int advance = font.advanceFor(c) * scale;
        if (width + advance + suffixWidth > maxWidth) {
            break;
        }
        result.push_back(c);
        width += advance;
    }
    result += suffix;
    return result;
}

std::string lowerExtension(const std::string& name) {
    const size_t dot = name.find_last_of('.');
    if (dot == std::string::npos) {
        return {};
    }
    std::string ext = name.substr(dot + 1);
    for (char& c : ext) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext;
}

/** Converts UTF-8/Latin-1 display text to readable ASCII for the bitmap fonts: strips combining
 * marks and folds common accented letters and punctuation (Café -> Cafe). Only the display
 * copy is folded; ROM/folder paths always keep their real bytes so launching still works. */
std::string toDisplayText(const std::string& input) {
    struct Fold {
        uint32_t codepoint;
        const char* text;
    };
    static constexpr Fold kFolds[] = {
        // Latin-1 letters and common symbols.
        { 0x00A0, " " }, { 0x00A9, "(C)" }, { 0x00AB, "\"" }, { 0x00AE, "(R)" },
        { 0x00B4, "'" }, { 0x00B7, "." }, { 0x00BB, "\"" }, { 0x00BF, "?" }, { 0x00A1, "!" },
        { 0x00C0, "A" }, { 0x00C1, "A" }, { 0x00C2, "A" }, { 0x00C3, "A" }, { 0x00C4, "A" },
        { 0x00C5, "A" }, { 0x00C6, "AE" }, { 0x00C7, "C" }, { 0x00C8, "E" }, { 0x00C9, "E" },
        { 0x00CA, "E" }, { 0x00CB, "E" }, { 0x00CC, "I" }, { 0x00CD, "I" }, { 0x00CE, "I" },
        { 0x00CF, "I" }, { 0x00D0, "D" }, { 0x00D1, "N" }, { 0x00D2, "O" }, { 0x00D3, "O" },
        { 0x00D4, "O" }, { 0x00D5, "O" }, { 0x00D6, "O" }, { 0x00D7, "x" }, { 0x00D8, "O" },
        { 0x00D9, "U" }, { 0x00DA, "U" }, { 0x00DB, "U" }, { 0x00DC, "U" }, { 0x00DD, "Y" },
        { 0x00DE, "Th" }, { 0x00DF, "ss" },
        { 0x00E0, "a" }, { 0x00E1, "a" }, { 0x00E2, "a" }, { 0x00E3, "a" }, { 0x00E4, "a" },
        { 0x00E5, "a" }, { 0x00E6, "ae" }, { 0x00E7, "c" }, { 0x00E8, "e" }, { 0x00E9, "e" },
        { 0x00EA, "e" }, { 0x00EB, "e" }, { 0x00EC, "i" }, { 0x00ED, "i" }, { 0x00EE, "i" },
        { 0x00EF, "i" }, { 0x00F0, "d" }, { 0x00F1, "n" }, { 0x00F2, "o" }, { 0x00F3, "o" },
        { 0x00F4, "o" }, { 0x00F5, "o" }, { 0x00F6, "o" }, { 0x00F7, "/" }, { 0x00F8, "o" },
        { 0x00F9, "u" }, { 0x00FA, "u" }, { 0x00FB, "u" }, { 0x00FC, "u" }, { 0x00FD, "y" },
        { 0x00FE, "th" }, { 0x00FF, "y" },
        // Latin Extended-A (common European accents).
        { 0x0100, "A" }, { 0x0101, "a" }, { 0x0102, "A" }, { 0x0103, "a" }, { 0x0104, "A" },
        { 0x0105, "a" }, { 0x0106, "C" }, { 0x0107, "c" }, { 0x0108, "C" }, { 0x0109, "c" },
        { 0x010A, "C" }, { 0x010B, "c" }, { 0x010C, "C" }, { 0x010D, "c" }, { 0x010E, "D" },
        { 0x010F, "d" }, { 0x0110, "D" }, { 0x0111, "d" }, { 0x0112, "E" }, { 0x0113, "e" },
        { 0x0114, "E" }, { 0x0115, "e" }, { 0x0116, "E" }, { 0x0117, "e" }, { 0x0118, "E" },
        { 0x0119, "e" }, { 0x011A, "E" }, { 0x011B, "e" }, { 0x011C, "G" }, { 0x011D, "g" },
        { 0x011E, "G" }, { 0x011F, "g" }, { 0x0120, "G" }, { 0x0121, "g" }, { 0x0122, "G" },
        { 0x0123, "g" }, { 0x0124, "H" }, { 0x0125, "h" }, { 0x0126, "H" }, { 0x0127, "h" },
        { 0x0128, "I" }, { 0x0129, "i" }, { 0x012A, "I" }, { 0x012B, "i" }, { 0x012C, "I" },
        { 0x012D, "i" }, { 0x012E, "I" }, { 0x012F, "i" }, { 0x0130, "I" }, { 0x0131, "i" },
        { 0x0132, "IJ" }, { 0x0133, "ij" }, { 0x0134, "J" }, { 0x0135, "j" }, { 0x0136, "K" },
        { 0x0137, "k" }, { 0x0138, "k" }, { 0x0139, "L" }, { 0x013A, "l" }, { 0x013B, "L" },
        { 0x013C, "l" }, { 0x013D, "L" }, { 0x013E, "l" }, { 0x013F, "L" }, { 0x0140, "l" },
        { 0x0141, "L" }, { 0x0142, "l" }, { 0x0143, "N" }, { 0x0144, "n" }, { 0x0145, "N" },
        { 0x0146, "n" }, { 0x0147, "N" }, { 0x0148, "n" }, { 0x0149, "'n" }, { 0x014A, "N" },
        { 0x014B, "n" }, { 0x014C, "O" }, { 0x014D, "o" }, { 0x014E, "O" }, { 0x014F, "o" },
        { 0x0150, "O" }, { 0x0151, "o" }, { 0x0152, "OE" }, { 0x0153, "oe" }, { 0x0154, "R" },
        { 0x0155, "r" }, { 0x0156, "R" }, { 0x0157, "r" }, { 0x0158, "R" }, { 0x0159, "r" },
        { 0x015A, "S" }, { 0x015B, "s" }, { 0x015C, "S" }, { 0x015D, "s" }, { 0x015E, "S" },
        { 0x015F, "s" }, { 0x0160, "S" }, { 0x0161, "s" }, { 0x0162, "T" }, { 0x0163, "t" },
        { 0x0164, "T" }, { 0x0165, "t" }, { 0x0166, "T" }, { 0x0167, "t" }, { 0x0168, "U" },
        { 0x0169, "u" }, { 0x016A, "U" }, { 0x016B, "u" }, { 0x016C, "U" }, { 0x016D, "u" },
        { 0x016E, "U" }, { 0x016F, "u" }, { 0x0170, "U" }, { 0x0171, "u" }, { 0x0172, "U" },
        { 0x0173, "u" }, { 0x0174, "W" }, { 0x0175, "w" }, { 0x0176, "Y" }, { 0x0177, "y" },
        { 0x0178, "Y" }, { 0x0179, "Z" }, { 0x017A, "z" }, { 0x017B, "Z" }, { 0x017C, "z" },
        { 0x017D, "Z" }, { 0x017E, "z" }, { 0x017F, "s" },
        // Punctuation / spaces.
        { 0x2018, "'" }, { 0x2019, "'" }, { 0x201A, "'" }, { 0x201B, "'" },
        { 0x201C, "\"" }, { 0x201D, "\"" }, { 0x201E, "\"" }, { 0x201F, "\"" },
        { 0x2010, "-" }, { 0x2011, "-" }, { 0x2012, "-" }, { 0x2013, "-" }, { 0x2014, "-" },
        { 0x2015, "-" }, { 0x2212, "-" }, { 0x2022, "*" }, { 0x2026, "..." },
        { 0x2032, "'" }, { 0x2033, "\"" }, { 0x2122, "(TM)" },
    };
    auto appendCodepoint = [&](std::string& out, uint32_t cp) {
        if (cp < 0x80) {
            if (cp >= 0x20) {
                out.push_back(static_cast<char>(cp));
            } else if (cp == '\t') {
                out.push_back(' ');
            }
            return;
        }
        // Combining diacritical marks vanish so decomposed accents (e + U+0301) become plain ASCII.
        if (cp >= 0x0300 && cp <= 0x036F) {
            return;
        }
        if ((cp >= 0x2000 && cp <= 0x200A) || cp == 0x202F || cp == 0x205F || cp == 0x3000) {
            out.push_back(' ');
            return;
        }
        for (const Fold& fold : kFolds) {
            if (fold.codepoint == cp) {
                out += fold.text;
                return;
            }
        }
        out.push_back('?');
    };

    std::string out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size();) {
        const uint8_t b0 = static_cast<uint8_t>(input[i]);
        uint32_t cp = b0;
        size_t length = 1;
        if (b0 >= 0xC0 && b0 <= 0xDF && i + 1 < input.size() &&
            (static_cast<uint8_t>(input[i + 1]) & 0xC0) == 0x80) {
            cp = ((b0 & 0x1Fu) << 6) | (static_cast<uint8_t>(input[i + 1]) & 0x3Fu);
            length = 2;
            if (cp < 0x80) {
                cp = 0xFFFD;
            }
        } else if (b0 >= 0xE0 && b0 <= 0xEF && i + 2 < input.size() &&
                   (static_cast<uint8_t>(input[i + 1]) & 0xC0) == 0x80 &&
                   (static_cast<uint8_t>(input[i + 2]) & 0xC0) == 0x80) {
            cp = ((b0 & 0x0Fu) << 12) |
                 ((static_cast<uint8_t>(input[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<uint8_t>(input[i + 2]) & 0x3Fu);
            length = 3;
            if (cp < 0x800) {
                cp = 0xFFFD;
            }
        } else if (b0 >= 0xF0 && b0 <= 0xF7 && i + 3 < input.size() &&
                   (static_cast<uint8_t>(input[i + 1]) & 0xC0) == 0x80 &&
                   (static_cast<uint8_t>(input[i + 2]) & 0xC0) == 0x80 &&
                   (static_cast<uint8_t>(input[i + 3]) & 0xC0) == 0x80) {
            cp = ((b0 & 0x07u) << 18) |
                 ((static_cast<uint8_t>(input[i + 1]) & 0x3Fu) << 12) |
                 ((static_cast<uint8_t>(input[i + 2]) & 0x3Fu) << 6) |
                 (static_cast<uint8_t>(input[i + 3]) & 0x3Fu);
            length = 4;
            if (cp < 0x10000 || cp > 0x10FFFF) {
                cp = 0xFFFD;
            }
        }
        appendCodepoint(out, cp);
        i += length;
    }
    return out;
}

std::string storageRoot() {
#ifdef ESP_PLATFORM
    // Like Doom's volume root: the user data path's first component ("/sdcard" or "/data").
    char userData[160] = {};
    if (app_paths_get_user_data_directory("tactility.retrolab", userData, sizeof(userData)) == ERROR_NONE) {
        const std::string path(userData);
        const size_t slash = path.find('/', 1);
        if (slash != std::string::npos) {
            return path.substr(0, slash);
        }
    }
    return "/sdcard";
#else
    char root[160] = {};
    if (paths_get_root_path(root, sizeof(root)) == ERROR_NONE) {
        return root;
    }
    return ".";
#endif
}

void scanDir(const std::string& dir, const char* appId, const char* systemLabel, int tab,
             std::vector<RomEntry>& out) {
    directory_make(dir.c_str(), true);
    struct Context {
        const std::string* dir;
        const char* appId;
        const char* systemLabel;
        int tab;
        std::vector<RomEntry>* out;
    } context { &dir, appId, systemLabel, tab, &out };

    directory_list(dir.c_str(), &context, [](const DirectoryEntry* entry, void* raw) {
        auto* ctx = static_cast<Context*>(raw);
        if (entry->is_directory) {
            return;
        }
        const std::string name(entry->name);
        if (name.rfind("._", 0) == 0) {
            return;
        }
        const std::string ext = lowerExtension(name);
        bool wanted = false;
        if (std::strcmp(ctx->appId, GB_APP_ID) == 0) {
            wanted = ext == "gb" || ext == "gbc";
        } else if (std::strcmp(ctx->appId, NES_APP_ID) == 0) {
            wanted = ext == "nes";
        } else if (std::strcmp(ctx->appId, SEGA_APP_ID) == 0) {
            if (ctx->tab == TAB_SMS) {
                wanted = ext == "sms";
            } else if (ctx->tab == TAB_GG) {
                wanted = ext == "gg";
            } else if (ctx->tab == TAB_SG) {
                wanted = ext == "sg";
            } else {
                wanted = ext == "sms" || ext == "gg" || ext == "sg";
            }
        } else if (std::strcmp(ctx->appId, POKEMINI_APP_ID) == 0) {
            wanted = ext == "min";
        } else if (std::strcmp(ctx->appId, GBA_APP_ID) == 0) {
            wanted = kGbaSupported && ext == "gba";
        } else if (std::strcmp(ctx->appId, ZX_APP_ID) == 0) {
            wanted = ext == "z80" || ext == "sna" || ext == "tap" || ext == "tzx";
        }
        if (!wanted) {
            return;
        }
        ctx->out->push_back(RomEntry { toDisplayText(name), *ctx->dir + "/" + name, ctx->appId, ctx->systemLabel, ctx->tab });
    });
}

void createRomSubfolders(const std::string& root) {
    directory_make(root.c_str(), true);
    for (const char* name : kFolderNames) {
        if (!kGbaSupported && std::strcmp(name, "gba") == 0) {
            continue;
        }
        directory_make((root + "/" + name).c_str(), true);
    }
}

std::vector<RomEntry> scanRoms(const std::string& root) {
    createRomSubfolders(root);
    std::vector<RomEntry> entries;
    scanDir(root + "/gb", GB_APP_ID, "GB", TAB_GB, entries);
    scanDir(root + "/gbc", GB_APP_ID, "GBC", TAB_GBC, entries);
    scanDir(root + "/nes", NES_APP_ID, "NES", TAB_NES, entries);
    scanDir(root + "/sms", SEGA_APP_ID, "SMS", TAB_SMS, entries);
    scanDir(root + "/gg", SEGA_APP_ID, "GG", TAB_GG, entries);
    scanDir(root + "/sg", SEGA_APP_ID, "SG", TAB_SG, entries);
    scanDir(root + "/pokemini", POKEMINI_APP_ID, "PM", TAB_PM, entries);
    if (kGbaSupported) {
        scanDir(root + "/gba", GBA_APP_ID, "GBA", TAB_GBA, entries);
    }
    scanDir(root + "/zx", ZX_APP_ID, "ZX", TAB_ZX, entries);
    entries.push_back(RomEntry { "ZX BASIC", root + "/zx", ZX_APP_ID, "ZX", TAB_ZX });
    std::sort(entries.begin(), entries.end(), [](const RomEntry& a, const RomEntry& b) {
        const int cmp = strcasecmp(a.name.c_str(), b.name.c_str());
        return cmp < 0 || (cmp == 0 && a.name < b.name);
    });
    LOG_I(TAG, "Found %u ROM(s) under %s", (unsigned)entries.size(), root.c_str());
    return entries;
}

std::string readAutostartPath() {
    const std::string path = storageRoot() + "/retro-lab/autostart.txt";
    FILE* file = std::fopen(path.c_str(), "r");
    if (file == nullptr) {
        return {};
    }
    char line[256] = {};
    const bool ok = std::fgets(line, sizeof(line), file) != nullptr;
    std::fclose(file);
    if (!ok) {
        return {};
    }
    std::string result(line);
    while (!result.empty() && (result.back() == '\r' || result.back() == '\n' || result.back() == ' ' || result.back() == '\t')) {
        result.pop_back();
    }
    return result;
}

std::string stripTrailingSlashes(std::string path) {
    while (path.size() > 1 && path.back() == '/') {
        path.pop_back();
    }
    return path;
}

std::string resolveRomRoot(const std::string& storageRoot, const std::string& configured) {
    const std::string defaultRoot = stripTrailingSlashes(storageRoot + "/retro-lab/roms");
    if (configured.empty()) {
        return defaultRoot;
    }
    std::string root = stripTrailingSlashes(configured);
    if (!root.empty() && root[0] != '/') {
        root = stripTrailingSlashes(storageRoot + "/" + root);
    }
    return root.empty() ? defaultRoot : root;
}

std::string parentFolder(const std::string& storageRoot, const std::string& current) {
    if (current.size() <= storageRoot.size()) {
        return storageRoot;
    }
    const size_t slash = current.find_last_of('/');
    if (slash == std::string::npos || slash < storageRoot.size()) {
        return storageRoot;
    }
    const std::string parent = current.substr(0, slash);
    return parent.size() < storageRoot.size() ? storageRoot : parent;
}

void loadFolderList(Launcher& state) {
    state.folderNames.clear();
    if (state.folderDir != state.storageRoot) {
        state.folderNames.push_back("..");
    }
    struct Context {
        std::vector<std::string> names;
    } context;
    const error_t error = directory_list(state.folderDir.c_str(), &context, [](const DirectoryEntry* entry, void* raw) {
        auto* ctx = static_cast<Context*>(raw);
        if (!entry->is_directory) {
            return;
        }
        const std::string name(entry->name);
        if (name.empty() || name[0] == '.' || name == "..") {
            return;
        }
        ctx->names.push_back(name);
    });
    if (error != ERROR_NONE && state.folderDir != state.storageRoot) {
        state.folderDir = state.storageRoot;
        loadFolderList(state);
        return;
    }
    std::sort(context.names.begin(), context.names.end(), [](const std::string& a, const std::string& b) {
        const int cmp = strcasecmp(a.c_str(), b.c_str());
        return cmp < 0 || (cmp == 0 && a < b);
    });
    for (const std::string& name : context.names) {
        state.folderNames.push_back(name);
    }
    if (state.folderSelection >= static_cast<int>(state.folderNames.size())) {
        state.folderSelection = std::max(0, static_cast<int>(state.folderNames.size()) - 1);
    }
    state.dirty = true;
}

void saveLauncherState(Launcher& state) {
    state.settings.launcher_tab = state.tab;
    std::snprintf(state.settings.rom_root, sizeof(state.settings.rom_root), "%s",
                  state.romRoot == state.defaultRomRoot ? "" : state.romRoot.c_str());
    std::snprintf(state.settings.launcher_rom, sizeof(state.settings.launcher_rom), "%s",
                  state.selectedPath.c_str());
    rg_settings_save(&state.settings);
}

void updateSelectedPath(Launcher& state) {
    if (state.visible.empty() || state.selection < 0 || state.selection >= static_cast<int>(state.visible.size())) {
        state.selectedPath.clear();
        return;
    }
    state.selectedPath = state.entries[state.visible[state.selection]].path;
}

void rebuildVisible(Launcher& state) {
    // Only show system tabs that actually have ROMs; ALL is always present.
    state.visibleTabs.clear();
    state.visibleTabs.push_back(TAB_ALL);
    for (int tab = TAB_GB; tab <= TAB_ZX; tab++) {
        if (tab == TAB_GBA && !kGbaSupported) {
            continue;
        }
        bool hasEntry = false;
        for (const RomEntry& entry : state.entries) {
            if (entry.tab == tab) {
                hasEntry = true;
                break;
            }
        }
        if (hasEntry) {
            state.visibleTabs.push_back(tab);
        }
    }
    if (std::find(state.visibleTabs.begin(), state.visibleTabs.end(), state.tab) == state.visibleTabs.end()) {
        state.tab = TAB_ALL;
    }
    state.visible.clear();
    for (size_t i = 0; i < state.entries.size(); i++) {
        if (state.tab == TAB_ALL || state.entries[i].tab == state.tab) {
            state.visible.push_back(static_cast<int>(i));
        }
    }
    state.selection = 0;
    if (!state.selectedPath.empty()) {
        for (size_t i = 0; i < state.visible.size(); i++) {
            if (state.entries[state.visible[i]].path == state.selectedPath) {
                state.selection = static_cast<int>(i);
                break;
            }
        }
    }
    if (state.screen == LauncherScreen::LIST) {
        if (state.focus == Focus::LIST && state.visible.empty()) {
            state.focus = Focus::TABS;
        } else if (state.focus == Focus::FOOTER && state.visible.empty()) {
            state.focus = Focus::TABS;
        }
    }
    updateSelectedPath(state);
}

void switchTab(Launcher& state, int delta) {
    if (state.visibleTabs.empty()) {
        return;
    }
    int index = 0;
    for (size_t i = 0; i < state.visibleTabs.size(); i++) {
        if (state.visibleTabs[i] == state.tab) {
            index = static_cast<int>(i);
            break;
        }
    }
    const int count = static_cast<int>(state.visibleTabs.size());
    index = (index + delta + count) % count;
    state.tab = state.visibleTabs[index];
    state.selectedPath.clear();
    rebuildVisible(state);
    state.dirty = true;
    state.error.clear();
}

void openFolderPicker(Launcher& state) {
    state.screen = LauncherScreen::FOLDER_PICKER;
    state.focus = Focus::LIST;
    state.folderDir = state.romRoot;
    if (state.folderDir.size() < state.storageRoot.size() ||
        state.folderDir.compare(0, state.storageRoot.size(), state.storageRoot) != 0) {
        state.folderDir = state.storageRoot;
    }
    state.folderSelection = 0;
    state.folderAction = 1;
    loadFolderList(state);
}

void cancelFolderPicker(Launcher& state) {
    state.screen = LauncherScreen::LIST;
    state.focus = Focus::LIST;
    state.dirty = true;
    state.error.clear();
}

void applyRomRoot(Launcher& state) {
    const std::string root = stripTrailingSlashes(state.folderDir);
    state.romRoot = root;
    state.settings.rom_root[0] = '\0';
    if (root != state.defaultRomRoot) {
        std::snprintf(state.settings.rom_root, sizeof(state.settings.rom_root), "%s", root.c_str());
    }
    createRomSubfolders(state.romRoot);
    state.entries = scanRoms(state.romRoot);
    state.selectedPath.clear();
    state.screen = LauncherScreen::LIST;
    state.focus = Focus::LIST;
    rebuildVisible(state);
    state.dirty = true;
    state.error.clear();
    rg_settings_save(&state.settings);
}

Layout computeLayout(int width, int height, const std::vector<int>& visibleTabs, bool folderPicker) {
    Layout l {};
    l.width = width;
    l.height = height;
    l.ui = std::clamp(std::min(width / 320, height / 240), 1, 4);
    l.margin = 8 * l.ui;
    l.titleScale = std::clamp(l.ui + 1, 2, 4);
    l.bodyScale = std::clamp(l.ui + 1, 2, 4);
    l.smallScale = std::clamp(l.ui, 1, 3);
    // Native Terminus 16-bitmap list rows: 1x on compact/mid panels, 2x on large 720p panels.
    l.listScale = l.ui >= 3 ? 2 : 1;
    l.actionH = std::max(18, 7 * l.smallScale + 8 * l.ui);
    const int titleH = gfx::FONT_DISPLAY.glyphHeight * l.titleScale;
    const int headerH = std::max(titleH, l.actionH);
    l.headerBottom = l.margin + headerH;
    auto buttonWidth = [&](const char* label) {
        return std::max(14 * l.ui, textWidthFont(label, gfx::FONT_5X7, l.smallScale) + 10 * l.ui);
    };
    const int btnY = l.margin + (headerH - l.actionH) / 2;
    const int exitW = buttonWidth("EXIT");
    const int inputW = buttonWidth("INPUT");
    const int romsW = buttonWidth("ROMS");
    const int headerGap = 6 * l.ui;
    l.exitRect = { width - l.margin - exitW, btnY, width - l.margin, btnY + l.actionH };
    l.controlsRect = { l.exitRect.x0 - headerGap - inputW, btnY, l.exitRect.x0 - headerGap, btnY + l.actionH };
    l.romsRect = { l.controlsRect.x0 - headerGap - romsW, btnY, l.controlsRect.x0 - headerGap, btnY + l.actionH };
    l.footerTop = height - l.margin - l.actionH;
    const int footerBtnW = std::max(buttonWidth("PLAY"), buttonWidth("CANCEL"));
    l.playRect = { width - l.margin - footerBtnW, l.footerTop, width - l.margin, l.footerTop + l.actionH };
    l.useRect = l.playRect;
    const int cancelW = buttonWidth("CANCEL");
    l.cancelRect = { l.useRect.x0 - 6 * l.ui - cancelW, l.footerTop, l.useRect.x0 - 6 * l.ui, l.footerTop + l.actionH };

    if (folderPicker) {
        l.tabRows = 0;
        l.tabTop = l.headerBottom;
        l.tabHeight = 0;
        l.listTop = l.headerBottom + 6 * l.ui + gfx::FONT_5X7.glyphHeight * l.smallScale + 5 * l.ui;
    } else {
        l.tabTop = l.headerBottom + 4 * l.ui;
        l.tabHeight = std::max(14 * l.ui, 7 * l.smallScale + 6 * l.ui);
        const int tabGap = 2 * l.ui;
        const int availW = width - 2 * l.margin;
        int maxLabelW = 0;
        for (int id : visibleTabs) {
            maxLabelW = std::max(maxLabelW, textWidthFont(kTabNames[id], gfx::FONT_5X7, l.smallScale));
        }
        const int minTabW = maxLabelW + 8 * l.ui;
        const int count = std::max(1, static_cast<int>(visibleTabs.size()));
        int cols = count;
        if (cols * minTabW + (cols - 1) * tabGap > availW) {
            cols = std::max(1, (availW + tabGap) / (minTabW + tabGap));
        }
        const int rows = (count + cols - 1) / cols;
        const int tabW = std::max(1, (availW - tabGap * (cols - 1)) / cols);
        for (int index = 0; index < static_cast<int>(visibleTabs.size()); index++) {
            const int row = index / cols;
            const int col = index % cols;
            const int x = l.margin + col * (tabW + tabGap);
            const int y = l.tabTop + row * (l.tabHeight + tabGap);
            l.tabRects[visibleTabs[index]] = { x, y, x + tabW, y + l.tabHeight };
        }
        l.tabRows = rows;
        const int tabsBottom = l.tabTop + rows * l.tabHeight + (rows - 1) * tabGap;
        l.listTop = tabsBottom + 5 * l.ui;
    }
    l.rowHeight = gfx::FONT_8X16.lineHeight * l.listScale + 8 * l.ui;
    l.listBottom = l.footerTop - 4 * l.ui;
    const int listHeight = std::max(1, l.listBottom - l.listTop);
    l.visibleRows = std::max(1, listHeight / l.rowHeight);
    return l;
}

gfx::Rect rowRect(const Layout& l, int index, int firstRow) {
    const int y = l.listTop + (index - firstRow) * l.rowHeight;
    return { l.margin, y, l.width - l.margin, y + l.rowHeight - 2 * l.ui };
}

int firstVisibleRow(const Layout& l, int selection, int count) {
    if (count <= l.visibleRows) {
        return 0;
    }
    int first = selection - l.visibleRows / 2;
    first = std::max(0, std::min(first, count - l.visibleRows));
    return first;
}

int rowMaxTextWidth(const Layout& l, const RomEntry& entry) {
    const int labelW = textWidthFont(entry.systemLabel, gfx::FONT_5X7, l.smallScale);
    const int textX = l.margin + 8 * l.ui;
    const int chipRight = l.width - l.margin - 6 * l.ui;
    return std::max(8, chipRight - labelW - 6 * l.ui - textX);
}

uint32_t marqueeOffset(const std::string& name, const Layout& l, int maxWidth, uint32_t nowMs) {
    const gfx::Font& listFont = gfx::FONT_8X16;
    const int textW = textWidthFont(name.c_str(), listFont, l.listScale);
    if (textW <= maxWidth) {
        return 0;
    }
    const int gap = std::max(8, textWidthFont("  ", listFont, l.listScale));
    const int total = textW + gap;
    const uint32_t pauseMs = 900;
    const int speedPxPerSec = std::max(18, 22 * l.ui);
    const uint32_t scrollMs = static_cast<uint32_t>(std::max(200, total * 1000 / speedPxPerSec));
    const uint32_t cycle = pauseMs + scrollMs;
    const uint32_t phase = nowMs % cycle;
    if (phase < pauseMs) {
        return 0;
    }
    return static_cast<uint32_t>((phase - pauseMs) * total / scrollMs);
}

void drawTextScaled(gfx::Surface& surface, int x, int y, const char* text, const gfx::Font& font,
                    uint16_t color, int scale) {
    gfx::TextStyle style;
    style.font = &font;
    style.foreground = color;
    style.opaque = false;
    style.scale = static_cast<uint8_t>(std::max(1, scale));
    surface.drawText(x, y, text, style);
}

void drawTitleText(gfx::Surface& surface, int x, int y, const char* text, const gfx::Font& font, int scale, uint16_t color, int shadow) {
    drawTextScaled(surface, x + shadow, y + shadow, text, font, th::BLACK, scale);
    drawTextScaled(surface, x, y, text, font, color, scale);
}

void drawActionButton(gfx::Surface& surface, const gfx::Rect& rect, const char* label, bool focused,
                      bool primary, bool enabled, int textScale) {
    if (!enabled) {
        surface.fillRect(rect.x0, rect.y0, rect.width(), rect.height(), th::PANEL);
        surface.drawRect(rect.x0, rect.y0, rect.width(), rect.height(), th::LINE);
    } else if (primary) {
        surface.fillRect(rect.x0, rect.y0, rect.width(), rect.height(), th::VALUE);
        surface.drawRect(rect.x0, rect.y0, rect.width(), rect.height(), focused ? th::WHITE : th::SUCCESS);
        if (focused) {
            surface.drawRect(rect.x0 + 1, rect.y0 + 1, rect.width() - 2, rect.height() - 2, th::WHITE);
        }
    } else {
        surface.fillRect(rect.x0, rect.y0, rect.width(), rect.height(), th::PANEL);
        if (focused) {
            surface.blendRect(rect.x0 + 1, rect.y0 + 1, rect.width() - 2, rect.height() - 2,
                              th::SELECTION, th::LIST_SELECTION_ALPHA);
        }
        surface.drawRect(rect.x0, rect.y0, rect.width(), rect.height(), focused ? th::WHITE : th::LINE);
    }
    const uint16_t fg = !enabled ? th::MUTED
        : (primary ? th::BG : (focused ? th::WHITE : th::TEXT));
    const int tw = textWidthFont(label, gfx::FONT_5X7, textScale);
    const int tx = rect.x0 + std::max(0, (rect.width() - tw) / 2);
    const int ty = rect.y0 + std::max(0, (rect.height() - gfx::FONT_5X7.glyphHeight * textScale) / 2);
    drawTextScaled(surface, tx, ty, label, gfx::FONT_5X7, fg, textScale);
}

void drawLauncher(gfx::Surface& surface, const Launcher& state, const Layout& l, uint32_t nowMs) {
    surface.clear(th::BG);

    const int titleH = gfx::FONT_DISPLAY.glyphHeight * l.titleScale;
    const int titleY = l.margin + std::max(0, (std::max(titleH, l.actionH) - titleH) / 2);
    const int shadow = std::max(1, l.ui - 1);
    const int titleMaxW = std::max(8, l.romsRect.x0 - l.margin - 6 * l.ui);
    const std::string title = fitText("RETRO LAB", gfx::FONT_DISPLAY, l.titleScale, titleMaxW);
    drawTitleText(surface, l.margin, titleY, title.c_str(), gfx::FONT_DISPLAY, l.titleScale, th::ACCENT, shadow);

    const bool headerFocused = state.focus == Focus::HEADER;
    drawActionButton(surface, l.romsRect, "ROMS", headerFocused && state.headerFocus == 0, false, true, l.smallScale);
    drawActionButton(surface, l.controlsRect, "INPUT", headerFocused && state.headerFocus == 1, false, true, l.smallScale);
    drawActionButton(surface, l.exitRect, "EXIT", headerFocused && state.headerFocus == 2, false, true, l.smallScale);

    for (int id : state.visibleTabs) {
        const gfx::Rect rect = l.tabRects[id];
        const bool selected = id == state.tab;
        surface.fillRect(rect.x0, rect.y0, rect.width(), rect.height(), th::PANEL);
        if (selected) {
            surface.blendRect(rect.x0 + 1, rect.y0 + 1, rect.width() - 2, rect.height() - 2,
                              th::SELECTION, th::TAB_SELECTION_ALPHA);
            surface.fillRect(rect.x0 + 2, rect.y1 - std::max(2, l.ui), rect.width() - 4, std::max(2, l.ui), th::ACCENT);
            surface.drawRect(rect.x0, rect.y0, rect.width(), rect.height(), th::ACCENT);
        } else {
            surface.drawRect(rect.x0, rect.y0, rect.width(), rect.height(), th::LINE);
        }
        if (selected && state.focus == Focus::TABS) {
            surface.drawRect(rect.x0, rect.y0, rect.width(), rect.height(), th::WHITE);
        }
        const uint16_t fg = selected ? th::WHITE : th::MUTED;
        const int tw = textWidthFont(kTabNames[id], gfx::FONT_5X7, l.smallScale);
        const int tx = rect.x0 + std::max(0, (rect.width() - tw) / 2);
        const int ty = rect.y0 + std::max(0, (rect.height() - gfx::FONT_5X7.glyphHeight * l.smallScale) / 2);
        drawTextScaled(surface, tx, ty, kTabNames[id], gfx::FONT_5X7, fg, l.smallScale);
    }

    const gfx::Font& prop = gfx::FONT_5X7_PROPORTIONAL;
    if (state.visible.empty()) {
        const gfx::Rect box { l.margin, l.listTop, l.width - l.margin, l.listBottom };
        if (box.height() > 4) {
            surface.fillRect(box.x0, box.y0, box.width(), box.height(), th::PANEL);
            surface.drawRect(box.x0, box.y0, box.width(), box.height(), th::LINE);
        }
        int x = box.x0 + 8 * l.ui;
        int y = box.y0 + 8 * l.ui;
        const int maxW = std::max(8, box.width() - 16 * l.ui);
        const int headScale = std::clamp(l.ui, 2, 3);
        const std::string headline = fitText("NO ROMS FOUND", gfx::FONT_DISPLAY, headScale, maxW);
        drawTitleText(surface, x, y, headline.c_str(), gfx::FONT_DISPLAY, headScale, th::ACCENT, shadow);
        y += gfx::FONT_DISPLAY.glyphHeight * headScale + 6 * l.ui;
        const std::string line1 = fitText("PUT ROMS IN THESE FOLDERS", prop, l.bodyScale, maxW);
        drawTextScaled(surface, x, y, line1.c_str(), prop, th::MUTED, l.bodyScale);
        y += prop.glyphHeight * l.bodyScale + 5 * l.ui;
        const std::string pathLine = fitText(toDisplayText(state.romRoot), prop, l.bodyScale, maxW);
        drawTextScaled(surface, x, y, pathLine.c_str(), prop, th::VALUE, l.bodyScale);
        y += prop.glyphHeight * l.bodyScale + 6 * l.ui;
        const std::string folders1 = fitText(kGbaSupported ? "gb  gbc  nes  sms  gba" : "gb  gbc  nes  sms",
            prop, l.bodyScale, maxW);
        drawTextScaled(surface, x, y, folders1.c_str(), prop, th::MUTED, l.bodyScale);
        y += prop.glyphHeight * l.bodyScale + 4 * l.ui;
        const std::string folders2 = fitText("gg  sg  pokemini  zx", prop, l.bodyScale, maxW);
        drawTextScaled(surface, x, y, folders2.c_str(), prop, th::MUTED, l.bodyScale);
        y += prop.glyphHeight * l.bodyScale + 5 * l.ui;
        const std::string hint = fitText("ROMS: CHANGE ROM FOLDER", prop, l.bodyScale, maxW);
        if (y + prop.glyphHeight * l.bodyScale <= box.y1 - 4 * l.ui) {
            drawTextScaled(surface, x, y, hint.c_str(), prop, th::ACCENT, l.bodyScale);
        }
    } else {
        const gfx::Font& listFont = gfx::FONT_8X16;
        const int listScale = l.listScale;
        const int first = firstVisibleRow(l, state.selection, static_cast<int>(state.visible.size()));
        for (int row = 0; row < l.visibleRows; row++) {
            const int index = first + row;
            if (index >= static_cast<int>(state.visible.size())) {
                break;
            }
            const RomEntry& entry = state.entries[state.visible[index]];
            const gfx::Rect rect = rowRect(l, index, first);
            const bool selected = index == state.selection;
            const uint16_t background = selected ? th::PANEL : th::BG;
            if (selected) {
                surface.fillRect(rect.x0, rect.y0, rect.width(), rect.height(), background);
                const int selectionAlpha = state.focus == Focus::LIST
                    ? th::LIST_SELECTION_ALPHA
                    : std::max(1, th::LIST_SELECTION_ALPHA * 26 / 46);
                surface.blendRect(rect.x0, rect.y0, rect.width(), rect.height(), th::SELECTION, selectionAlpha);
                surface.fillRect(rect.x0, rect.y0, std::max(2, 2 * l.ui), rect.height(), th::ACCENT);
                if (state.focus == Focus::LIST) {
                    surface.drawRect(rect.x0, rect.y0, rect.width(), rect.height(), th::WHITE);
                }
            }
            const int textX = l.margin + 8 * l.ui;
            const int textY = rect.y0 + std::max(0, (rect.height() - listFont.glyphHeight * listScale) / 2);
            const int maxTextW = rowMaxTextWidth(l, entry);
            const uint16_t foreground = selected ? th::WHITE : 0xCE79;
            if (selected && state.focus == Focus::LIST && textWidthFont(entry.name.c_str(), listFont, listScale) > maxTextW) {
                const int textW = textWidthFont(entry.name.c_str(), listFont, listScale);
                const int gap = std::max(8, textWidthFont("  ", listFont, listScale));
                const int total = textW + gap;
                const uint32_t offset = marqueeOffset(entry.name, l, maxTextW, nowMs);
                const gfx::Rect clip { textX, rect.y0, textX + maxTextW, rect.y1 };
                surface.setClip(clip);
                drawTextScaled(surface, textX - static_cast<int>(offset), textY, entry.name.c_str(), listFont, foreground, listScale);
                drawTextScaled(surface, textX - static_cast<int>(offset) + total, textY, entry.name.c_str(), listFont, foreground, listScale);
                surface.resetClip();
            } else {
                const std::string shown = fitText(entry.name, listFont, listScale, maxTextW);
                drawTextScaled(surface, textX, textY, shown.c_str(), listFont, foreground, listScale);
            }
            const int labelW = textWidthFont(entry.systemLabel, gfx::FONT_5X7, l.smallScale);
            const int labelX = rect.x1 - 6 * l.ui - labelW;
            const int labelY = rect.y0 + std::max(0, (rect.height() - gfx::FONT_5X7.glyphHeight * l.smallScale) / 2);
            drawTextScaled(surface, labelX, labelY, entry.systemLabel, gfx::FONT_5X7,
                            selected ? th::VALUE : th::MUTED, l.smallScale);
        }
    }

    const bool hasRoms = !state.visible.empty();
    drawActionButton(surface, l.playRect, "PLAY", state.focus == Focus::FOOTER, true, hasRoms, l.smallScale);

    const int hintX = l.margin;
    const int hintY = l.footerTop + std::max(0, (l.actionH - gfx::FONT_5X7.glyphHeight * l.smallScale) / 2);
    const int hintMaxW = std::max(8, l.playRect.x0 - 6 * l.ui - hintX);
    const char* hint = "UP/DN MOVE  L/R TAB  Z PLAY  R ROMS  I INPUT";
    if (state.hasTouch) {
        hint = hasRoms ? "SELECT TAB/ROM, PLAY" : "SELECT ROMS TO CHANGE FOLDER";
    }
    std::string footerText = !state.error.empty() ? state.error : hint;
    footerText = fitText(footerText, gfx::FONT_5X7, l.smallScale, hintMaxW);
    drawTextScaled(surface, hintX, hintY, footerText.c_str(), gfx::FONT_5X7,
                   !state.error.empty() ? th::DANGER : th::MUTED, l.smallScale);
}

void drawFolderPicker(gfx::Surface& surface, const Launcher& state, const Layout& l) {
    surface.clear(th::BG);

    const int titleH = gfx::FONT_DISPLAY.glyphHeight * l.titleScale;
    const int titleY = l.margin + std::max(0, (std::max(titleH, l.actionH) - titleH) / 2);
    const int titleScale = l.titleScale;
    const std::string title = fitText("ROM FOLDER", gfx::FONT_DISPLAY, titleScale, l.width - 2 * l.margin);
    drawTitleText(surface, l.margin, titleY, title.c_str(), gfx::FONT_DISPLAY, titleScale, th::ACCENT, std::max(1, l.ui - 1));

    const gfx::Font& prop = gfx::FONT_5X7_PROPORTIONAL;
    const int pathY = l.headerBottom + 3 * l.ui;
    const std::string pathText = fitText(toDisplayText(state.folderDir), gfx::FONT_5X7, l.smallScale, l.width - 2 * l.margin);
    drawTextScaled(surface, l.margin, pathY, pathText.c_str(), gfx::FONT_5X7, th::VALUE, l.smallScale);
    const int ruleY = l.listTop - 3 * l.ui;
    surface.hline(l.margin, ruleY, l.width - 2 * l.margin, th::LINE);

    if (state.folderNames.empty()) {
        const std::string emptyText = fitText("NO SUBFOLDERS", prop, l.bodyScale, l.width - 2 * l.margin - 16 * l.ui);
        drawTextScaled(surface, l.margin + 8 * l.ui, l.listTop + 12 * l.ui, emptyText.c_str(), prop, th::MUTED, l.bodyScale);
    } else {
        const gfx::Font& listFont = gfx::FONT_8X16;
        const int listScale = l.listScale;
        const int first = firstVisibleRow(l, state.folderSelection, static_cast<int>(state.folderNames.size()));
        for (int row = 0; row < l.visibleRows; row++) {
            const int index = first + row;
            if (index >= static_cast<int>(state.folderNames.size())) {
                break;
            }
            const gfx::Rect rect = rowRect(l, index, first);
            const bool selected = index == state.folderSelection;
            const uint16_t background = selected ? th::PANEL : th::BG;
            if (selected) {
                surface.fillRect(rect.x0, rect.y0, rect.width(), rect.height(), background);
                const int selectionAlpha = state.focus == Focus::LIST
                    ? th::LIST_SELECTION_ALPHA
                    : std::max(1, th::LIST_SELECTION_ALPHA * 26 / 46);
                surface.blendRect(rect.x0, rect.y0, rect.width(), rect.height(), th::SELECTION, selectionAlpha);
                surface.fillRect(rect.x0, rect.y0, std::max(2, 2 * l.ui), rect.height(), th::ACCENT);
                if (state.focus == Focus::LIST) {
                    surface.drawRect(rect.x0, rect.y0, rect.width(), rect.height(), th::WHITE);
                }
            }
            const int textX = l.margin + 8 * l.ui;
            const int textY = rect.y0 + std::max(0, (rect.height() - listFont.glyphHeight * listScale) / 2);
            const std::string shown = fitText(toDisplayText(state.folderNames[index]), listFont, listScale,
                                              rect.width() - 16 * l.ui);
            drawTextScaled(surface, textX, textY, shown.c_str(), listFont, selected ? th::WHITE : 0xCE79, listScale);
        }
    }

    const bool footerFocused = state.focus == Focus::FOOTER;
    drawActionButton(surface, l.cancelRect, "CANCEL", footerFocused && state.folderAction == 0, false, true, l.smallScale);
    drawActionButton(surface, l.useRect, "USE", footerFocused && state.folderAction == 1, true, true, l.smallScale);

    const int hintX = l.margin;
    const int hintY = l.footerTop + std::max(0, (l.actionH - gfx::FONT_5X7.glyphHeight * l.smallScale) / 2);
    const int hintMaxW = std::max(8, l.cancelRect.x0 - 6 * l.ui - hintX);
    const char* hint = state.hasTouch ? "SELECT FOLDER TO OPEN" : "UP/DN  Z OPEN  U USE  ESC CANCEL";
    std::string footerText = !state.error.empty() ? state.error : hint;
    footerText = fitText(footerText, gfx::FONT_5X7, l.smallScale, hintMaxW);
    drawTextScaled(surface, hintX, hintY, footerText.c_str(), gfx::FONT_5X7,
                   !state.error.empty() ? th::DANGER : th::MUTED, l.smallScale);
}

void drawControls(gfx::Surface& surface, const Launcher& state, const Layout& l) {
    surface.clear(th::BG);

    const int titleH = gfx::FONT_DISPLAY.glyphHeight * l.titleScale;
    const int titleY = l.margin + std::max(0, (std::max(titleH, l.actionH) - titleH) / 2);
    const std::string title = fitText("CONTROLS", gfx::FONT_DISPLAY, l.titleScale, l.width - 2 * l.margin);
    drawTitleText(surface, l.margin, titleY, title.c_str(), gfx::FONT_DISPLAY, l.titleScale,
                  th::ACCENT, std::max(1, l.ui - 1));

    const int subY = l.headerBottom + 3 * l.ui;
    const std::string sub = fitText(state.hasKeyboard ? "GAMEPAD + KEYBOARD" : "GAMEPAD",
                                    gfx::FONT_5X7, l.smallScale, l.width - 2 * l.margin);
    drawTextScaled(surface, l.margin, subY, sub.c_str(), gfx::FONT_5X7, th::VALUE, l.smallScale);
    surface.hline(l.margin, l.listTop - 3 * l.ui, l.width - 2 * l.margin, th::LINE);

    const gfx::Font& listFont = gfx::FONT_8X16;
    const int listScale = l.listScale;
    const int count = controlRowCount(state);
    const int first = firstVisibleRow(l, state.controlsSelection, count);
    for (int row = 0; row < l.visibleRows; row++) {
        const int index = first + row;
        if (index >= count) {
            break;
        }
        const gfx::Rect rect = rowRect(l, index, first);
        const bool selected = index == state.controlsSelection;
        if (selected) {
            surface.fillRect(rect.x0, rect.y0, rect.width(), rect.height(), th::PANEL);
            surface.blendRect(rect.x0, rect.y0, rect.width(), rect.height(),
                              th::SELECTION, th::LIST_SELECTION_ALPHA);
            surface.fillRect(rect.x0, rect.y0, std::max(2, 2 * l.ui), rect.height(), th::ACCENT);
            surface.drawRect(rect.x0, rect.y0, rect.width(), rect.height(), th::WHITE);
        }
        const ControlRow control = controlRowAt(state, index);
        const std::string label = controlRowLabel(control);
        const std::string value = controlRowValue(state, control);
        const int textX = l.margin + 8 * l.ui;
        const int textY = rect.y0 + std::max(0, (rect.height() - listFont.glyphHeight * listScale) / 2);
        int valueX = rect.x1 - 8 * l.ui;
        if (!value.empty()) {
            const int valueW = textWidthFont(value.c_str(), listFont, listScale);
            valueX -= valueW;
            drawTextScaled(surface, valueX, textY, value.c_str(), listFont,
                           selected ? th::WHITE : th::VALUE, listScale);
        }
        const int labelMaxW = std::max(8, valueX - (value.empty() ? 0 : 6 * l.ui) - textX);
        const std::string shown = fitText(label, listFont, listScale, labelMaxW);
        drawTextScaled(surface, textX, textY, shown.c_str(), listFont,
                       selected ? th::WHITE : 0xCE79, listScale);
    }

    const int hintX = l.margin;
    const int hintY = l.footerTop + std::max(0, (l.actionH - gfx::FONT_5X7.glyphHeight * l.smallScale) / 2);
    const char* hint = state.hasTouch ? "SELECT ROW TO REMAP" : "UP/DN MOVE  Z REMAP  ESC BACK";
    const std::string footerText = fitText(hint, gfx::FONT_5X7, l.smallScale, l.width - 2 * l.margin);
    drawTextScaled(surface, hintX, hintY, footerText.c_str(), gfx::FONT_5X7, th::MUTED, l.smallScale);
}

void drawCapture(gfx::Surface& surface, const Launcher& state, const Layout& l) {
    surface.clear(th::BG);

    const int titleH = gfx::FONT_DISPLAY.glyphHeight * l.titleScale;
    const int titleY = l.margin + std::max(0, (std::max(titleH, l.actionH) - titleH) / 2);
    const char* rawTitle = state.captureKind == CaptureKind::PAD ? "REMAP GAMEPAD" : "REMAP KEYBOARD";
    const std::string title = fitText(rawTitle, gfx::FONT_DISPLAY, l.titleScale, l.width - 2 * l.margin);
    drawTitleText(surface, l.margin, titleY, title.c_str(), gfx::FONT_DISPLAY, l.titleScale,
                  th::ACCENT, std::max(1, l.ui - 1));

    const int subY = l.headerBottom + 3 * l.ui;
    const std::string sub = fitText(std::string("ACTION: ") + kActionLabels[state.captureAction],
                                    gfx::FONT_5X7, l.smallScale, l.width - 2 * l.margin);
    drawTextScaled(surface, l.margin, subY, sub.c_str(), gfx::FONT_5X7, th::VALUE, l.smallScale);
    surface.hline(l.margin, l.listTop - 3 * l.ui, l.width - 2 * l.margin, th::LINE);

    const char* rawPrompt = "PRESS A KEY";
    if (state.captureKind == CaptureKind::PAD) {
        rawPrompt = state.capturePadArmed ? "PRESS A BUTTON" : "RELEASE BUTTONS";
    }
    const std::string prompt = fitText(rawPrompt, gfx::FONT_8X16, l.bodyScale, l.width - 2 * l.margin);
    const int promptY = l.listTop + std::max(0, (l.listBottom - l.listTop -
        gfx::FONT_8X16.glyphHeight * l.bodyScale) / 2 - 6 * l.ui);
    const int promptW = textWidthFont(prompt.c_str(), gfx::FONT_8X16, l.bodyScale);
    drawTextScaled(surface, l.margin + std::max(0, (l.width - 2 * l.margin - promptW) / 2), promptY,
                   prompt.c_str(), gfx::FONT_8X16, th::TEXT, l.bodyScale);

    ControlRow currentRow { state.captureKind == CaptureKind::PAD ? ControlRowKind::PAD : ControlRowKind::KEY,
                            state.captureAction };
    const std::string current = fitText("CURRENT: " + controlRowValue(state, currentRow),
                                        gfx::FONT_5X7, l.smallScale, l.width - 2 * l.margin);
    const int currentW = textWidthFont(current.c_str(), gfx::FONT_5X7, l.smallScale);
    drawTextScaled(surface, l.margin + std::max(0, (l.width - 2 * l.margin - currentW) / 2),
                   promptY + gfx::FONT_8X16.glyphHeight * l.bodyScale + 12 * l.ui,
                   current.c_str(), gfx::FONT_5X7, th::MUTED, l.smallScale);

    drawActionButton(surface, l.cancelRect, "CANCEL", false, false, true, l.smallScale);
    const int hintX = l.margin;
    const int hintY = l.footerTop + std::max(0, (l.actionH - gfx::FONT_5X7.glyphHeight * l.smallScale) / 2);
    const int hintMaxW = std::max(8, l.cancelRect.x0 - 6 * l.ui - hintX);
    const std::string hintText = fitText("ESC/Q CANCEL OR SELECT CANCEL", gfx::FONT_5X7, l.smallScale, hintMaxW);
    drawTextScaled(surface, hintX, hintY, hintText.c_str(), gfx::FONT_5X7, th::MUTED, l.smallScale);
}

bool mapTouchToLogical(const Launcher& state, uint16_t panelX, uint16_t panelY, const Layout& l, int& outX, int& outY) {
    const gfx::Rect& rect = state.frameRect;
    if (rect.width() <= 0 || rect.height() <= 0) {
        return false;
    }
    const float lx = static_cast<float>(panelX) - static_cast<float>(rect.x0);
    const float ly = static_cast<float>(panelY) - static_cast<float>(rect.y0);
    const float cw = static_cast<float>(rect.width());
    const float ch = static_cast<float>(rect.height());
    float x;
    float y;
    switch (state.rotationTurns) {
        case 1:
            x = (ch - 1.0f - ly) * l.width / ch;
            y = lx * l.height / cw;
            break;
        case 2:
            x = (cw - 1.0f - lx) * l.width / cw;
            y = (ch - 1.0f - ly) * l.height / ch;
            break;
        case 3:
            x = ly * l.width / ch;
            y = (cw - 1.0f - lx) * l.height / cw;
            break;
        default:
            x = lx * l.width / cw;
            y = ly * l.height / ch;
            break;
    }
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x > l.width - 1) x = l.width - 1;
    if (y > l.height - 1) y = l.height - 1;
    outX = static_cast<int>(x);
    outY = static_cast<int>(y);
    return true;
}

void selectDelta(Launcher& state, int delta) {
    if (state.visible.empty()) {
        return;
    }
    const int count = static_cast<int>(state.visible.size());
    state.selection = (state.selection + delta) % count;
    if (state.selection < 0) {
        state.selection += count;
    }
    updateSelectedPath(state);
    state.dirty = true;
    state.error.clear();
}

void selectFolderDelta(Launcher& state, int delta) {
    if (state.folderNames.empty()) {
        return;
    }
    const int count = static_cast<int>(state.folderNames.size());
    state.folderSelection = (state.folderSelection + delta) % count;
    if (state.folderSelection < 0) {
        state.folderSelection += count;
    }
    state.dirty = true;
}

void openSelectedFolder(Launcher& state) {
    if (state.folderNames.empty()) {
        return;
    }
    const std::string name = state.folderNames[state.folderSelection];
    if (name == "..") {
        state.folderDir = parentFolder(state.storageRoot, state.folderDir);
    } else {
        state.folderDir = stripTrailingSlashes(state.folderDir + "/" + name);
    }
    state.folderSelection = 0;
    loadFolderList(state);
}

void openControls(Launcher& state) {
    state.screen = LauncherScreen::CONTROLS;
    state.focus = Focus::LIST;
    state.controlsSelection = 0;
    state.dirty = true;
}

void closeControls(Launcher& state) {
    state.screen = LauncherScreen::LIST;
    state.focus = Focus::HEADER;
    state.headerFocus = 1;
    state.dirty = true;
}

void finishCapture(Launcher& state) {
    state.screen = LauncherScreen::CONTROLS;
    state.focus = Focus::LIST;
    state.controlsSelection = std::clamp(state.controlsSelection, 0, std::max(0, controlRowCount(state) - 1));
    state.captureBlockKey = 0;
    state.capturePadArmed = false;
    state.gamepadButtons = state.capturePrevButtons;
    state.gamepadDirMask = 0;
    state.dirty = true;
}

void beginCapture(Launcher& state, CaptureKind kind, int action, uint32_t blockKey = 0) {
    state.screen = LauncherScreen::CAPTURE;
    state.captureKind = kind;
    state.captureAction = action;
    state.captureBlockKey = blockKey;
    state.capturePadArmed = false;
    state.capturePrevButtons = state.gamepadButtons;
    state.dirty = true;
}

void resetControls(Launcher& state) {
    for (int action = 0; action < RG_SETTINGS_KEYMAP_COUNT; action++) {
        const auto keyAction = static_cast<rg_keymap_action_t>(action);
        state.settings.key_bindings[action] = rg_settings_default_key_binding(keyAction);
        state.settings.gamepad_bindings[action] = rg_settings_default_gamepad_binding(keyAction);
    }
    rg_settings_save(&state.settings);
    state.dirty = true;
}

void bindCapturedKey(Launcher& state, uint32_t key) {
    state.settings.key_bindings[state.captureAction] = key;
    rg_settings_save(&state.settings);
    finishCapture(state);
}

void bindCapturedGamepad(Launcher& state, uint8_t button) {
    state.settings.gamepad_bindings[state.captureAction] = button;
    rg_settings_save(&state.settings);
    finishCapture(state);
}

void activateControlsRow(Launcher& state) {
    const int count = controlRowCount(state);
    if (count <= 0) {
        return;
    }
    state.controlsSelection = std::clamp(state.controlsSelection, 0, count - 1);
    const ControlRow row = controlRowAt(state, state.controlsSelection);
    switch (row.kind) {
        case ControlRowKind::PAD:
            beginCapture(state, CaptureKind::PAD, row.action);
            break;
        case ControlRowKind::KEY:
            beginCapture(state, CaptureKind::KEY, row.action);
            break;
        case ControlRowKind::RESET:
            resetControls(state);
            break;
        case ControlRowKind::BACK:
            closeControls(state);
            break;
    }
}

void handleDirection(Launcher& state, const Layout& l, int dx, int dy) {
    (void)l;
    if (state.screen == LauncherScreen::CAPTURE) {
        return;
    }
    if (state.screen == LauncherScreen::CONTROLS) {
        if (dy == 0) {
            return;
        }
        const int count = controlRowCount(state);
        if (count <= 0) {
            return;
        }
        state.controlsSelection = (state.controlsSelection + (dy > 0 ? 1 : count - 1)) % count;
        state.dirty = true;
        return;
    }
    if (state.screen == LauncherScreen::FOLDER_PICKER) {
        if (state.focus == Focus::FOOTER) {
            if (dx != 0) {
                state.folderAction = state.folderAction == 0 ? 1 : 0;
                state.dirty = true;
            } else if (dy != 0) {
                state.focus = Focus::LIST;
                state.dirty = true;
            }
            return;
        }
        const int count = static_cast<int>(state.folderNames.size());
        if (count == 0) {
            if (dy != 0) {
                state.focus = Focus::FOOTER;
                state.folderAction = 0;
                state.dirty = true;
            }
            return;
        }
        if (dy < 0) {
            if (state.folderSelection > 0) {
                state.folderSelection--;
                state.dirty = true;
            } else {
                state.focus = Focus::FOOTER;
                state.folderAction = 0;
                state.dirty = true;
            }
        } else if (dy > 0) {
            if (state.folderSelection + 1 < count) {
                state.folderSelection++;
                state.dirty = true;
            } else {
                state.focus = Focus::FOOTER;
                state.folderAction = 1;
                state.dirty = true;
            }
        }
        return;
    }

    if (state.focus == Focus::HEADER) {
        if (dx != 0) {
            state.headerFocus = (state.headerFocus + (dx > 0 ? 1 : 2)) % 3;
            state.dirty = true;
        } else if (dy > 0) {
            state.focus = Focus::TABS;
            state.dirty = true;
        }
    } else if (state.focus == Focus::TABS) {
        if (dx != 0) {
            switchTab(state, dx > 0 ? 1 : -1);
        } else if (dy < 0) {
            state.focus = Focus::HEADER;
            state.dirty = true;
        } else if (dy > 0) {
            if (!state.visible.empty()) {
                state.focus = Focus::LIST;
                state.dirty = true;
            }
        }
    } else if (state.focus == Focus::LIST) {
        if (dx != 0) {
            switchTab(state, dx > 0 ? 1 : -1);
            if (state.visible.empty()) {
                state.focus = Focus::TABS;
            }
            state.dirty = true;
        } else if (dy < 0) {
            if (state.selection > 0) {
                state.selection--;
                updateSelectedPath(state);
                state.dirty = true;
                state.error.clear();
            } else {
                state.focus = Focus::TABS;
                state.dirty = true;
            }
        } else if (dy > 0) {
            if (state.selection + 1 < static_cast<int>(state.visible.size())) {
                state.selection++;
                updateSelectedPath(state);
                state.dirty = true;
                state.error.clear();
            } else {
                state.focus = Focus::FOOTER;
                state.dirty = true;
            }
        }
    } else {
        if (dy < 0) {
            state.focus = state.visible.empty() ? Focus::TABS : Focus::LIST;
            state.dirty = true;
        }
    }
}

void activateFocused(Launcher& state, const Layout& l) {
    (void)l;
    if (state.screen == LauncherScreen::CAPTURE) {
        return;
    }
    if (state.screen == LauncherScreen::CONTROLS) {
        activateControlsRow(state);
        return;
    }
    if (state.screen == LauncherScreen::FOLDER_PICKER) {
        if (state.focus == Focus::FOOTER) {
            if (state.folderAction == 0) {
                cancelFolderPicker(state);
            } else {
                applyRomRoot(state);
            }
        } else {
            openSelectedFolder(state);
        }
        return;
    }
    switch (state.focus) {
        case Focus::HEADER:
            if (state.headerFocus == 0) {
                openFolderPicker(state);
            } else if (state.headerFocus == 1) {
                openControls(state);
            } else {
                state.quit = true;
            }
            break;
        case Focus::TABS:
            if (!state.visible.empty()) {
                state.focus = Focus::LIST;
                state.dirty = true;
            }
            break;
        case Focus::LIST:
        case Focus::FOOTER:
            if (!state.visible.empty()) {
                state.play = true;
            }
            break;
    }
}

void handleTap(Launcher& state, const Layout& l, int x, int y) {
    if (state.screen == LauncherScreen::CAPTURE) {
        if (l.cancelRect.contains(x, y)) {
            finishCapture(state);
        }
        return;
    }
    if (state.screen == LauncherScreen::CONTROLS) {
        const int count = controlRowCount(state);
        const int first = firstVisibleRow(l, state.controlsSelection, count);
        for (int row = 0; row < l.visibleRows; row++) {
            const int index = first + row;
            if (index >= count) {
                break;
            }
            if (rowRect(l, index, first).contains(x, y)) {
                state.controlsSelection = index;
                state.dirty = true;
                activateControlsRow(state);
                return;
            }
        }
        return;
    }
    if (state.screen == LauncherScreen::FOLDER_PICKER) {
        if (l.cancelRect.contains(x, y)) {
            state.focus = Focus::FOOTER;
            state.folderAction = 0;
            state.dirty = true;
            cancelFolderPicker(state);
            return;
        }
        if (l.useRect.contains(x, y)) {
            state.focus = Focus::FOOTER;
            state.folderAction = 1;
            state.dirty = true;
            applyRomRoot(state);
            return;
        }
        if (state.focus == Focus::FOOTER) {
            state.focus = Focus::LIST;
            state.dirty = true;
        }
        const int first = firstVisibleRow(l, state.folderSelection, static_cast<int>(state.folderNames.size()));
        for (int row = 0; row < l.visibleRows; row++) {
            const int index = first + row;
            if (index >= static_cast<int>(state.folderNames.size())) {
                break;
            }
            if (rowRect(l, index, first).contains(x, y)) {
                state.folderSelection = index;
                openSelectedFolder(state);
                return;
            }
        }
        return;
    }

    if (l.exitRect.contains(x, y)) {
        state.focus = Focus::HEADER;
        state.headerFocus = 2;
        state.quit = true;
        return;
    }
    if (l.controlsRect.contains(x, y)) {
        state.focus = Focus::HEADER;
        state.headerFocus = 1;
        state.dirty = true;
        openControls(state);
        return;
    }
    if (l.romsRect.contains(x, y)) {
        state.focus = Focus::HEADER;
        state.headerFocus = 0;
        state.dirty = true;
        openFolderPicker(state);
        return;
    }
    for (int id : state.visibleTabs) {
        if (l.tabRects[id].contains(x, y)) {
            state.focus = Focus::TABS;
            if (state.tab != id) {
                state.tab = id;
                state.selectedPath.clear();
                rebuildVisible(state);
                state.focus = Focus::TABS;
                state.dirty = true;
                state.error.clear();
            } else {
                state.dirty = true;
            }
            return;
        }
    }
    if (l.playRect.contains(x, y)) {
        if (!state.visible.empty()) {
            state.focus = Focus::FOOTER;
            state.dirty = true;
            state.play = true;
        }
        return;
    }
    const int first = firstVisibleRow(l, state.selection, static_cast<int>(state.visible.size()));
    for (int row = 0; row < l.visibleRows; row++) {
        const int index = first + row;
        if (index >= static_cast<int>(state.visible.size())) {
            break;
        }
        if (rowRect(l, index, first).contains(x, y)) {
            state.focus = Focus::LIST;
            state.selection = index;
            updateSelectedPath(state);
            state.dirty = true;
            state.error.clear();
            return;
        }
    }
    if (state.focus == Focus::FOOTER) {
        state.focus = Focus::LIST;
        state.dirty = true;
    }
}

void handleKey(Launcher& state, const Layout& l, uint32_t key) {
    if (state.screen == LauncherScreen::CAPTURE) {
        if (state.captureKind == CaptureKind::PAD && (key == CODEPOINT_ESCAPE || key == 'q' || key == 'Q')) {
            finishCapture(state);
        }
        return;
    }
    if (state.screen == LauncherScreen::CONTROLS) {
        switch (key) {
            case CODEPOINT_ARROW_UP:
            case 'w':
            case 'W':
                handleDirection(state, l, 0, -1);
                break;
            case CODEPOINT_ARROW_DOWN:
            case 's':
            case 'S':
                handleDirection(state, l, 0, 1);
                break;
            case CODEPOINT_ENTER:
            case '\r':
            case ' ':
            case 'z':
            case 'Z':
                activateFocused(state, l);
                if (state.screen == LauncherScreen::CAPTURE && state.captureKind == CaptureKind::KEY) {
                    state.captureBlockKey = key;
                }
                break;
            case CODEPOINT_ESCAPE:
            case 'q':
            case 'Q':
                closeControls(state);
                break;
            default:
                break;
        }
        return;
    }
    if (state.screen == LauncherScreen::FOLDER_PICKER) {
        switch (key) {
            case CODEPOINT_ARROW_UP:
            case 'w':
            case 'W':
                handleDirection(state, l, 0, -1);
                break;
            case CODEPOINT_ARROW_DOWN:
            case 's':
            case 'S':
                handleDirection(state, l, 0, 1);
                break;
            case CODEPOINT_ARROW_LEFT:
            case 'a':
            case 'A':
                handleDirection(state, l, -1, 0);
                break;
            case CODEPOINT_ARROW_RIGHT:
            case 'd':
            case 'D':
                handleDirection(state, l, 1, 0);
                break;
            case CODEPOINT_ENTER:
            case '\r':
            case ' ':
            case 'z':
            case 'Z':
                activateFocused(state, l);
                break;
            case 'u':
            case 'U':
                applyRomRoot(state);
                break;
            case CODEPOINT_ESCAPE:
            case 'q':
            case 'Q':
                cancelFolderPicker(state);
                break;
            default:
                break;
        }
        return;
    }

    switch (key) {
        case CODEPOINT_ARROW_UP:
        case 'w':
        case 'W':
            handleDirection(state, l, 0, -1);
            break;
        case CODEPOINT_ARROW_DOWN:
        case 's':
        case 'S':
            handleDirection(state, l, 0, 1);
            break;
        case CODEPOINT_ARROW_LEFT:
        case 'a':
        case 'A':
            handleDirection(state, l, -1, 0);
            break;
        case CODEPOINT_ARROW_RIGHT:
        case 'd':
        case 'D':
            handleDirection(state, l, 1, 0);
            break;
        case CODEPOINT_ENTER:
        case '\r':
        case ' ':
        case 'z':
        case 'Z':
            activateFocused(state, l);
            if (state.screen == LauncherScreen::CAPTURE && state.captureKind == CaptureKind::KEY) {
                state.captureBlockKey = key;
            }
            break;
        case 'r':
        case 'R':
            openFolderPicker(state);
            break;
        case 'i':
        case 'I':
            openControls(state);
            break;
        case CODEPOINT_ESCAPE:
        case 'q':
        case 'Q':
            state.quit = true;
            break;
        default:
            break;
    }
}

void handleSwipe(Launcher& state, const Layout& l, int dx, int dy) {
    if (abs(dx) > 28 && abs(dx) > abs(dy)) {
        if (state.screen == LauncherScreen::LIST) {
            switchTab(state, dx < 0 ? 1 : -1);
        }
        return;
    }
    if (abs(dy) <= 24 || abs(dy) <= abs(dx)) {
        return;
    }
    const int steps = std::max(1, abs(dy) / std::max(1, l.rowHeight));
    const int delta = dy < 0 ? steps : -steps;
    if (state.screen == LauncherScreen::CAPTURE) {
        return;
    }
    if (state.screen == LauncherScreen::CONTROLS) {
        const int count = controlRowCount(state);
        if (count > 0) {
            state.controlsSelection = (state.controlsSelection + delta) % count;
            if (state.controlsSelection < 0) {
                state.controlsSelection += count;
            }
            state.dirty = true;
        }
    } else if (state.screen == LauncherScreen::FOLDER_PICKER) {
        selectFolderDelta(state, delta);
        state.focus = Focus::LIST;
    } else if (!state.visible.empty()) {
        selectDelta(state, delta);
        state.focus = Focus::LIST;
    }
}

bool launcherNeedsAnimation(const Launcher& state, const Layout& l) {
    if (state.screen != LauncherScreen::LIST || state.visible.empty() || state.focus != Focus::LIST) {
        return false;
    }
    if (state.selection < 0 || state.selection >= static_cast<int>(state.visible.size())) {
        return false;
    }
    const RomEntry& entry = state.entries[state.visible[state.selection]];
    return textWidthFont(entry.name.c_str(), gfx::FONT_8X16, l.listScale) > rowMaxTextWidth(l, entry);
}

void pollGamepad(Launcher& state, const Layout& l) {
    constexpr int STICK_THRESHOLD = 12000;
    struct Combined {
        uint32_t buttons = 0;
        int x = 0;
        int y = 0;
    } combined;
    device_for_each_of_type(&GAMEPAD_TYPE, &combined, [](Device* device, void* context) -> bool {
        auto* result = static_cast<Combined*>(context);
        GamepadState pad {};
        if (!device_is_ready(device) || gamepad_get_state(device, &pad) != ERROR_NONE) {
            return true;
        }
        result->buttons |= pad.buttons;
        const auto pressed = [&pad](GamepadButton button) { return gamepad_state_is_pressed(&pad, button); };
        int x = pressed(GAMEPAD_BUTTON_DPAD_RIGHT) ? 1 : (pressed(GAMEPAD_BUTTON_DPAD_LEFT) ? -1 : 0);
        if (x == 0) {
            const int axis = pad.axes[GAMEPAD_AXIS_LEFT_X];
            if (axis > STICK_THRESHOLD) x = 1;
            else if (axis < -STICK_THRESHOLD) x = -1;
        }
        int y = pressed(GAMEPAD_BUTTON_DPAD_DOWN) ? 1 : (pressed(GAMEPAD_BUTTON_DPAD_UP) ? -1 : 0);
        if (y == 0) {
            const int axis = pad.axes[GAMEPAD_AXIS_LEFT_Y];
            if (axis > STICK_THRESHOLD) y = 1;
            else if (axis < -STICK_THRESHOLD) y = -1;
        }
        if (std::abs(x) > std::abs(result->x)) result->x = x;
        if (std::abs(y) > std::abs(result->y)) result->y = y;
        return true;
    });

    if (state.screen == LauncherScreen::CAPTURE && state.captureKind == CaptureKind::PAD) {
        if (!state.capturePadArmed) {
            if (combined.buttons == 0) {
                state.capturePadArmed = true;
                state.dirty = true;
            }
            state.capturePrevButtons = combined.buttons;
            state.gamepadButtons = combined.buttons;
            state.gamepadDirMask = 0;
            return;
        }
        const uint32_t newly = combined.buttons & ~state.capturePrevButtons;
        state.capturePrevButtons = combined.buttons;
        state.gamepadButtons = combined.buttons;
        state.gamepadDirMask = 0;
        const uint32_t allowed = newly & ~(1u << GAMEPAD_BUTTON_GUIDE);
        for (unsigned button = 0; button < GAMEPAD_BUTTON_MAX; button++) {
            if ((allowed & (1U << button)) != 0) {
                bindCapturedGamepad(state, static_cast<uint8_t>(button));
                break;
            }
        }
        return;
    }
    if (state.screen == LauncherScreen::CAPTURE && state.captureKind == CaptureKind::KEY) {
        const uint32_t newly = combined.buttons & ~state.gamepadButtons;
        state.gamepadButtons = combined.buttons;
        state.capturePrevButtons = combined.buttons;
        state.gamepadDirMask = 0;
        if ((newly & ((1u << GAMEPAD_BUTTON_EAST) | (1u << GAMEPAD_BUTTON_BACK))) != 0) {
            finishCapture(state);
        }
        return;
    }

    const uint32_t pressed = combined.buttons & ~state.gamepadButtons;
    state.gamepadButtons = combined.buttons;
    const uint32_t now = get_millis();

    uint32_t dirMask = 0;
    if (combined.x < 0) dirMask |= 1u;
    else if (combined.x > 0) dirMask |= 2u;
    if (combined.y < 0) dirMask |= 4u;
    else if (combined.y > 0) dirMask |= 8u;

    int dx = 0;
    int dy = 0;
    if (combined.x != 0) {
        dx = combined.x;
    } else if (combined.y != 0) {
        dy = combined.y;
    }

    if (dirMask != 0) {
        if (dirMask != state.gamepadDirMask) {
            state.gamepadDirMask = dirMask;
            handleDirection(state, l, dx, dy);
            state.gamepadNextRepeatMs = now + 350;
        } else if (now >= state.gamepadNextRepeatMs) {
            handleDirection(state, l, dx, dy);
            state.gamepadNextRepeatMs = now + 120;
        }
    } else {
        state.gamepadDirMask = 0;
    }

    const auto wasPressed = [pressed](GamepadButton button) {
        return (pressed & (1UL << static_cast<unsigned>(button))) != 0;
    };
    if (wasPressed(GAMEPAD_BUTTON_SOUTH) || wasPressed(GAMEPAD_BUTTON_START)) {
        activateFocused(state, l);
    }
    if (state.screen == LauncherScreen::CAPTURE) {
        return;
    }
    if (wasPressed(GAMEPAD_BUTTON_EAST)) {
        if (state.screen == LauncherScreen::FOLDER_PICKER) {
            cancelFolderPicker(state);
        } else if (state.screen == LauncherScreen::CONTROLS) {
            closeControls(state);
        } else if (state.focus != Focus::LIST) {
            state.focus = Focus::LIST;
            state.dirty = true;
        }
    }
    if (wasPressed(GAMEPAD_BUTTON_BACK) || wasPressed(GAMEPAD_BUTTON_WEST)) {
        if (state.screen == LauncherScreen::FOLDER_PICKER) {
            cancelFolderPicker(state);
        } else if (state.screen == LauncherScreen::CONTROLS) {
            closeControls(state);
        } else {
            openFolderPicker(state);
        }
    }
    if (state.screen == LauncherScreen::LIST) {
        if (wasPressed(GAMEPAD_BUTTON_LEFT_SHOULDER)) {
            switchTab(state, -1);
        }
        if (wasPressed(GAMEPAD_BUTTON_RIGHT_SHOULDER)) {
            switchTab(state, 1);
        }
    }
}

void pollInput(Launcher& state, const Layout& l, AppEventSubscription& subscription) {
    AppEvent event {};
    while (app_event_poll(&subscription, &event) == ERROR_NONE) {
        if (event.type == APP_EVENT_CLOSE) {
            state.quit = true;
        }
    }

    // Collect keyboard events first: device enumeration holds the kernel device ledger lock, so
    // handlers must not poll devices (e.g. opening the controls screen checks for a keyboard)
    // until iteration has finished.
    KeyboardKeyData keyEvents[32] = {};
    int keyEventCount = 0;
    struct KeyInputContext {
        Launcher* state;
        const Layout* layout;
        KeyboardKeyData* events;
        int* eventCount;
    } keyContext { &state, &l, keyEvents, &keyEventCount };

    device_for_each_of_type(&KEYBOARD_TYPE, &keyContext, [](Device* device, void* raw) -> bool {
        auto* ctx = static_cast<KeyInputContext*>(raw);
        if (!device_is_ready(device)) {
            return true;
        }
        KeyboardKeyData data {};
        int guard = 0;
        while (keyboard_read_key(device, &data) == ERROR_NONE && guard++ < 32) {
            const bool continueReading = data.continue_reading;
            if (*ctx->eventCount < 32) {
                ctx->events[(*ctx->eventCount)++] = data;
            }
            if (!continueReading) {
                break;
            }
            data = {};
        }
        return true;
    });
    for (int i = 0; i < keyEventCount; i++) {
        KeyboardKeyData& data = keyEvents[i];
        if (state.screen == LauncherScreen::CAPTURE && state.captureKind == CaptureKind::KEY) {
            if (!data.pressed) {
                if (data.key == state.captureBlockKey) {
                    state.captureBlockKey = 0;
                }
            } else if (data.key != 0) {
                if (data.key == CODEPOINT_ESCAPE || data.key == 'q' || data.key == 'Q') {
                    finishCapture(state);
                } else if (data.key != state.captureBlockKey) {
                    bindCapturedKey(state, data.key);
                }
            }
        } else if (data.pressed) {
            handleKey(state, l, data.key);
        }
    }

    struct TrackballContext {
        Launcher* state;
        const Layout* layout;
    } context { &state, &l };
    device_for_each_of_type(&TRACKBALL_TYPE, &context, [](Device* device, void* raw) -> bool {
        auto* ctx = static_cast<TrackballContext*>(raw);
        Launcher* self = ctx->state;
        const Layout& layout = *ctx->layout;
        if (!device_is_ready(device)) {
            return true;
        }
        int32_t dx = 0;
        int32_t dy = 0;
        if (trackball_read_delta(device, &dx, &dy) == ERROR_NONE && (dx != 0 || dy != 0)) {
            int stepX = 0;
            int stepY = 0;
            if (std::abs(dx) > std::abs(dy)) {
                stepX = dx < 0 ? -1 : 1;
            } else {
                stepY = dy < 0 ? -1 : 1;
            }
            handleDirection(*self, layout, stepX, stepY);
        }
        bool pressed = false;
        if (trackball_get_button_pressed(device, &pressed) == ERROR_NONE) {
            if (pressed && !self->trackballPressed) {
                activateFocused(*self, layout);
            }
            self->trackballPressed = pressed;
        }
        return true;
    });

    pollGamepad(state, l);

    uint16_t xs[2] = {};
    uint16_t ys[2] = {};
    uint8_t count = 0;
    struct TouchPollContext {
        uint16_t* xs;
        uint16_t* ys;
        uint8_t* count;
    } touchContext { xs, ys, &count };
    device_for_each_of_type(&TOUCH_TYPE, &touchContext, [](Device* device, void* raw) -> bool {
        auto* ctx = static_cast<TouchPollContext*>(raw);
        if (!device_is_ready(device)) {
            return true;
        }
        touch_read_data(device, 0);
        uint16_t deviceXs[2] = {};
        uint16_t deviceYs[2] = {};
        uint16_t strengths[2] = {};
        uint8_t deviceCount = 0;
        if (!touch_get_touched_points(device, deviceXs, deviceYs, strengths, &deviceCount, 2)) {
            return true;
        }
        for (uint8_t i = 0; i < deviceCount && *ctx->count < 2; i++) {
            ctx->xs[*ctx->count] = deviceXs[i];
            ctx->ys[*ctx->count] = deviceYs[i];
            (*ctx->count)++;
        }
        return true;
    });
    const uint32_t now = get_millis();
    if (count > 0) {
        int x = 0;
        int y = 0;
        if (mapTouchToLogical(state, xs[0], ys[0], l, x, y)) {
            if (!state.touchDown) {
                state.touchDown = true;
                state.touchStartX = static_cast<uint16_t>(x);
                state.touchStartY = static_cast<uint16_t>(y);
                state.touchStartMs = now;
            }
            state.touchLastX = x;
            state.touchLastY = y;
        }
    } else if (state.touchDown) {
        state.touchDown = false;
        const int x = state.touchLastX;
        const int y = state.touchLastY;
        const int dx = x - static_cast<int>(state.touchStartX);
        const int dy = y - static_cast<int>(state.touchStartY);
        const int drift = dx * dx + dy * dy;
        if (drift <= 24 * 24 && now - state.touchStartMs < 1000) {
            handleTap(state, l, x, y);
        } else {
            handleSwipe(state, l, dx, dy);
        }
    }
}

bool launchEntry(const RomEntry& entry, std::string& error) {
    AppStartContext context {};
    error_t errorCode = app_start_context_from_id(entry.appId, &context);
    if (errorCode != ERROR_NONE) {
        error = "Core app not registered";
        LOG_E(TAG, "app_start_context_from_id(%s): %s", entry.appId, error_to_string(errorCode));
        return false;
    }
    const char* arguments[] = { entry.appId, entry.path.c_str(), rg_hal_get_rotation_argument(), nullptr };
    app_start_context_set_arguments(&context, arguments);
    AppInstanceId instance = 0;
    errorCode = app_start_with_context(&context, &instance);
    if (errorCode != ERROR_NONE) {
        error = "Could not start core";
        LOG_E(TAG, "app_start_with_context(%s): %s", entry.appId, error_to_string(errorCode));
        return false;
    }
    LOG_I(TAG, "Started %s for %s (instance %u)", entry.appId, entry.path.c_str(), (unsigned)instance);
    return true;
}

} // namespace

extern "C" int main(int argc, char* argv[]) {
    const AppInstanceId instanceId = app_scheduler_current_app_id();
    (void)instanceId;

    TaskEventGroup eventGroup {};
    task_event_group_construct(&eventGroup);
    AppEventSubscription subscription {};
    const bool subscribed = app_event_subscribe(&subscription, &eventGroup) == ERROR_NONE;

    rg_hal_detect_rotation(argc, argv);
    const bool lvglWasStarted = module_is_started(&lvgl_module);
    if (lvglWasStarted) {
        module_stop(&lvgl_module);
    }

    Launcher state;

    Device* display = nullptr;
    if (device_get_first_active_by_type(&DISPLAY_TYPE, &display) != ERROR_NONE) {
        LOG_E(TAG, "No display device found");
        if (lvglWasStarted) module_start(&lvgl_module);
        if (subscribed) app_event_unsubscribe(&subscription);
        task_event_group_destruct(&eventGroup);
        return 1;
    }

    auto target = std::make_unique<gfx::Target>(display);
    device_put(display);
    if (!target->valid()) {
        LOG_E(TAG, "Display can't be used for direct rendering");
        target.reset();
        if (lvglWasStarted) module_start(&lvgl_module);
        if (subscribed) app_event_unsubscribe(&subscription);
        task_event_group_destruct(&eventGroup);
        return 1;
    }

    const gfx::Info& info = target->info();
    const bool portrait = info.width < info.height;
    state.rotationTurns = rg_hal_get_view_rotation(info.width, info.height);
    const int viewWidth = portrait ? info.height : info.width;
    const int viewHeight = portrait ? info.width : info.height;
    gfx::Transform transform {};
    transform.width = viewWidth;
    transform.height = viewHeight;
    transform.rotation = state.rotationTurns * 90;
    transform.preserveAspect = false;
#ifdef ESP_PLATFORM
    transform.smooth = false;
#else
    transform.smooth = true;
#endif
    if (!target->set_transform(transform)) {
        LOG_E(TAG, "Display can't rotate to a %dx%d view", viewWidth, viewHeight);
        target.reset();
        if (lvglWasStarted) module_start(&lvgl_module);
        if (subscribed) app_event_unsubscribe(&subscription);
        task_event_group_destruct(&eventGroup);
        return 1;
    }
    state.frameRect = target->get_frame_rect();
    state.hasTouch = device_get_first_active_by_type(&TOUCH_TYPE, &state.touch) == ERROR_NONE;
    state.hasKeyboard = hasReadyKeyboard();

    LOG_I(TAG, "Launcher view %dx%d, rotation %d, touch %s", viewWidth, viewHeight, state.rotationTurns, state.touch != nullptr ? "yes" : "no");
    state.storageRoot = stripTrailingSlashes(storageRoot());
    state.defaultRomRoot = stripTrailingSlashes(state.storageRoot + "/retro-lab/roms");
    rg_settings_load(&state.settings);
    state.tab = std::clamp(static_cast<int>(state.settings.launcher_tab), 0, TAB_COUNT - 1);
    state.romRoot = resolveRomRoot(state.storageRoot, state.settings.rom_root);
    state.selectedPath = state.settings.launcher_rom;
    state.entries = scanRoms(state.romRoot);
    state.screen = LauncherScreen::LIST;
    state.focus = Focus::LIST;
    rebuildVisible(state);
    if (state.visible.empty()) {
        state.focus = Focus::HEADER;
        state.headerFocus = 0;
    }
    LOG_I(TAG, "ROM root %s, tab %s, %u ROM(s)", state.romRoot.c_str(), kTabNames[state.tab], (unsigned)state.entries.size());

    // Testing hook: <root>/retro-lab/autostart.txt holding an absolute ROM path bypasses the picker
    // and launches that ROM directly (used for on-device benchmarks and repeatable test runs).
    // The cores return here with --no-autostart, so quitting a game shows the picker.
    bool autostart = true;
    for (int i = 0; i < argc; i++) {
        if (std::strcmp(argv[i], "--no-autostart") == 0) {
            autostart = false;
        }
    }
    const std::string autostartPath = autostart ? readAutostartPath() : std::string();
    if (!autostartPath.empty()) {
        bool found = false;
        for (size_t i = 0; i < state.entries.size(); i++) {
            if (state.entries[i].path == autostartPath) {
                state.tab = state.entries[i].tab;
                state.selectedPath = autostartPath;
                rebuildVisible(state);
                state.play = true;
                found = true;
                LOG_I(TAG, "Autostart: %s", autostartPath.c_str());
                break;
            }
        }
        if (!found) {
            LOG_W(TAG, "Autostart path not found in the ROM list: %s", autostartPath.c_str());
        }
    }

    bool launched = false;
    uint32_t lastDrawMs = 0;
    while (!state.quit && !state.play) {
        const Layout inputLayout = computeLayout(viewWidth, viewHeight, state.visibleTabs,
                                                 state.screen != LauncherScreen::LIST);
        pollInput(state, inputLayout, subscription);
        if (state.play && !state.visible.empty()) {
            break;
        }
        // Input can switch screens or change visible tabs; render with the updated layout so
        // cancelling/applying the folder picker never draws with its tab-less layout on the list.
        const Layout layout = computeLayout(viewWidth, viewHeight, state.visibleTabs,
                                            state.screen != LauncherScreen::LIST);
        const uint32_t now = get_millis();
        const bool animate = launcherNeedsAnimation(state, layout);
        if ((state.dirty || (animate && now - lastDrawMs >= 60)) && !state.play && !state.quit) {
            target->render([&](gfx::Surface& surface) {
                switch (state.screen) {
                    case LauncherScreen::FOLDER_PICKER:
                        drawFolderPicker(surface, state, layout);
                        break;
                    case LauncherScreen::CONTROLS:
                        drawControls(surface, state, layout);
                        break;
                    case LauncherScreen::CAPTURE:
                        drawCapture(surface, state, layout);
                        break;
                    case LauncherScreen::LIST:
                    default:
                        drawLauncher(surface, state, layout, now);
                        break;
                }
            }, gfx::Prepare::Overwrite);
            state.dirty = false;
            lastDrawMs = now;
        }
        vTaskDelay(pdMS_TO_TICKS(16));
    }

    if (state.quit) {
        saveLauncherState(state);
    }

    if (state.play) {
        if (state.visible.empty()) {
            state.play = false;
            state.dirty = true;
        } else {
            const RomEntry selected = state.entries[state.visible[state.selection]];
            saveLauncherState(state);
            target.reset(); // release the display before the core app creates its own target
            if (state.touch != nullptr) {
                device_put(state.touch);
                state.touch = nullptr;
            }
            if (subscribed) {
                app_event_unsubscribe(&subscription);
            }
            task_event_group_destruct(&eventGroup);

            const bool ok = launchEntry(selected, state.error);
            if (ok) {
                launched = true;
                // The core app owns the display now and restarts LVGL when it exits, or hands
                // back to this launcher on menu Quit. Do not restart LVGL here.
                return 0;
            }
            // Failed to start: fall back to the system UI (error is already in the log).
            if (!module_is_started(&lvgl_module)) {
                module_start(&lvgl_module);
            }
            return 1;
        }
    }

    target.reset();
    if (state.touch != nullptr) {
        device_put(state.touch);
        state.touch = nullptr;
    }
    if (subscribed) {
        app_event_unsubscribe(&subscription);
    }
    task_event_group_destruct(&eventGroup);

    if (!launched && !module_is_started(&lvgl_module)) {
        module_start(&lvgl_module);
    }
    return 0;
}
