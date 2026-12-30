// SPDX-License-Identifier: Apache-2.0
#include "TactWrite.h"

#include "DocStore.h"
#include "Docx.h"
#include "Runs.h"

#include <app/paths.h>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <lvgl/LvglLock.hpp>
#include <lvgl/fonts.h>
#include <lvgl/icons/shared.h>
#include <lvgl/devices/keyboard.h>
#include <lvgl/lvgl.h>
#include <lvgl/widgets/toolbar.h>
#include <lvgl_window_manager/dialog.h>
#include <lvgl_window_manager/window_manager.h>

#include <tactility/concurrent/task_event_group.h>

#include <sys/stat.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>

namespace tactwrite {

/** The context of the currently running app instance. The on-screen keyboard is
 *  a module-level object that outlives the app, so its backspace hook checks
 *  this pointer to ignore a callback left registered by a previous launch. */
static Context* g_activeContext = nullptr;

namespace {

constexpr const char* kTag = "TactWrite";

/** Font sizes in pixels, matching the installed font assets. */
constexpr int32_t kFontSizes[3] = {16, 20, 28};

/** Style indices into Context::fonts. */
constexpr int kStyleBoldOffset = 1;
constexpr int kStyleItalicOffset = 2;

constexpr int32_t kFormatRowHeight = 48;
constexpr int32_t kEditorHeight = 96;
constexpr int32_t kMarginSliderMax = 120;

/** How often the periodic autosave timer wakes the main loop, in milliseconds. */
constexpr uint32_t kAutosaveIntervalMs = 5000;

// Forward declarations: callbacks reference each other across sections.
void onParagraphClicked(lv_event_t* e);
void updateFormatButtons(Context* ctx);
void onNewConfirm(int32_t index, void* userData);
void onOpenPicked(const char* const* paths, uint32_t pathCount, void* userData);
void onSavePicked(const char* const* paths, uint32_t pathCount, void* userData);
void onExportPicked(const char* const* paths, uint32_t pathCount, void* userData);

// ---------------------------------------------------------------------------
// Fonts
// ---------------------------------------------------------------------------

int sizeIndex(int32_t fontSize) {
    for (int i = 0; i < 3; ++i) {
        if (kFontSizes[i] == fontSize) {
            return i;
        }
    }
    return 1; // 20 px is the middle tier
}

/**
 * Loads every font tier and style from the app's assets. Without PSRAM the heap
 * is too constrained to hold binary fonts alongside LVGL, so everything falls
 * back to the default font.
 */
void loadFonts(Context* ctx) {
    if (ctx->fontsLoaded) {
        return;
    }
    if (heap_caps_get_total_size(MALLOC_CAP_SPIRAM) == 0) {
        ESP_LOGW(kTag, "No PSRAM; using the default font");
        return;
    }
    char assetsDir[256];
    if (app_paths_get_assets_directory(kAppId, assetsDir, sizeof(assetsDir)) != ERROR_NONE) {
        ESP_LOGE(kTag, "Could not resolve the assets path");
        return;
    }
    struct stat st;
    if (stat(assetsDir, &st) != 0 || !S_ISDIR(st.st_mode)) {
        ESP_LOGW(kTag, "Assets directory not found: %s", assetsDir);
        return;
    }
    static const char* kStyles[4] = {"regular", "bold", "italic", "bold_italic"};
    for (int s = 0; s < 3; ++s) {
        for (int t = 0; t < 4; ++t) {
            char filename[64];
            snprintf(filename, sizeof(filename), "font_%dpt_%s.bin", static_cast<int>(kFontSizes[s]), kStyles[t]);
            char assetPath[256];
            if (app_paths_get_assets_path(kAppId, filename, assetPath, sizeof(assetPath)) != ERROR_NONE) {
                ESP_LOGE(kTag, "No asset path for %s", filename);
                continue;
            }
            // LVGL STDIO driver letter 'A' with empty path prefix: "A:/foo" -> fopen("/foo")
            const std::string lvglPath = std::string("A:") + assetPath;
            ctx->fonts[s][t] = lv_binfont_create(lvglPath.c_str());
            if (ctx->fonts[s][t] == nullptr) {
                ESP_LOGE(kTag, "lv_binfont_create failed: %s", assetPath);
            }
        }
    }
    ctx->fontsLoaded = true;
    ESP_LOGI(kTag, "Fonts loaded");
}

const lv_font_t* fontFor(const Context* ctx, bool bold, bool italic) {
    const int s = sizeIndex(ctx->doc.fontSize);
    const lv_font_t* f = ctx->fonts[s][(bold ? kStyleBoldOffset : 0) + (italic ? kStyleItalicOffset : 0)];
    if (f != nullptr) {
        return f;
    }
    // Variant not loaded: fall back to any font of the size, then to the default
    for (int t = 0; t < 4; ++t) {
        if (ctx->fonts[s][t] != nullptr) {
            return ctx->fonts[s][t];
        }
    }
    return lv_font_get_default();
}

// ---------------------------------------------------------------------------
// Title and dirty tracking
// ---------------------------------------------------------------------------

void updateTitle(Context* ctx) {
    if (ctx->toolbar == nullptr) {
        return;
    }
    std::string title = "TactWrite";
    if (!ctx->doc.path.empty()) {
        const size_t slash = ctx->doc.path.find_last_of('/');
        title += " - ";
        title += (slash == std::string::npos) ? ctx->doc.path : ctx->doc.path.substr(slash + 1);
    } else {
        title += " - untitled";
    }
    if (ctx->doc.dirty) {
        title += " *";
    }
    lvgl_toolbar_set_title(ctx->toolbar, title.c_str());
}

void markDirty(Context* ctx) {
    ctx->doc.dirty = true;
    ctx->autosavePending = true;
    updateTitle(ctx);
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

lv_text_align_t toLvglAlign(Align align) {
    switch (align) {
        case Align::Center: return LV_TEXT_ALIGN_CENTER;
        case Align::Right: return LV_TEXT_ALIGN_RIGHT;
        default: return LV_TEXT_ALIGN_LEFT;
    }
}

Paragraph* currentParagraph(Context* ctx) {
    if (ctx->selected < 0 || ctx->selected >= static_cast<int32_t>(ctx->doc.paragraphs.size())) {
        return nullptr;
    }
    return &ctx->doc.paragraphs[ctx->selected];
}

/** Adds one span per run of @a p to the spangroup @a sg. */
void addParagraphSpans(Context* ctx, lv_obj_t* sg, const Paragraph& p) {
    for (const Run& run : p.runs) {
        lv_span_t* span = lv_spangroup_add_span(sg);
        lv_span_set_text(span, run.text.c_str());
        lv_style_set_text_font(lv_span_get_style(span), fontFor(ctx, run.bold, run.italic));
    }
}

/** Rebuilds the paragraph widget at @a index in place: runs, fonts, alignment. */
void refreshParagraph(Context* ctx, int32_t index) {
    if (ctx->docPage == nullptr) {
        return;
    }
    const uint32_t count = lv_obj_get_child_count(ctx->docPage);
    if (index < 0 || static_cast<uint32_t>(index) >= count) {
        return;
    }
    const Paragraph& p = ctx->doc.paragraphs[index];
    // Spans are not object children: they live in the spangroup's internal list,
    // so lv_obj_clean cannot remove them and delete_span is not firmware-exported.
    // Recreate the widget in place instead; deleting it frees every accumulated span.
    const int32_t scrollY = lv_obj_get_scroll_y(ctx->docScroll);
    lv_obj_delete(lv_obj_get_child(ctx->docPage, index));
    const lv_font_t* baseFont = fontFor(ctx, false, false);
    lv_obj_t* sg = lv_spangroup_create(ctx->docPage);
    lv_obj_move_to_index(sg, index);
    lv_obj_set_width(sg, LV_PCT(100));
    lv_obj_set_height(sg, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(sg, 0, 0);
    lv_obj_set_style_pad_bottom(sg, 8, 0);
    lv_spangroup_set_align(sg, toLvglAlign(p.align));
    lv_spangroup_set_mode(sg, LV_SPAN_MODE_BREAK);
    // An empty paragraph still needs a clickable area
    lv_obj_set_style_min_height(sg, lv_font_get_line_height(baseFont), 0);
    // Selection highlight
    lv_obj_set_style_bg_color(sg, lv_palette_main(LV_PALETTE_BLUE), LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(sg, static_cast<lv_opa_t>(51), LV_STATE_CHECKED);
    lv_obj_set_style_radius(sg, 4, LV_STATE_CHECKED);
    // Empty paragraphs get a visible tint so the user can see (and tap) them;
    // the CHECKED selection tint above wins while one is selected.
    if (p.text().empty()) {
        lv_obj_set_style_bg_color(sg, lv_color_hex(0x455A64), LV_STATE_DEFAULT);
        lv_obj_set_style_bg_opa(sg, LV_OPA_COVER, LV_STATE_DEFAULT);
        lv_obj_set_style_radius(sg, 4, LV_STATE_DEFAULT);
    }
    lv_obj_set_clickable(sg, true);
    lv_obj_add_event_cb(sg, onParagraphClicked, LV_EVENT_CLICKED, ctx);
    addParagraphSpans(ctx, sg, p);
    lv_spangroup_refresh(sg);
    if (index == ctx->selected) {
        lv_obj_add_state(sg, LV_STATE_CHECKED);
    }
    lv_obj_scroll_to_y(ctx->docScroll, scrollY, LV_ANIM_OFF);
}

/** Rebuilds every paragraph label. Only for structural changes: new, delete, load. */
void renderDocument(Context* ctx) {
    const int32_t scrollY = lv_obj_get_scroll_y(ctx->docScroll);
    lv_obj_set_style_pad_top(ctx->docPage, ctx->doc.margins.top, 0);
    lv_obj_set_style_pad_bottom(ctx->docPage, ctx->doc.margins.bottom, 0);
    lv_obj_set_style_pad_left(ctx->docPage, ctx->doc.margins.left, 0);
    lv_obj_set_style_pad_right(ctx->docPage, ctx->doc.margins.right, 0);
    const lv_font_t* baseFont = fontFor(ctx, false, false);
    const int32_t lineHeight = lv_font_get_line_height(baseFont);
    lv_obj_clean(ctx->docPage);
    for (size_t i = 0; i < ctx->doc.paragraphs.size(); ++i) {
        const Paragraph& p = ctx->doc.paragraphs[i];
        // A spangroup renders the paragraph's runs inline, each with its own font
        lv_obj_t* sg = lv_spangroup_create(ctx->docPage);
        lv_obj_set_width(sg, LV_PCT(100));
        lv_obj_set_height(sg, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_all(sg, 0, 0);
        lv_obj_set_style_pad_bottom(sg, 8, 0);
        lv_spangroup_set_align(sg, toLvglAlign(p.align));
        lv_spangroup_set_mode(sg, LV_SPAN_MODE_BREAK);
        // An empty paragraph still needs a clickable area
        lv_obj_set_style_min_height(sg, lineHeight, 0);
        // Selection highlight
        lv_obj_set_style_bg_color(sg, lv_palette_main(LV_PALETTE_BLUE), LV_STATE_CHECKED);
        lv_obj_set_style_bg_opa(sg, static_cast<lv_opa_t>(51), LV_STATE_CHECKED);
        lv_obj_set_style_radius(sg, 4, LV_STATE_CHECKED);
        // Empty paragraphs get a visible tint so the user can see (and tap)
        // them; the CHECKED selection tint above wins while one is selected.
        if (p.text().empty()) {
            lv_obj_set_style_bg_color(sg, lv_color_hex(0x455A64), LV_STATE_DEFAULT);
            lv_obj_set_style_bg_opa(sg, LV_OPA_COVER, LV_STATE_DEFAULT);
            lv_obj_set_style_radius(sg, 4, LV_STATE_DEFAULT);
        }
        lv_obj_set_clickable(sg, true);
        lv_obj_add_event_cb(sg, onParagraphClicked, LV_EVENT_CLICKED, ctx);
        addParagraphSpans(ctx, sg, p);
        lv_spangroup_refresh(sg);
        if (static_cast<int32_t>(i) == ctx->selected) {
            lv_obj_add_state(sg, LV_STATE_CHECKED);
        }
    }
    lv_obj_scroll_to_y(ctx->docScroll, scrollY, LV_ANIM_OFF);
    updateFormatButtons(ctx);
    updateTitle(ctx);
}

/** Makes paragraph @a index the edited one: highlights it, loads its text into the editor. */
void selectParagraph(Context* ctx, int32_t index) {
    if (ctx->docPage == nullptr || ctx->editor == nullptr) {
        return;
    }
    if (index < 0 || index >= static_cast<int32_t>(ctx->doc.paragraphs.size())) {
        return;
    }
    ctx->selected = index;
    const uint32_t count = lv_obj_get_child_count(ctx->docPage);
    for (uint32_t i = 0; i < count && static_cast<int32_t>(i) < static_cast<int32_t>(ctx->doc.paragraphs.size()); ++i) {
        lv_obj_t* label = lv_obj_get_child(ctx->docPage, static_cast<int32_t>(i));
        if (static_cast<int32_t>(i) == index) {
            lv_obj_add_state(label, LV_STATE_CHECKED);
        } else {
            lv_obj_remove_state(label, LV_STATE_CHECKED);
        }
    }
    ctx->settingEditor = true;
    const std::string text = ctx->doc.paragraphs[index].text();
    lv_textarea_set_text(ctx->editor, text.c_str());
    ctx->settingEditor = false;
    ctx->lastEditorText = text;
    // The write state follows the paragraph's first run
    const Run& first = ctx->doc.paragraphs[index].runs[0];
    ctx->curBold = first.bold;
    ctx->curItalic = first.italic;
    updateFormatButtons(ctx);
}

void updateFormatButtons(Context* ctx) {
    const Paragraph* p = currentParagraph(ctx);
    // B and I show the write state: what text typed from now on will look like
    const bool bold = ctx->curBold;
    const bool italic = ctx->curItalic;
    const Align align = p != nullptr ? p->align : Align::Left;
    if (ctx->btnBold != nullptr) {
        if (bold) {
            lv_obj_add_state(ctx->btnBold, LV_STATE_CHECKED);
        } else {
            lv_obj_remove_state(ctx->btnBold, LV_STATE_CHECKED);
        }
    }
    if (ctx->btnItalic != nullptr) {
        if (italic) {
            lv_obj_add_state(ctx->btnItalic, LV_STATE_CHECKED);
        } else {
            lv_obj_remove_state(ctx->btnItalic, LV_STATE_CHECKED);
        }
    }
    for (int i = 0; i < 3; ++i) {
        if (ctx->btnAlign[i] == nullptr) {
            continue;
        }
        if (static_cast<Align>(i) == align) {
            lv_obj_add_state(ctx->btnAlign[i], LV_STATE_CHECKED);
        } else {
            lv_obj_remove_state(ctx->btnAlign[i], LV_STATE_CHECKED);
        }
    }
}

// ---------------------------------------------------------------------------
// Document operations
// ---------------------------------------------------------------------------

void newDocument(Context* ctx) {
    ctx->doc = Document{};
    ctx->selected = 0;
    ctx->curBold = false;
    ctx->curItalic = false;
    ctx->lastEditorText.clear();
    if (ctx->editor != nullptr) {
        ctx->settingEditor = true;
        lv_textarea_set_text(ctx->editor, "");
        ctx->settingEditor = false;
    }
    renderDocument(ctx);
    selectParagraph(ctx, 0);
}

/** Deletes the selected paragraph, always keeping at least one. Shared by the
 *  Del button and by backspace pressed on an empty paragraph. */
void deleteSelectedParagraph(Context* ctx) {
    if (ctx->doc.paragraphs.size() <= 1) {
        return;
    }
    const int32_t at = ctx->selected;
    ctx->doc.paragraphs.erase(ctx->doc.paragraphs.begin() + at);
    if (ctx->selected >= static_cast<int32_t>(ctx->doc.paragraphs.size())) {
        ctx->selected = static_cast<int32_t>(ctx->doc.paragraphs.size()) - 1;
    }
    markDirty(ctx);
    renderDocument(ctx);
    selectParagraph(ctx, ctx->selected);
}

bool pathEndsWithDocx(const std::string& path) {
    if (path.size() < 5) {
        return false;
    }
    std::string suffix = path.substr(path.size() - 5);
    for (char& c : suffix) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return suffix == ".docx";
}

// ---------------------------------------------------------------------------
// Widget events. These run on the LVGL task with the LVGL lock held.
// ---------------------------------------------------------------------------

void onEditorChanged(lv_event_t* e) {
    Context* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    const char* text = lv_textarea_get_text(ctx->editor);
    const std::string newText = (text != nullptr) ? text : "";
    if (ctx->settingEditor) {
        ctx->lastEditorText = newText;
        return;
    }
    Paragraph* p = currentParagraph(ctx);
    if (p == nullptr) {
        ctx->lastEditorText = newText;
        return;
    }
    // A genuine edit happened; the KEY handler uses this to tell a backspace
    // that emptied the paragraph from one on an already-empty paragraph.
    ctx->editorValueJustChanged = true;
    // Diff against the last known text to find what changed: the common prefix
    // and suffix pin the edit to a position, which is then applied to the runs.
    const std::string& oldText = ctx->lastEditorText;
    size_t pre = 0;
    while (pre < oldText.size() && pre < newText.size() && oldText[pre] == newText[pre]) {
        ++pre;
    }
    size_t suf = 0;
    while (suf + pre < oldText.size() && suf + pre < newText.size() &&
           oldText[oldText.size() - 1 - suf] == newText[newText.size() - 1 - suf]) {
        ++suf;
    }
    const size_t delLen = oldText.size() - pre - suf;
    const std::string inserted = newText.substr(pre, newText.size() - pre - suf);
    if (delLen > 0) {
        deleteText(*p, pre, delLen);
    }
    if (!inserted.empty()) {
        insertText(*p, pre, inserted, ctx->curBold, ctx->curItalic);
    }
    ctx->lastEditorText = newText;
    markDirty(ctx);
    refreshParagraph(ctx, ctx->selected);
}

/** Runs for every key press on the on-screen keyboard, after the keyboard's own
 *  handler has applied it (callbacks fire in registration order and this one is
 *  added after lv_keyboard_create registered the keyboard's). The on-screen
 *  keyboard calls lv_textarea_delete_char directly for backspace and never sends
 *  LV_EVENT_KEY, so this is the only place a backspace press can be observed. A
 *  backspace pressed on an already-empty paragraph deletes nothing and fires no
 *  editor VALUE_CHANGED, so the unchanged editorValueJustChanged flag is the
 *  signal to remove the paragraph. */
void onKeyboardButton(lv_event_t* e) {
    Context* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    if (ctx != g_activeContext) {
        return; // stale hook left by a previous launch of the app
    }
    lv_obj_t* kb = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (kb == nullptr || lv_keyboard_get_textarea(kb) != ctx->editor) {
        return; // the keyboard is not editing this app's field
    }
    const uint32_t btn = lv_buttonmatrix_get_selected_button(kb);
    const char* txt = (btn == LV_BUTTONMATRIX_BUTTON_NONE)
                          ? nullptr
                          : lv_buttonmatrix_get_button_text(kb, btn);
    const bool isBackspace =
        (txt != nullptr && std::string(txt) == LV_SYMBOL_BACKSPACE);
    const bool changed = ctx->editorValueJustChanged;
    ctx->editorValueJustChanged = false; // reset on every key press
    if (!isBackspace) {
        return;
    }
    if (changed) {
        return; // the backspace deleted a character; the paragraph is not empty
    }
    Paragraph* p = currentParagraph(ctx);
    if (p == nullptr || !p->text().empty()) {
        return; // not an empty paragraph: nothing to remove
    }
    deleteSelectedParagraph(ctx);
}

void onParagraphClicked(lv_event_t* e) {
    Context* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    // Paragraph widgets are the only children of docPage, in paragraph order
    lv_obj_t* label = static_cast<lv_obj_t*>(lv_event_get_target(e));
    selectParagraph(ctx, static_cast<int32_t>(lv_obj_get_index(label)));
    // Tapping a paragraph selects it for editing, so hand focus to the editor.
    lv_group_focus_obj(ctx->editor);
    // The keyboard normally opens on the editor's LV_EVENT_FOCUSED, but
    // lv_group_focus_obj is a no-op when the editor already holds focus (LVGL
    // skips re-focusing the same object), so tapping a further paragraph would
    // leave the keyboard shut. Open it explicitly; show() is idempotent (pan
    // resets its bookkeeping first) and mirrors the firmware's FOCUSED handler.
    LvglSoftwareKeyboard* keyboard = lvgl_software_keyboard_get_last();
    if (lvgl_software_keyboard_is_enabled() && keyboard != nullptr &&
        keyboard->object != nullptr && lv_obj_is_hidden(keyboard->object)) {
        lv_obj_scroll_to_view_recursive(ctx->editor, LV_ANIM_OFF);
        lvgl_software_keyboard_show(keyboard, ctx->editor);
    }
}

/** Bold is a write state: text typed from now on is bold; existing text keeps
 *  its formatting. */
void onToggleBold(lv_event_t* e) {
    Context* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    ctx->curBold = !ctx->curBold;
    updateFormatButtons(ctx);
}

/** Italic is a write state, like bold. */
void onToggleItalic(lv_event_t* e) {
    Context* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    ctx->curItalic = !ctx->curItalic;
    updateFormatButtons(ctx);
}

void onSetAlign(lv_event_t* e) {
    Context* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    lv_obj_t* target = static_cast<lv_obj_t*>(lv_event_get_target(e));
    Align align = Align::Left;
    if (target == ctx->btnAlign[1]) {
        align = Align::Center;
    } else if (target == ctx->btnAlign[2]) {
        align = Align::Right;
    }
    Paragraph* p = currentParagraph(ctx);
    if (p == nullptr) {
        return;
    }
    p->align = align;
    markDirty(ctx);
    refreshParagraph(ctx, ctx->selected);
    updateFormatButtons(ctx);
}

void onFontSize(lv_event_t* e) {
    Context* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    const int32_t dir = (lv_event_get_target(e) == ctx->btnLarger) ? 1 : -1;
    int32_t idx = sizeIndex(ctx->doc.fontSize) + dir;
    if (idx < 0) {
        idx = 0;
    }
    if (idx > 2) {
        idx = 2;
    }
    const int32_t newSize = kFontSizes[idx];
    if (newSize == ctx->doc.fontSize) {
        return;
    }
    ctx->doc.fontSize = newSize;
    markDirty(ctx);
    for (size_t i = 0; i < ctx->doc.paragraphs.size(); ++i) {
        refreshParagraph(ctx, static_cast<int32_t>(i));
    }
}

void onAddParagraph(lv_event_t* e) {
    Context* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    const int32_t at = ctx->selected + 1;
    ctx->doc.paragraphs.insert(ctx->doc.paragraphs.begin() + at, Paragraph{});
    ctx->selected = at;
    markDirty(ctx);
    renderDocument(ctx);
    selectParagraph(ctx, at);
}

void onDeleteParagraph(lv_event_t* e) {
    Context* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    deleteSelectedParagraph(ctx);
}

// ---------------------------------------------------------------------------
// Margins overlay
// ---------------------------------------------------------------------------

void onMarginSliderChanged(lv_event_t* e) {
    lv_obj_t* value = static_cast<lv_obj_t*>(lv_event_get_user_data(e));
    const lv_obj_t* slider = static_cast<const lv_obj_t*>(lv_event_get_target(e));
    lv_label_set_text_fmt(value, "%d", static_cast<int>(lv_slider_get_value(slider)));
}

void onMarginsApply(lv_event_t* e) {
    Context* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    ctx->doc.margins.left = lv_slider_get_value(ctx->marginSliders[0]);
    ctx->doc.margins.right = lv_slider_get_value(ctx->marginSliders[1]);
    ctx->doc.margins.top = lv_slider_get_value(ctx->marginSliders[2]);
    ctx->doc.margins.bottom = lv_slider_get_value(ctx->marginSliders[3]);
    markDirty(ctx);
    renderDocument(ctx);
    window_manager_overlay_hide();
}

void onMarginsCancel(lv_event_t* e) {
    window_manager_overlay_hide();
}

void marginsCreateWidgets(lv_obj_t* backdrop, void* userData) {
    Context* ctx = static_cast<Context*>(userData);
    lv_obj_t* panel = lv_obj_create(backdrop);
    lv_obj_set_size(panel, 440, LV_SIZE_CONTENT);
    lv_obj_center(panel);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(panel, 12, 0);
    lv_obj_set_style_pad_row(panel, 8, 0);

    lv_obj_t* title = lv_label_create(panel);
    lv_label_set_text(title, "Page margins (pixels)");

    static const char* const names[4] = {"Left", "Right", "Top", "Bottom"};
    const int32_t values[4] = {ctx->doc.margins.left, ctx->doc.margins.right,
                               ctx->doc.margins.top, ctx->doc.margins.bottom};
    for (int i = 0; i < 4; ++i) {
        lv_obj_t* row = lv_obj_create(panel);
        lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_all(row, 0, 0);
        lv_obj_set_style_pad_column(row, 8, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(row, 0, 0);

        lv_obj_t* label = lv_label_create(row);
        lv_label_set_text(label, names[i]);
        lv_obj_set_width(label, 64);

        lv_obj_t* slider = lv_slider_create(row);
        lv_obj_set_flex_grow(slider, 1);
        lv_slider_set_range(slider, 0, kMarginSliderMax);
        lv_slider_set_value(slider, values[i], LV_ANIM_OFF);

        lv_obj_t* value = lv_label_create(row);
        lv_label_set_text_fmt(value, "%d", static_cast<int>(values[i]));
        lv_obj_set_width(value, 44);

        lv_obj_add_event_cb(slider, onMarginSliderChanged, LV_EVENT_VALUE_CHANGED, value);
        ctx->marginSliders[i] = slider;
        ctx->marginValues[i] = value;
    }

    lv_obj_t* buttons = lv_obj_create(panel);
    lv_obj_set_size(buttons, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_all(buttons, 0, 0);
    lv_obj_set_style_pad_column(buttons, 8, 0);
    lv_obj_set_style_bg_opa(buttons, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(buttons, 0, 0);

    lv_obj_t* apply = lv_button_create(buttons);
    lv_obj_set_click_focusable(apply, false);
    lv_obj_set_flex_grow(apply, 1);
    lv_obj_t* applyLabel = lv_label_create(apply);
    lv_label_set_text(applyLabel, "Apply");
    lv_obj_center(applyLabel);
    lv_obj_add_event_cb(apply, onMarginsApply, LV_EVENT_CLICKED, ctx);

    lv_obj_t* cancel = lv_button_create(buttons);
    lv_obj_set_click_focusable(cancel, false);
    lv_obj_set_flex_grow(cancel, 1);
    lv_obj_t* cancelLabel = lv_label_create(cancel);
    lv_label_set_text(cancelLabel, "Cancel");
    lv_obj_center(cancelLabel);
    lv_obj_add_event_cb(cancel, onMarginsCancel, LV_EVENT_CLICKED, nullptr);
}

void marginsDestroyWidgets(void* userData) {
    Context* ctx = static_cast<Context*>(userData);
    for (int i = 0; i < 4; ++i) {
        ctx->marginSliders[i] = nullptr;
        ctx->marginValues[i] = nullptr;
    }
}

void onShowMargins(lv_event_t* e) {
    Context* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    window_manager_overlay_show(marginsCreateWidgets, marginsDestroyWidgets, ctx);
}

// ---------------------------------------------------------------------------
// Toolbar actions and dialogs
// ---------------------------------------------------------------------------

void onNewPressed(lv_event_t* e) {
    Context* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    if (!ctx->doc.dirty) {
        newDocument(ctx);
        return;
    }
    static const char* const buttons[] = {"Discard", "Cancel"};
    window_manager_alert_dialog(ctx->appInstanceId, "New document", "Discard the unsaved changes?",
                                buttons, 2, onNewConfirm, ctx);
}

/** Runs on the dialog task, without the LVGL lock. */
void onNewConfirm(int32_t index, void* userData) {
    if (index != 0) {
        return; // Cancel or dismissed
    }
    Context* ctx = static_cast<Context*>(userData);
    tt::LvglLock lock;
    newDocument(ctx);
}

void onOpenPressed(lv_event_t* e) {
    Context* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    static const char* const extensions[] = {".tdoc"};
    WindowFileDialogOptions options{};
    options.flags = 0;
    options.path = nullptr; // app data root
    options.extensions = extensions;
    options.extension_count = 1;
    window_manager_file_dialog(ctx->appInstanceId, &options, onOpenPicked, ctx);
}

/** Runs on the dialog task. Hands the picked path to the main loop, which does
 *  the load and render: parsing the file plus rebuilding the widget tree would
 *  overflow this task's small stack. */
void onOpenPicked(const char* const* paths, uint32_t pathCount, void* userData) {
    if (paths == nullptr || pathCount == 0) {
        return; // dismissed
    }
    Context* ctx = static_cast<Context*>(userData);
    {
        tt::LvglLock lock;
        ctx->openPath = paths[0];
    }
    task_event_group_signal(ctx->eventGroup, ctx->openBit);
}

void onSaveAsPressed(lv_event_t* e) {
    showSaveAsDialog(static_cast<Context*>(lv_event_get_user_data(e)));
}

void onSavePressed(lv_event_t* e) {
    Context* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    if (!ctx->doc.path.empty()) {
        saveToPath(ctx, ctx->doc.path);
        return;
    }
    onSaveAsPressed(e); // no file yet: ask for a name
}

/** Runs on the dialog task, without the LVGL lock. */
void onSavePicked(const char* const* paths, uint32_t pathCount, void* userData) {
    Context* ctx = static_cast<Context*>(userData);
    if (paths == nullptr || pathCount == 0) {
        // Dismissed: a pending close (if any) is cancelled with the dialog
        ctx->closePendingSaveAs = false;
        ctx->closePromptPending = false;
        return;
    }
    tt::LvglLock lock;
    saveToPath(ctx, paths[0]);
    if (ctx->closePendingSaveAs) {
        ctx->closePendingSaveAs = false;
        if (!ctx->doc.dirty) {
            // The save succeeded: complete the pending close
            ctx->closeResult = kCloseSaveDone;
            task_event_group_signal(ctx->eventGroup, ctx->closeBit);
        } else {
            // saveToPath already alerted; let the user try closing again
            ctx->closePromptPending = false;
        }
    }
}

void onExportPressed(lv_event_t* e) {
    Context* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    static const char* const extensions[] = {".docx"};
    WindowFileDialogOptions options{};
    options.flags = WINDOW_FILE_DIALOG_NEW_FILE;
    options.path = nullptr;
    options.name = "document.docx";
    options.extensions = extensions;
    options.extension_count = 1;
    window_manager_file_dialog(ctx->appInstanceId, &options, onExportPicked, ctx);
}

/** Runs on the dialog task, without the LVGL lock. */
void onExportPicked(const char* const* paths, uint32_t pathCount, void* userData) {
    if (paths == nullptr || pathCount == 0) {
        return; // dismissed
    }
    Context* ctx = static_cast<Context*>(userData);
    tt::LvglLock lock;
    const std::string data = docx::buildDocx(ctx->doc);
    FILE* f = fopen(paths[0], "wb");
    if (f == nullptr || fwrite(data.data(), 1, data.size(), f) != data.size()) {
        if (f != nullptr) {
            fclose(f);
        }
        static const char* const buttons[] = {"OK"};
        window_manager_alert_dialog(ctx->appInstanceId, "Export failed", "Could not write the .docx file.",
                                    buttons, 1, nullptr, nullptr);
        return;
    }
    fclose(f);
    static const char* const buttons[] = {"OK"};
    char message[320];
    snprintf(message, sizeof(message), "Exported to:\n%s", paths[0]);
    window_manager_alert_dialog(ctx->appInstanceId, "Export done", message, buttons, 1, nullptr, nullptr);
}

// ---------------------------------------------------------------------------
// Widget construction
// ---------------------------------------------------------------------------

lv_obj_t* makeFormatButton(lv_obj_t* parent, const char* text) {
    lv_obj_t* btn = lv_button_create(parent);
    // Buttons must never take focus from the editor. A button click moves LVGL's
    // group focus onto the button; the next editor tap then re-focuses through a
    // state where the software keyboard's pan/resize bookkeeping is inconsistent
    // and the keyboard fails to open. Touch buttons don't need click focus.
    lv_obj_set_click_focusable(btn, false);
    lv_obj_set_flex_grow(btn, 1);
    lv_obj_set_height(btn, LV_PCT(100));
    // The theme renders these buttons with a transparent background, so they read
    // as bare text against the page and are easy to miss (e.g. "Del"). Give them
    // a visible surface; the CHECKED state below still overrides with blue.
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x37474F), LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_STATE_DEFAULT);
    lv_obj_t* label = lv_label_create(btn);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    lv_obj_set_style_bg_color(btn, lv_palette_main(LV_PALETTE_BLUE), LV_STATE_CHECKED);
    return btn;
}

/** Periodic autosave: wakes the main loop, which flushes pending edits to the
 *  autosave file. Runs on the LVGL task, so it only signals an event bit. */
void autosaveTimerCallback(lv_timer_t* timer) {
    Context* ctx = static_cast<Context*>(lv_timer_get_user_data(timer));
    task_event_group_signal(ctx->eventGroup, ctx->autosaveBit);
}

} // namespace

// ---------------------------------------------------------------------------
// Close flow: needed by the main loop (main.cpp), so external linkage
// ---------------------------------------------------------------------------

/** Saves to @a path, choosing the format by its extension: a .docx name writes
 *  the Word package, anything else the app's own format. */
void saveToPath(Context* ctx, const std::string& path) {
    bool ok;
    if (pathEndsWithDocx(path)) {
        const std::string data = docx::buildDocx(ctx->doc);
        FILE* f = fopen(path.c_str(), "wb");
        ok = (f != nullptr) && (fwrite(data.data(), 1, data.size(), f) == data.size());
        if (f != nullptr) {
            fclose(f);
        }
    } else {
        ok = saveDocumentToFile(path, ctx->doc);
    }
    if (!ok) {
        static const char* const buttons[] = {"OK"};
        window_manager_alert_dialog(ctx->appInstanceId, "Save failed", "Could not write the file.",
                                    buttons, 1, nullptr, nullptr);
        return;
    }
    ctx->doc.path = path;
    ctx->doc.dirty = false;
    updateTitle(ctx);
}

/** Asks for a (new) name and saves under it; used by Save As and the close prompt. */
void showSaveAsDialog(Context* ctx) {
    // The app's own format is the default: confirming the name as-is saves
    // .tdoc; typing a .docx name exports Word format instead
    static const char* const extensions[] = {".tdoc", ".docx"};
    WindowFileDialogOptions options{};
    options.flags = WINDOW_FILE_DIALOG_NEW_FILE;
    options.path = nullptr;
    options.name = "document.tdoc";
    options.extensions = extensions;
    options.extension_count = 2;
    if (window_manager_file_dialog(ctx->appInstanceId, &options, onSavePicked, ctx) != ERROR_NONE) {
        // The dialog could not be opened. Clear the pending-close flags so the
        // app does not get stuck; the next close event can prompt again.
        ctx->closePendingSaveAs = false;
        ctx->closePromptPending = false;
    }
}

/** Runs on the dialog task, without the LVGL lock. Hands the result to the main loop. */
void onClosePromptResult(int32_t index, void* userData) {
    Context* ctx = static_cast<Context*>(userData);
    ctx->closeResult = index;
    task_event_group_signal(ctx->eventGroup, ctx->closeBit);
}

/** Runs on the dialog task, without the LVGL lock. Hands the startup restore
 *  prompt's result to the main loop. */
void onRestorePromptResult(int32_t index, void* userData) {
    Context* ctx = static_cast<Context*>(userData);
    ctx->restoreResult = index;
    task_event_group_signal(ctx->eventGroup, ctx->restoreBit);
}

/** Loads @a path and re-renders the document. The LVGL lock must be held by the
 *  caller. Runs on the app task (the main loop) so the file parse and the widget
 *  rebuild stay off the dialog task's small stack. Returns false on read or parse
 *  failure. */
bool openPickedDocument(Context* ctx, const std::string& path) {
    Document loaded;
    if (!loadDocumentFromFile(path, loaded)) {
        return false;
    }
    ctx->doc = std::move(loaded);
    ctx->doc.path = path;
    ctx->doc.dirty = false;
    ctx->selected = 0;
    renderDocument(ctx);
    selectParagraph(ctx, 0);
    return true;
}

// ---------------------------------------------------------------------------
// Autosave: the last session resumes on the next start
// ---------------------------------------------------------------------------

void loadAutosave(Context* ctx) {
    char path[256];
    if (app_paths_get_user_data_path(kAppId, "autosave.tdoc", path, sizeof(path)) != ERROR_NONE) {
        return;
    }
    Document doc;
    if (!loadDocumentFromFile(path, doc)) {
        return;
    }
    // The restored document stays tied to the autosave file: pressing Save
    // writes straight back to it (no Save As prompt). Long-press Save (Save As)
    // still moves it to a file of the user's choosing.
    ctx->doc = std::move(doc);
    ctx->doc.path = path;
    updateTitle(ctx);
    ESP_LOGI(kTag, "Resumed autosaved document: %s", path);
}

bool hasAutosavedContent() {
    char path[256];
    if (app_paths_get_user_data_path(kAppId, "autosave.tdoc", path, sizeof(path)) != ERROR_NONE) {
        return false;
    }
    Document doc;
    if (!loadDocumentFromFile(path, doc)) {
        return false;
    }
    for (const Paragraph& paragraph : doc.paragraphs) {
        if (!paragraph.text().empty()) {
            return true;
        }
    }
    return false;
}

void applyAutosaveRestore(Context* ctx) {
    loadAutosave(ctx);
    ctx->selected = 0;
    renderDocument(ctx);
    selectParagraph(ctx, 0);
}

void saveAutosave(Context* ctx) {
    // The user-data directory may not exist yet; fopen will not create it for us
    char dir[256];
    if (app_paths_get_user_data_directory(kAppId, dir, sizeof(dir)) == ERROR_NONE) {
        mkdir(dir, 0777); // ignore EEXIST
    }
    char path[256];
    if (app_paths_get_user_data_path(kAppId, "autosave.tdoc", path, sizeof(path)) != ERROR_NONE) {
        return;
    }
    if (saveDocumentToFile(path, ctx->doc)) {
        ESP_LOGI(kTag, "Autosaved: %s", path);
    } else {
        ESP_LOGW(kTag, "Autosave failed: %s", path);
    }
}

// ---------------------------------------------------------------------------
// Window lifecycle
// ---------------------------------------------------------------------------

void createWidgets(lv_obj_t* root, Context* ctx) {
    g_activeContext = ctx;
    ctx->root = root;
    loadFonts(ctx);

    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(root, 0, 0);

    ctx->toolbar = window_manager_toolbar_create(root, ctx->appInstanceId, "TactWrite");
    // The toolbar does not set the icon font on action buttons; without it the
    // shared symbols render as rectangles in the theme font
    auto addToolbarIcon = [ctx](const char* icon, lv_event_cb_t callback) -> lv_obj_t* {
        lv_obj_t* button = lvgl_toolbar_add_text_button_action(ctx->toolbar, icon, callback, ctx);
        lv_obj_set_click_focusable(button, false);
        lv_obj_set_style_text_font(lv_obj_get_child(button, 0), lvgl_get_shared_icon_default_font(), 0);
        return button;
    };
    addToolbarIcon(LVGL_ICON_SHARED_NOTE_ADD, onNewPressed);
    addToolbarIcon(LVGL_ICON_SHARED_FOLDER_OPEN, onOpenPressed);
    ctx->saveButton = addToolbarIcon(LVGL_ICON_SHARED_SAVE, onSavePressed);
    addToolbarIcon(LVGL_ICON_SHARED_DOWNLOAD, onExportPressed);
    // Long press on Save: save as
    lv_obj_add_event_cb(ctx->saveButton, onSaveAsPressed, LV_EVENT_LONG_PRESSED, ctx);

    // Format row: paragraph formatting, font size, margins, paragraph add/delete
    lv_obj_t* row = lv_obj_create(root);
    lv_obj_set_size(row, LV_PCT(100), kFormatRowHeight);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_all(row, 4, 0);
    lv_obj_set_style_pad_column(row, 4, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);

    ctx->btnBold = makeFormatButton(row, "B");
    ctx->btnItalic = makeFormatButton(row, "I");
    ctx->btnAlign[0] = makeFormatButton(row, "L");
    ctx->btnAlign[1] = makeFormatButton(row, "C");
    ctx->btnAlign[2] = makeFormatButton(row, "R");
    ctx->btnSmaller = makeFormatButton(row, "A-");
    ctx->btnLarger = makeFormatButton(row, "A+");
    lv_obj_t* btnMargins = makeFormatButton(row, "Margins");
    ctx->btnAdd = makeFormatButton(row, "Add");
    ctx->btnDelete = makeFormatButton(row, "Del");

    // Show the B and I buttons in their own style
    lv_obj_set_style_text_font(lv_obj_get_child(ctx->btnBold, 0), fontFor(ctx, true, false), 0);
    lv_obj_set_style_text_font(lv_obj_get_child(ctx->btnItalic, 0), fontFor(ctx, false, true), 0);

    lv_obj_add_event_cb(ctx->btnBold, onToggleBold, LV_EVENT_CLICKED, ctx);
    lv_obj_add_event_cb(ctx->btnItalic, onToggleItalic, LV_EVENT_CLICKED, ctx);
    for (int i = 0; i < 3; ++i) {
        lv_obj_add_event_cb(ctx->btnAlign[i], onSetAlign, LV_EVENT_CLICKED, ctx);
    }
    lv_obj_add_event_cb(ctx->btnSmaller, onFontSize, LV_EVENT_CLICKED, ctx);
    lv_obj_add_event_cb(ctx->btnLarger, onFontSize, LV_EVENT_CLICKED, ctx);
    lv_obj_add_event_cb(btnMargins, onShowMargins, LV_EVENT_CLICKED, ctx);
    lv_obj_add_event_cb(ctx->btnAdd, onAddParagraph, LV_EVENT_CLICKED, ctx);
    lv_obj_add_event_cb(ctx->btnDelete, onDeleteParagraph, LV_EVENT_CLICKED, ctx);

    // Document view: a scrollable page with one label per paragraph
    ctx->docScroll = lv_obj_create(root);
    lv_obj_set_size(ctx->docScroll, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(ctx->docScroll, 1);
    lv_obj_set_style_bg_opa(ctx->docScroll, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ctx->docScroll, 0, 0);
    lv_obj_set_scroll_dir(ctx->docScroll, LV_DIR_VER);

    ctx->docPage = lv_obj_create(ctx->docScroll);
    lv_obj_set_width(ctx->docPage, LV_PCT(100));
    lv_obj_set_height(ctx->docPage, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(ctx->docPage, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_border_width(ctx->docPage, 0, 0);
    lv_obj_set_style_radius(ctx->docPage, 0, 0);
    lv_obj_set_style_bg_opa(ctx->docPage, LV_OPA_TRANSP, 0);

    // Editor for the selected paragraph; the keyboard attaches automatically
    ctx->editor = lv_textarea_create(root);
    lv_obj_set_size(ctx->editor, LV_PCT(100), kEditorHeight);
    lv_textarea_set_placeholder_text(ctx->editor, "Tap a paragraph, then type here");
    lv_obj_add_event_cb(ctx->editor, onEditorChanged, LV_EVENT_VALUE_CHANGED, ctx);
    // The on-screen keyboard calls lv_textarea_delete_char directly for
    // backspace and never sends LV_EVENT_KEY, so watch its key presses to
    // delete empty paragraphs. The keyboard is a buttonmatrix subclass; this
    // callback is added after the keyboard's own, so it runs after the deletion
    // has been applied. onDestroyWidgets removes it again.
    LvglSoftwareKeyboard* swKb = lvgl_software_keyboard_get_last();
    if (swKb != nullptr && swKb->object != nullptr) {
        lv_obj_add_event_cb(swKb->object, onKeyboardButton, LV_EVENT_VALUE_CHANGED, ctx);
    }

    renderDocument(ctx);
    selectParagraph(ctx, 0);
    updateTitle(ctx);

    // Periodic autosave: the timer only wakes the main loop (see above); the
    // file write happens on the app task, never on the LVGL task.
    ctx->autosaveTimer = lv_timer_create(autosaveTimerCallback, kAutosaveIntervalMs, ctx);
}

void onDestroyWidgets(lv_event_t* e) {
    Context* ctx = static_cast<Context*>(lv_event_get_user_data(e));
    // Detach the on-screen keyboard backspace hook: the keyboard outlives the
    // app, so leaving it attached would fire on the next launch with a stale
    // context.
    if (g_activeContext == ctx) {
        g_activeContext = nullptr;
    }
    LvglSoftwareKeyboard* swKb = lvgl_software_keyboard_get_last();
    if (swKb != nullptr && swKb->object != nullptr) {
        lv_obj_remove_event_cb_with_user_data(swKb->object, onKeyboardButton, ctx);
    }
    ctx->root = nullptr;
    ctx->toolbar = nullptr;
    ctx->docScroll = nullptr;
    ctx->docPage = nullptr;
    ctx->editor = nullptr;
    ctx->saveButton = nullptr;
    ctx->btnBold = nullptr;
    ctx->btnItalic = nullptr;
    for (int i = 0; i < 3; ++i) {
        ctx->btnAlign[i] = nullptr;
    }
    ctx->btnSmaller = nullptr;
    ctx->btnLarger = nullptr;
    ctx->btnAdd = nullptr;
    ctx->btnDelete = nullptr;
    for (int i = 0; i < 4; ++i) {
        ctx->marginSliders[i] = nullptr;
        ctx->marginValues[i] = nullptr;
    }
    if (ctx->autosaveTimer != nullptr) {
        lv_timer_delete(ctx->autosaveTimer);
        ctx->autosaveTimer = nullptr;
    }
    // Fonts stay loaded: the context outlives the window
}

void unloadFonts(Context* ctx) {
    for (int s = 0; s < 3; ++s) {
        for (int t = 0; t < 4; ++t) {
            if (ctx->fonts[s][t] != nullptr) {
                lv_binfont_destroy(ctx->fonts[s][t]);
                ctx->fonts[s][t] = nullptr;
            }
        }
    }
    ctx->fontsLoaded = false;
}

} // namespace tactwrite