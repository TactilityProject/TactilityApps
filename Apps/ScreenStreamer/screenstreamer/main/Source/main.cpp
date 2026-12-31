// SPDX-License-Identifier: GPL-3.0-only
#include <screenstreamer.h>

#include <app/event.h>
#include <app/paths.h>
#include <app/scheduler.h>

#include <lvgl/fonts.h>
#include <lvgl/grid_navigation.h>
#include <lvgl/icons/shared.h>
#include <lvgl/lvgl.h>
#include <lvgl/module.h>
#include <lvgl/theme.h>
#include <lvgl/widgets/card.h>
#include <lvgl/widgets/qr.h>
#include <lvgl/widgets/statusline.h>
#include <lvgl/widgets/toolbar.h>
#include <lvgl_window_manager/window_manager.h>

#include <tactility/check.h>
#include <tactility/concurrent/task_event_group.h>
#include <tactility/device.h>
#include <tactility/drivers/keyboard.h>
#include <tactility/freertos/freertos.h>
#include <tactility/log.h>
#include <tactility/module.h>
#include <tactility/preferences.h>

#include <atomic>
#include <cstdint>
#include <type_traits>

namespace {

constexpr auto* TAG = "ScreenStreamerApp";
constexpr const char* kAppId = "tactility.screenstreamer";
constexpr const char* kSettingsFile = "settings.properties";
constexpr const char* kPcGuideUrl =
    "https://github.com/Shadowtrance/Tactility-Screen-Streamer/blob/main/docs/pc-app.md";
constexpr const char* kMonitorGuideUrl =
    "https://github.com/Shadowtrance/Tactility-Screen-Streamer/blob/main/docs/usb-monitor.md";

struct ModuleApi {
    decltype(&screenstreamer_start) start = nullptr;
    decltype(&screenstreamer_start_with_options) startWithOptions = nullptr;
    decltype(&screenstreamer_stop) stop = nullptr;
    decltype(&screenstreamer_get_status) getStatus = nullptr;
    Module* module = nullptr;
};

bool acquireModule(ModuleApi& api) {
    Module* module = nullptr;
    auto resolve = [&module](const char* name, auto& function) {
        uintptr_t address = 0;
        Module* owner = nullptr;
        if (!module_resolve_symbol_global_get(name, &address, &owner)) return false;
        function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(address);
        if (module == nullptr) module = owner;
        else module_put(owner);
        return true;
    };
    const bool found = resolve("screenstreamer_start", api.start)
        && resolve("screenstreamer_start_with_options", api.startWithOptions)
        && resolve("screenstreamer_stop", api.stop)
        && resolve("screenstreamer_get_status", api.getStatus);
    if (!found) {
        if (module != nullptr) module_put(module);
        return false;
    }
    api.module = module;
    return true;
}

void releaseModule(ModuleApi& api) {
    if (api.module != nullptr) {
        module_put(api.module);
        api.module = nullptr;
    }
}

enum class View : int {
    Home = 0,
    PcApp = 1,
    UsbMonitor = 2,
};

enum OptionKind : intptr_t {
    OptionAudio = 0,
    OptionTouch = 1,
    OptionKeyboard = 2,
};

struct Settings {
    uint32_t pcOptions = SCREENSTREAMER_OPTION_ALL;
    int32_t monitorAdapter = 0; // 0 = DisplayLink, 1 = GUD
};

struct AppContext {
    WindowId window = 0;
    AppInstanceId appInstanceId = 0;
    TaskEventGroup* eventGroup = nullptr;
    uint32_t requestBit = 0;

    std::atomic<int> pendingView{-1};
    std::atomic<int> pendingStart{-1};
    std::atomic<int> pendingAudio{-1};
    std::atomic<int> pendingTouch{-1};
    std::atomic<int> pendingKeyboard{-1};
    std::atomic<int> pendingAdapter{-1};
    std::atomic<int> selectedMode{-1};

    Settings settings;
    uint32_t selectedOptions = SCREENSTREAMER_OPTION_ALL;
    View view = View::Home;

    // Widgets of the current window build (only valid while the window is granted).
    lv_obj_t* root = nullptr;
    lv_obj_t* homeCards = nullptr;
    lv_obj_t* heroCard = nullptr;
    lv_obj_t* monitorCard = nullptr;
    lv_obj_t* body = nullptr;
    lv_obj_t* setupPane = nullptr;
    lv_obj_t* stepsCard = nullptr;
    lv_obj_t* stepsSpacer = nullptr;
    lv_obj_t* rightPane = nullptr;
    lv_obj_t* rightSpacer = nullptr;
    lv_obj_t* qrCode = nullptr;
};

bool getSettingsPath(char* buffer, size_t size) {
    return app_paths_get_user_data_path(kAppId, kSettingsFile, buffer, size) == ERROR_NONE;
}

void loadSettings(Settings& settings) {
    settings = {};
    char path[256];
    if (!getSettingsPath(path, sizeof(path))) return;
    Preferences* prefs = preferences_open(path);
    if (prefs == nullptr) return;
    int32_t value = 0;
    if (preferences_opt_int32(prefs, "pcOptions", &value)) {
        settings.pcOptions = static_cast<uint32_t>(value) & SCREENSTREAMER_OPTION_ALL;
    }
    if (preferences_opt_int32(prefs, "monitorAdapter", &value)) {
        settings.monitorAdapter = value == 1 ? 1 : 0;
    }
    preferences_close(prefs);
}

void saveSettings(const Settings& settings) {
    char path[256];
    if (!getSettingsPath(path, sizeof(path))) return;
    Preferences* prefs = preferences_open(path);
    if (prefs == nullptr) return;
    preferences_put_int32(prefs, "pcOptions", static_cast<int32_t>(settings.pcOptions));
    preferences_put_int32(prefs, "monitorAdapter", settings.monitorAdapter);
    preferences_close(prefs);
}

bool keyboardConnected() {
    return device_has_active_by_type(&KEYBOARD_TYPE);
}

bool isLandscape() {
    return lv_display_get_horizontal_resolution(nullptr) > lv_display_get_vertical_resolution(nullptr);
}

void requestUpdate(AppContext* ctx) {
    task_event_group_signal(ctx->eventGroup, ctx->requestBit);
}

// ── Layout helpers ──────────────────────────────────────────────────────────

int dp(int value) {
    return static_cast<int>(LV_DPX(value));
}

lv_obj_t* createBox(lv_obj_t* parent) {
    auto* box = lv_obj_create(parent);
    lv_obj_set_style_border_width(box, 0, LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, LV_STATE_DEFAULT);
    lv_obj_set_style_pad_all(box, 0, LV_STATE_DEFAULT);
    lv_obj_set_scrollable(box, false);
    return box;
}

void createSeparator(lv_obj_t* parent) {
    auto* line = lv_obj_create(parent);
    lv_obj_remove_style_all(line);
    lv_obj_set_size(line, LV_PCT(100), 1);
    lv_obj_set_style_bg_color(line, lv_obj_get_style_text_color(parent, LV_PART_MAIN), LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(line, LV_OPA_20, LV_STATE_DEFAULT);
    lv_obj_set_clickable(line, false);
    lv_obj_set_scrollable(line, false);
}

lv_obj_t* createSectionTitle(lv_obj_t* parent, const char* text) {
    auto* label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, lvgl_get_text_font(FONT_SIZE_SMALL), LV_STATE_DEFAULT);
    lv_obj_set_style_text_opa(label, LV_OPA_70, LV_STATE_DEFAULT);
    lv_obj_set_style_pad_left(label, dp(4), LV_STATE_DEFAULT);
    return label;
}

lv_obj_t* createSectionCard(lv_obj_t* parent) {
    auto* card = lvgl_card_create(parent);
    lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(card, false);
    return card;
}

// ── Home screen ─────────────────────────────────────────────────────────────

void layoutHome(AppContext* ctx) {
    if (ctx->homeCards == nullptr || ctx->heroCard == nullptr || ctx->monitorCard == nullptr) return;
    const bool landscape = isLandscape();
    if (landscape) {
        lv_obj_set_flex_flow(ctx->homeCards, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(ctx->homeCards, dp(12), LV_STATE_DEFAULT);
        lv_obj_set_style_pad_row(ctx->homeCards, 0, LV_STATE_DEFAULT);
        lv_obj_set_size(ctx->heroCard, 0, LV_PCT(100));
        lv_obj_set_flex_grow(ctx->heroCard, 2);
        lv_obj_set_size(ctx->monitorCard, 0, LV_PCT(100));
        lv_obj_set_flex_grow(ctx->monitorCard, 1);
    } else {
        lv_obj_set_flex_flow(ctx->homeCards, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_column(ctx->homeCards, 0, LV_STATE_DEFAULT);
        lv_obj_set_style_pad_row(ctx->homeCards, dp(12), LV_STATE_DEFAULT);
        lv_obj_set_size(ctx->heroCard, LV_PCT(100), 0);
        lv_obj_set_flex_grow(ctx->heroCard, 2);
        lv_obj_set_size(ctx->monitorCard, LV_PCT(100), 0);
        lv_obj_set_flex_grow(ctx->monitorCard, 1);
    }
}

lv_obj_t* createHomeCard(lv_obj_t* parent, bool hero, const char* icon, const char* title,
                         const char* subtitle, lv_event_cb_t callback, AppContext* ctx) {
    lv_obj_t* card = hero ? lv_button_create(parent) : lvgl_card_create(parent);
    lv_obj_set_style_margin_all(card, 0, LV_STATE_DEFAULT);
    lv_obj_set_style_pad_all(card, dp(16), LV_STATE_DEFAULT);
    lv_obj_set_style_pad_row(card, dp(3), LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(card, false);
    lv_obj_set_clickable(card, true);
    if (!hero) lv_obj_set_click_focusable(card, true);
    lv_obj_add_event_cb(card, callback, LV_EVENT_CLICKED, ctx);

    auto* icon_label = lv_label_create(card);
    lv_obj_set_style_text_font(icon_label, lvgl_get_shared_icon_large_font(), LV_STATE_DEFAULT);
    lv_label_set_text(icon_label, icon);

    auto* spacer = lv_obj_create(card);
    lv_obj_remove_style_all(spacer);
    lv_obj_set_width(spacer, LV_PCT(100));
    lv_obj_set_flex_grow(spacer, 1);
    lv_obj_set_clickable(spacer, false);
    lv_obj_set_scrollable(spacer, false);

    auto* title_label = lv_label_create(card);
    lv_label_set_text(title_label, title);
    lv_obj_set_style_text_font(title_label, lvgl_get_text_font(FONT_SIZE_LARGE), LV_STATE_DEFAULT);

    auto* subtitle_label = lv_label_create(card);
    lv_label_set_text(subtitle_label, subtitle);
    lv_obj_set_width(subtitle_label, LV_PCT(100));
    lv_label_set_long_mode(subtitle_label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_font(subtitle_label,
                               lvgl_get_text_font(hero ? FONT_SIZE_DEFAULT : FONT_SIZE_SMALL),
                               LV_STATE_DEFAULT);
    lv_obj_set_style_text_opa(subtitle_label, LV_OPA_80, LV_STATE_DEFAULT);
    return card;
}

void onOpenPcApp(lv_event_t* event) {
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    auto* ctx = static_cast<AppContext*>(lv_event_get_user_data(event));
    ctx->pendingView.store(static_cast<int>(View::PcApp));
    requestUpdate(ctx);
}

void onOpenUsbMonitor(lv_event_t* event) {
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    auto* ctx = static_cast<AppContext*>(lv_event_get_user_data(event));
    ctx->pendingView.store(static_cast<int>(View::UsbMonitor));
    requestUpdate(ctx);
}

void buildHome(lv_obj_t* root, AppContext* ctx) {
    window_manager_toolbar_create(root, ctx->appInstanceId, "Screen Streamer");

    auto* content = createBox(root);
    lv_obj_set_width(content, LV_PCT(100));
    lv_obj_set_flex_grow(content, 1);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(content, dp(12), LV_STATE_DEFAULT);
    lv_obj_set_style_pad_row(content, dp(10), LV_STATE_DEFAULT);

    auto* hint = lv_label_create(content);
    lv_obj_set_width(hint, LV_PCT(100));
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_label_set_text(hint, "Stream your PC screen or use Tab5 as a USB display.");
    lv_obj_set_style_text_font(hint, lvgl_get_text_font(FONT_SIZE_SMALL), LV_STATE_DEFAULT);
    lv_obj_set_style_text_opa(hint, LV_OPA_70, LV_STATE_DEFAULT);

    auto* cards = createBox(content);
    lv_obj_set_width(cards, LV_PCT(100));
    lv_obj_set_flex_grow(cards, 1);
    lv_obj_set_flex_flow(cards, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(cards, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    ctx->homeCards = cards;
    ctx->heroCard = createHomeCard(
        cards, true, LVGL_ICON_SHARED_DISPLAY_SETTINGS, "PC App Streaming",
        "Stream your screen from your computer with the Tactility Screen Streamer app",
        onOpenPcApp, ctx);
    ctx->monitorCard = createHomeCard(
        cards, false, LVGL_ICON_SHARED_USB, "USB Monitor",
        "Emulates a standard USB display adapter. Choose DisplayLink (Windows/Linux) or GUD (Linux).",
        onOpenUsbMonitor, ctx);
    lvgl_grid_navigation_add(cards);
    layoutHome(ctx);
}

// ── Setup screens (PC App / USB Monitor) ───────────────────────────────────

void onBackClicked(lv_event_t* event) {
    (void)event;
    auto* ctx = static_cast<AppContext*>(lv_event_get_user_data(event));
    ctx->pendingView.store(static_cast<int>(View::Home));
    requestUpdate(ctx);
}

void onStartPcApp(lv_event_t* event) {
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    auto* ctx = static_cast<AppContext*>(lv_event_get_user_data(event));
    ctx->pendingStart.store(0);
    requestUpdate(ctx);
}

void onStartMonitor(lv_event_t* event) {
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    auto* ctx = static_cast<AppContext*>(lv_event_get_user_data(event));
    ctx->pendingStart.store(1);
    requestUpdate(ctx);
}

void onOptionSwitch(lv_event_t* event) {
    auto* ctx = static_cast<AppContext*>(lv_event_get_user_data(event));
    auto* sw = static_cast<lv_obj_t*>(lv_event_get_target(event));
    const auto kind = static_cast<OptionKind>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(sw)));
    const int value = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    switch (kind) {
        case OptionAudio:
            ctx->pendingAudio.store(value);
            break;
        case OptionTouch:
            ctx->pendingTouch.store(value);
            break;
        case OptionKeyboard:
            ctx->pendingKeyboard.store(value);
            break;
    }
    requestUpdate(ctx);
}

void onAdapterChanged(lv_event_t* event) {
    auto* ctx = static_cast<AppContext*>(lv_event_get_user_data(event));
    auto* dropdown = static_cast<lv_obj_t*>(lv_event_get_target(event));
    ctx->pendingAdapter.store(static_cast<int>(lv_dropdown_get_selected(dropdown)));
    requestUpdate(ctx);
}

void createStep(lv_obj_t* parent, int number, const char* text) {
    auto* row = createBox(parent);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(row, dp(6), LV_STATE_DEFAULT);

    auto* badge = createBox(row);
    lv_obj_set_size(badge, dp(13), dp(13));
    lv_obj_set_flex_flow(badge, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(badge, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_radius(badge, LV_RADIUS_CIRCLE, LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, LV_STATE_DEFAULT);
    LvglThemeSettings theme;
    lvgl_theme_get_settings(&theme);
    lv_obj_set_style_bg_color(badge, theme.color_primary, LV_STATE_DEFAULT);
    auto* badge_label = lv_label_create(badge);
    lv_label_set_text_fmt(badge_label, "%d", number);
    lv_obj_set_style_text_color(badge_label, lv_color_white(), LV_STATE_DEFAULT);
    lv_obj_set_style_text_font(badge_label, lvgl_get_text_font(FONT_SIZE_SMALL), LV_STATE_DEFAULT);

    auto* label = lv_label_create(row);
    lv_label_set_text(label, text);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(label, 0);
    lv_obj_set_flex_grow(label, 1);
    lv_obj_set_style_text_font(label, lvgl_get_text_font(FONT_SIZE_DEFAULT), LV_STATE_DEFAULT);
}

void createStepsCard(lv_obj_t* parent, AppContext* ctx, const char* const* steps, size_t step_count,
                     const char* guide_url) {
    auto* card = createSectionCard(parent);
    lv_obj_set_style_pad_row(card, dp(4), LV_STATE_DEFAULT);
    for (size_t i = 0; i < step_count; i++) {
        createStep(card, static_cast<int>(i + 1), steps[i]);
    }
    auto* spacer = createBox(card);
    lv_obj_set_width(spacer, LV_PCT(100));
    lv_obj_set_height(spacer, 0);
    ctx->stepsCard = card;
    ctx->stepsSpacer = spacer;
    createSeparator(card);

    auto* guide = createBox(card);
    lv_obj_set_size(guide, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(guide, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(guide, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(guide, dp(6), LV_STATE_DEFAULT);

    auto* text = createBox(guide);
    lv_obj_set_width(text, 0);
    lv_obj_set_flex_grow(text, 1);
    lv_obj_set_flex_flow(text, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(text, dp(2), LV_STATE_DEFAULT);

    auto* guide_title = lv_label_create(text);
    lv_label_set_text(guide_title, "Setup guide");
    lv_obj_set_style_text_font(guide_title, lvgl_get_text_font(FONT_SIZE_DEFAULT), LV_STATE_DEFAULT);

    auto* guide_url_label = lv_label_create(text);
    lv_obj_set_width(guide_url_label, LV_PCT(100));
    lv_label_set_long_mode(guide_url_label, LV_LABEL_LONG_MODE_WRAP);
    lv_label_set_text(guide_url_label, guide_url);
    lv_obj_set_style_text_font(guide_url_label, lvgl_get_text_font(FONT_SIZE_SMALL), LV_STATE_DEFAULT);
    lv_obj_set_style_text_opa(guide_url_label, LV_OPA_70, LV_STATE_DEFAULT);

    auto* qr = lvgl_qr_create(guide);
    lvgl_qr_set_colors(qr, lv_color_black(), lv_color_white());
    if (lvgl_qr_set_data(qr, guide_url) != ERROR_NONE) {
        lv_obj_set_hidden(qr, true);
    } else {
        ctx->qrCode = qr;
    }
}

void createSwitchRow(lv_obj_t* parent, const char* text, bool checked, OptionKind kind,
                     AppContext* ctx) {
    auto* row = createBox(parent);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, dp(4), LV_STATE_DEFAULT);

    auto* label = lv_label_create(row);
    lv_label_set_text(label, text);
    lv_obj_set_flex_grow(label, 1);
    lv_obj_set_style_text_font(label, lvgl_get_text_font(FONT_SIZE_DEFAULT), LV_STATE_DEFAULT);

    auto* sw = lv_switch_create(row);
    if (checked) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_set_user_data(sw, reinterpret_cast<void*>(static_cast<intptr_t>(kind)));
    lv_obj_add_event_cb(sw, onOptionSwitch, LV_EVENT_VALUE_CHANGED, ctx);
    lvgl_grid_navigation_add(row);
}

void createDescription(lv_obj_t* parent, const char* text) {
    auto* label = lv_label_create(parent);
    lv_obj_set_width(label, LV_PCT(100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, lvgl_get_text_font(FONT_SIZE_SMALL), LV_STATE_DEFAULT);
    lv_obj_set_style_text_opa(label, LV_OPA_70, LV_STATE_DEFAULT);
}

void layoutSetup(AppContext* ctx) {
    if (ctx->body == nullptr || ctx->setupPane == nullptr || ctx->rightPane == nullptr) return;
    const bool landscape = isLandscape();
    if (ctx->qrCode != nullptr) {
        const int qr_size = dp(landscape ? 65 : 105);
        lv_obj_set_size(ctx->qrCode, qr_size, qr_size);
    }
    if (landscape) {
        lv_obj_set_flex_flow(ctx->body, LV_FLEX_FLOW_ROW);
        lv_obj_set_scrollable(ctx->body, false);
        lv_obj_set_style_pad_column(ctx->body, dp(8), LV_STATE_DEFAULT);
        lv_obj_set_style_pad_row(ctx->body, 0, LV_STATE_DEFAULT);
        lv_obj_set_size(ctx->setupPane, 0, LV_PCT(100));
        lv_obj_set_flex_grow(ctx->setupPane, 3);
        lv_obj_set_scrollable(ctx->setupPane, false);
        if (ctx->stepsCard != nullptr) {
            lv_obj_set_size(ctx->stepsCard, LV_PCT(100), 0);
            lv_obj_set_flex_grow(ctx->stepsCard, 1);
        }
        if (ctx->stepsSpacer != nullptr) {
            lv_obj_set_hidden(ctx->stepsSpacer, false);
            lv_obj_set_flex_grow(ctx->stepsSpacer, 1);
        }
        lv_obj_set_size(ctx->rightPane, 0, LV_PCT(100));
        lv_obj_set_flex_grow(ctx->rightPane, 2);
        lv_obj_set_scrollable(ctx->rightPane, false);
        if (ctx->rightSpacer != nullptr) {
            lv_obj_set_hidden(ctx->rightSpacer, false);
            lv_obj_set_flex_grow(ctx->rightSpacer, 1);
        }
    } else {
        lv_obj_set_flex_flow(ctx->body, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_scrollable(ctx->body, true);
        lv_obj_set_scroll_dir(ctx->body, LV_DIR_VER);
        lv_obj_set_style_pad_column(ctx->body, 0, LV_STATE_DEFAULT);
        lv_obj_set_style_pad_row(ctx->body, dp(8), LV_STATE_DEFAULT);
        lv_obj_set_size(ctx->setupPane, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(ctx->setupPane, 0);
        lv_obj_set_scrollable(ctx->setupPane, false);
        if (ctx->stepsCard != nullptr) {
            lv_obj_set_size(ctx->stepsCard, LV_PCT(100), LV_SIZE_CONTENT);
            lv_obj_set_flex_grow(ctx->stepsCard, 0);
        }
        if (ctx->stepsSpacer != nullptr) lv_obj_set_hidden(ctx->stepsSpacer, true);
        lv_obj_set_size(ctx->rightPane, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(ctx->rightPane, 0);
        lv_obj_set_scrollable(ctx->rightPane, false);
        if (ctx->rightSpacer != nullptr) lv_obj_set_hidden(ctx->rightSpacer, true);
    }
}

void onRootSizeChanged(lv_event_t* event) {
    auto* ctx = static_cast<AppContext*>(lv_event_get_user_data(event));
    if (ctx->view == View::Home) layoutHome(ctx);
    else layoutSetup(ctx);
}

void createSetupScaffold(lv_obj_t* root, AppContext* ctx, const char* title) {
    auto* toolbar = window_manager_toolbar_create(root, ctx->appInstanceId, title);
    lvgl_toolbar_set_nav_action(toolbar, LV_SYMBOL_LEFT, onBackClicked, ctx);

    auto* body = createBox(root);
    lv_obj_set_width(body, LV_PCT(100));
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_style_pad_all(body, dp(12), LV_STATE_DEFAULT);
    ctx->body = body;

    auto* setup_pane = createBox(body);
    lv_obj_set_flex_flow(setup_pane, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(setup_pane, dp(4), LV_STATE_DEFAULT);
    ctx->setupPane = setup_pane;

    auto* right_pane = createBox(body);
    lv_obj_set_flex_flow(right_pane, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(right_pane, dp(4), LV_STATE_DEFAULT);
    ctx->rightPane = right_pane;
}

void createStartButton(lv_obj_t* parent, const char* text, lv_event_cb_t callback, AppContext* ctx) {
    auto* spacer = createBox(parent);
    lv_obj_set_width(spacer, LV_PCT(100));
    lv_obj_set_height(spacer, 0);
    ctx->rightSpacer = spacer;
    auto* start = lv_button_create(parent);
    lv_obj_set_style_margin_all(start, 0, LV_STATE_DEFAULT);
    lv_obj_set_style_margin_top(start, dp(6), LV_STATE_DEFAULT);
    lv_obj_set_width(start, LV_PCT(100));
    lv_obj_add_event_cb(start, callback, LV_EVENT_CLICKED, ctx);
    auto* start_label = lv_label_create(start);
    lv_label_set_text(start_label, text);
    lv_obj_center(start_label);
}

void buildPcApp(lv_obj_t* root, AppContext* ctx) {
    createSetupScaffold(root, ctx, "PC App Streaming");

    createSectionTitle(ctx->setupPane, "Setup");
    static const char* const steps[] = {
        "Install Tactility Screen Streamer on your computer (Windows or Linux).",
        "Connect Tab5 to your computer with a USB-A to USB-A cable.",
        "Tap Start, then open Tactility Screen Streamer and connect.",
    };
    createStepsCard(ctx->setupPane, ctx, steps, sizeof(steps) / sizeof(steps[0]), kPcGuideUrl);

    createSectionTitle(ctx->rightPane, "Options");
    auto* card = createSectionCard(ctx->rightPane);
    createSwitchRow(card, "USB Audio", (ctx->settings.pcOptions & SCREENSTREAMER_OPTION_USB_AUDIO) != 0,
                    OptionAudio, ctx);
    createSeparator(card);
    createSwitchRow(card, "Touch Input", (ctx->settings.pcOptions & SCREENSTREAMER_OPTION_TOUCH_INPUT) != 0,
                    OptionTouch, ctx);
    createSeparator(card);
    const bool keyboard_option =
        (ctx->settings.pcOptions & SCREENSTREAMER_OPTION_KEYBOARD_INPUT) != 0;
    createSwitchRow(card, "Keyboard Input", keyboard_option, OptionKeyboard, ctx);
    createDescription(card, "Use the Tab5 Keyboard on the PC.");
    auto* warning = lvgl_statusline_create(card);
    lvgl_statusline_set_level(warning, LVGL_STATUSLINE_LEVEL_WARNING);
    lvgl_statusline_set_text(warning, "Tab5 Keyboard is not connected.");
    lv_obj_set_hidden(warning, !keyboard_option || keyboardConnected());
    createStartButton(ctx->rightPane, "Start", onStartPcApp, ctx);

    layoutSetup(ctx);
}

void buildUsbMonitor(lv_obj_t* root, AppContext* ctx) {
    createSetupScaffold(root, ctx, "USB Monitor");

    createSectionTitle(ctx->setupPane, "Setup");
    static const char* const steps[] = {
        "Choose the adapter for your computer in Options.",
        "Connect Tab5 to your computer with a USB-A to USB-A cable.",
        "Tap Start. Tab5 appears on your computer as a display. No app or driver to install.",
    };
    createStepsCard(ctx->setupPane, ctx, steps, sizeof(steps) / sizeof(steps[0]), kMonitorGuideUrl);

    createSectionTitle(ctx->rightPane, "Options");
    auto* card = createSectionCard(ctx->rightPane);
    auto* row = createBox(card);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, dp(4), LV_STATE_DEFAULT);
    auto* label = lv_label_create(row);
    lv_label_set_text(label, "Adapter");
    lv_obj_set_flex_grow(label, 1);
    auto* dropdown = lv_dropdown_create(row);
    lv_dropdown_set_options(dropdown, "DisplayLink\nGeneric USB Display");
    lv_dropdown_set_selected(dropdown, static_cast<uint32_t>(ctx->settings.monitorAdapter));
    lv_obj_set_width(dropdown, dp(150));
    lv_obj_add_event_cb(dropdown, onAdapterChanged, LV_EVENT_VALUE_CHANGED, ctx);
    lvgl_grid_navigation_add(row);

    createDescription(card,
        ctx->settings.monitorAdapter == 1
            ? "Linux only. Uses the gud driver built into Linux."
            : "Windows and Linux. The driver installs automatically.");
    createStartButton(ctx->rightPane, "Start", onStartMonitor, ctx);

    layoutSetup(ctx);
}

void buildView(lv_obj_t* root, AppContext* ctx) {
    ctx->root = root;
    ctx->homeCards = nullptr;
    ctx->heroCard = nullptr;
    ctx->monitorCard = nullptr;
    ctx->body = nullptr;
    ctx->setupPane = nullptr;
    ctx->stepsCard = nullptr;
    ctx->stepsSpacer = nullptr;
    ctx->rightPane = nullptr;
    ctx->rightSpacer = nullptr;
    ctx->qrCode = nullptr;

    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(root, 0, LV_STATE_DEFAULT);
    lv_obj_set_style_pad_row(root, 0, LV_STATE_DEFAULT);

    switch (ctx->view) {
        case View::Home:
            buildHome(root, ctx);
            break;
        case View::PcApp:
            buildPcApp(root, ctx);
            break;
        case View::UsbMonitor:
            buildUsbMonitor(root, ctx);
            break;
    }
    lv_obj_add_event_cb(root, onRootSizeChanged, LV_EVENT_SIZE_CHANGED, ctx);
}

} // namespace

extern "C" int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    ModuleApi api {};
    if (!acquireModule(api)) {
        LOG_E(TAG, "Screen Streamer module is not available");
        return 0;
    }

    const bool lvglWasStarted = module_is_started(&lvgl_module);

    TaskEventGroup eventGroup {};
    task_event_group_construct(&eventGroup);
    AppEventSubscription subscription {};
    const bool subscribed = app_event_subscribe(&subscription, &eventGroup) == ERROR_NONE;

    AppContext app {};
    app.eventGroup = &eventGroup;
    app.appInstanceId = app_scheduler_current_app_id();
    loadSettings(app.settings);
    check(task_event_group_claim_bit(&eventGroup, &app.requestBit) == ERROR_NONE);
    if (window_manager_open(app.appInstanceId, &eventGroup, &app.window, nullptr) != ERROR_NONE) {
        LOG_E(TAG, "could not open the window");
        task_event_group_release_bit(&eventGroup, app.requestBit);
        releaseModule(api);
        if (subscribed) app_event_unsubscribe(&subscription);
        task_event_group_destruct(&eventGroup);
        return 0;
    }

    bool shouldClose = false;
    bool needRebuild = true;
    bool lastKeyboard = keyboardConnected();

    while (!shouldClose && app.selectedMode.load() < 0) {
        // Apply requests queued by LVGL callbacks before rebuilding.
        bool settingsChanged = false;
        const int view = app.pendingView.exchange(-1);
        if (view >= 0) {
            app.view = static_cast<View>(view);
            needRebuild = true;
        }
        const int audio = app.pendingAudio.exchange(-1);
        if (audio >= 0) {
            const uint32_t bit = SCREENSTREAMER_OPTION_USB_AUDIO;
            const uint32_t next = audio ? (app.settings.pcOptions | bit)
                                        : (app.settings.pcOptions & ~bit);
            if (next != app.settings.pcOptions) {
                app.settings.pcOptions = next;
                settingsChanged = true;
            }
            needRebuild = true;
        }
        const int touch = app.pendingTouch.exchange(-1);
        if (touch >= 0) {
            const uint32_t bit = SCREENSTREAMER_OPTION_TOUCH_INPUT;
            const uint32_t next = touch ? (app.settings.pcOptions | bit)
                                        : (app.settings.pcOptions & ~bit);
            if (next != app.settings.pcOptions) {
                app.settings.pcOptions = next;
                settingsChanged = true;
            }
            needRebuild = true;
        }
        const int keyboard = app.pendingKeyboard.exchange(-1);
        if (keyboard >= 0) {
            const uint32_t bit = SCREENSTREAMER_OPTION_KEYBOARD_INPUT;
            const uint32_t next = keyboard ? (app.settings.pcOptions | bit)
                                           : (app.settings.pcOptions & ~bit);
            if (next != app.settings.pcOptions) {
                app.settings.pcOptions = next;
                settingsChanged = true;
            }
            needRebuild = true;
        }
        const int adapter = app.pendingAdapter.exchange(-1);
        if (adapter >= 0) {
            const int32_t next = adapter == 1 ? 1 : 0;
            if (next != app.settings.monitorAdapter) {
                app.settings.monitorAdapter = next;
                settingsChanged = true;
            }
            needRebuild = true;
        }
        if (settingsChanged) saveSettings(app.settings);

        if (app.pendingStart.load() >= 0 &&
            app.pendingAudio.load() < 0 && app.pendingTouch.load() < 0 &&
            app.pendingKeyboard.load() < 0 && app.pendingAdapter.load() < 0) {
            const int start = app.pendingStart.exchange(-1);
            if (start == 0) {
                app.selectedMode.store(SCREENSTREAMER_MODE_PC_APP);
                app.selectedOptions = app.settings.pcOptions;
            } else if (start == 1) {
                app.selectedMode.store(app.settings.monitorAdapter == 1
                                           ? SCREENSTREAMER_MODE_GUD
                                           : SCREENSTREAMER_MODE_DISPLAYLINK);
                app.selectedOptions = SCREENSTREAMER_OPTION_ALL;
            }
        }

        const bool keyboard_now = keyboardConnected();
        if (keyboard_now != lastKeyboard) {
            lastKeyboard = keyboard_now;
            if (app.view == View::PcApp) needRebuild = true;
        }

        if (app.selectedMode.load() >= 0 || shouldClose) break;

        WindowContent content {};
        if (window_manager_begin(app.window, &content)) {
            if (content.is_new || needRebuild) {
                lv_obj_clean(content.root);
                buildView(content.root, &app);
            }
            window_manager_end(app.window);
            needRebuild = false;
        }

        task_event_group_wait_any(&eventGroup, nullptr, pdMS_TO_TICKS(150));
        AppEvent event {};
        while (subscribed && app_event_poll(&subscription, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) shouldClose = true;
        }
    }

    const int selected = app.selectedMode.load();
    window_manager_close(app.window);
    task_event_group_release_bit(&eventGroup, app.requestBit);

    if (selected < 0 || shouldClose) {
        releaseModule(api);
        if (subscribed) app_event_unsubscribe(&subscription);
        task_event_group_destruct(&eventGroup);
        return 0;
    }

    if (lvglWasStarted) {
        // The panel is used directly by the module while streaming.
        module_stop(&lvgl_module);
    }

    const error_t start_err = api.startWithOptions(static_cast<ScreenStreamerMode>(selected),
                                                   app.selectedOptions);
    if (start_err != ERROR_NONE) {
        LOG_E(TAG, "start failed: %s", error_to_string(start_err));
        releaseModule(api);
        if (subscribed) app_event_unsubscribe(&subscription);
        task_event_group_destruct(&eventGroup);
        if (lvglWasStarted && !module_is_started(&lvgl_module)) module_start(&lvgl_module);
        return 0;
    }

    shouldClose = false;
    while (!shouldClose) {
        task_event_group_wait_any(&eventGroup, nullptr, pdMS_TO_TICKS(20));

        AppEvent event {};
        while (subscribed && app_event_poll(&subscription, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) shouldClose = true;
        }

        ScreenStreamerStatus status = {};
        api.getStatus(&status);
        if (status.restart_requested) {
            LOG_I(TAG, "restarting streamer for keyboard change");
            api.stop();
            const error_t restart_err = api.startWithOptions(static_cast<ScreenStreamerMode>(selected),
                                                             app.selectedOptions);
            if (restart_err != ERROR_NONE) {
                LOG_E(TAG, "restart failed: %s", error_to_string(restart_err));
                shouldClose = true;
            }
            continue;
        }
        if (status.exit_requested) shouldClose = true;
    }

    api.stop();
    // Drop the module code reference before the slow LVGL restart, so the package can be
    // uninstalled/replaced even if the app task outlives the installer's stop timeout.
    releaseModule(api);
    if (subscribed) app_event_unsubscribe(&subscription);
    task_event_group_destruct(&eventGroup);
    if (lvglWasStarted && !module_is_started(&lvgl_module)) {
        module_start(&lvgl_module);
    }
    return 0;
}
