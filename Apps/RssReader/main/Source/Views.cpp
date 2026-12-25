#include "App.h"
#include "core/Catalog.h"

#include <AppLocalisation.h>

#include <lvgl/fonts.h>
#include <lvgl/grid_navigation.h>
#include <lvgl/lvgl.h>
#include <lvgl/widgets/chip.h>
#include <lvgl/widgets/list.h>
#include <lvgl/widgets/toolbar.h>
#include <lvgl_window_manager/system_bars.h>
#include <lvgl_window_manager/window_manager.h>

#include <tactility/concurrent/task_event_group.h>

#include <algorithm>
#include <cstring>
#include <ctime>

namespace {

/** Rows take memory, and older items are rarely wanted */
constexpr size_t MAX_ROWS = 40;
/** A paragraph is split into parts of at most this size, so that the keys can scroll through it */
constexpr size_t PART_SIZE = 160;
constexpr uint32_t TOAST_MS = 4000;

App* appOf(lv_event_t* event) {
    return static_cast<App*>(lv_event_get_user_data(event));
}

/** The row, source id or item that a widget stands for */
int32_t valueOf(lv_event_t* event) {
    return static_cast<int32_t>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(lv_event_get_current_target_obj(event))));
}

void setValue(lv_obj_t* obj, int32_t value) {
    lv_obj_set_user_data(obj, reinterpret_cast<void*>(static_cast<intptr_t>(value)));
}

template <ActionType type>
void onClicked(lv_event_t* event) {
    pushAction(appOf(event), type);
}

template <ActionType type>
void onValueClicked(lv_event_t* event) {
    pushAction(appOf(event), type, valueOf(event));
}

void onEscape(lv_event_t* event) {
    if (lv_event_get_key(event) == LV_KEY_ESC) pushAction(appOf(event), ActionType::Back);
}

lv_obj_t* createLabel(lv_obj_t* parent, const char* text, bool small = false) {
    auto* label = lv_label_create(parent);
    lv_obj_set_width(label, LV_PCT(100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    lv_label_set_text(label, text);
    if (small) {
        lv_obj_set_style_text_font(label, lvgl_get_text_font(FONT_SIZE_SMALL), 0);
        lv_obj_set_style_text_opa(label, LV_OPA_70, 0);
    }
    return label;
}

lv_obj_t* createSingleLine(lv_obj_t* parent, const char* text, bool small = false) {
    auto* label = createLabel(parent, text, small);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(label, lv_font_get_line_height(lvgl_get_text_font(small ? FONT_SIZE_SMALL : FONT_SIZE_DEFAULT)));
    return label;
}

lv_obj_t* createColumn(lv_obj_t* parent) {
    auto* column = lv_obj_create(parent);
    lv_obj_remove_style_all(column);
    lv_obj_set_width(column, LV_PCT(100));
    lv_obj_set_flex_grow(column, 1);
    lv_obj_set_flex_flow(column, LV_FLEX_FLOW_COLUMN);
    return column;
}

lv_obj_t* createToolbar(App* app, const char* title, bool back) {
    auto* toolbar = window_manager_toolbar_create(app->container, app->appInstanceId, title);
    if (back) lvgl_toolbar_set_nav_action(toolbar, LV_SYMBOL_LEFT, onClicked<ActionType::Back>, app);
    return toolbar;
}

lv_obj_t* addAction(App* app, lv_obj_t* toolbar, const char* text, lv_event_cb_t callback) {
    auto* button = lvgl_toolbar_add_text_button_action(toolbar, text, callback, app);
    lv_obj_add_event_cb(button, onEscape, LV_EVENT_KEY, app);
    return button;
}

lv_obj_t* createButton(App* app, lv_obj_t* parent, const char* text, lv_event_cb_t callback) {
    auto* button = lv_button_create(parent);
    lv_obj_add_event_cb(button, callback, LV_EVENT_SHORT_CLICKED, app);
    lv_obj_add_event_cb(button, onEscape, LV_EVENT_KEY, app);
    auto* label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    return button;
}

void createEmpty(App* app, const char* title, const char* hint, const char* action, lv_event_cb_t callback) {
    auto* column = createColumn(app->container);
    lv_obj_set_flex_align(column, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(column, 8, 0);
    lv_obj_set_style_text_align(createLabel(column, title), LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(createLabel(column, hint, true), LV_TEXT_ALIGN_CENTER, 0);
    createButton(app, column, action, callback);
}

lv_obj_t* createRow(App* app, lv_obj_t* list) {
    auto* row = lvgl_list_add_button(list, nullptr, nullptr);
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_add_event_cb(row, onEscape, LV_EVENT_KEY, app);
    return row;
}

/** The enabled sources of the filter, with their items newest first */
void collectItems(App* app) {
    struct Entry { int64_t date; uint32_t sourceId; const std::string* key; };
    std::vector<Entry> entries;
    for (const auto& source : app->store.sources) {
        if (app->filter == 0 ? !source.enabled : source.id != app->filter) continue;
        for (const auto& item : source.items) {
            entries.push_back({ item.date, source.id, &item.key });
        }
    }
    std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.date > b.date; });
    app->shown.clear();
    for (size_t i = 0; i < entries.size() && i < MAX_ROWS; i++) {
        app->shown.push_back({ entries[i].sourceId, *entries[i].key });
    }
}

const rss::Item* findItem(App* app, const ItemRef& ref, const rss::Source** outSource) {
    const auto* source = app->store.find(ref.sourceId);
    if (source == nullptr) return nullptr;
    for (const auto& item : source->items) {
        if (item.key == ref.key) {
            if (outSource != nullptr) *outSource = source;
            return &item;
        }
    }
    return nullptr;
}

void onTitleStyle(lv_obj_t* title) {
    lv_obj_set_style_outline_width(title, 2, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_color(title, lv_theme_get_color_primary(title), LV_STATE_FOCUS_KEY);
}

void onRowFocused(lv_event_t* event) {
    appOf(event)->focusedItem = valueOf(event);
}

void renderHeadlines(App* app) {
    const auto* source = app->store.find(app->filter);
    // A disabled feed isn't refreshed, so it can't stay selected
    if (source != nullptr && !source->enabled) source = nullptr;
    if (source == nullptr) app->filter = 0;
    const bool empty = app->store.sources.empty();
    const std::string title = empty ? std::string(tr("RSS Reader"))
        : (source != nullptr ? source->name : std::string(tr("All feeds"))) + " " LV_SYMBOL_DOWN;
    auto* toolbar = createToolbar(app, title.c_str(), false);
    if (!empty) {
        // The title is the second child of the toolbar, after the close button
        auto* label = lv_obj_get_child(toolbar, 1);
        lv_obj_set_clickable(label, true);
        lv_obj_add_event_cb(label, onClicked<ActionType::ShowFilter>, LV_EVENT_SHORT_CLICKED, app);
        onTitleStyle(label);
        addAction(app, toolbar, LV_SYMBOL_REFRESH, onClicked<ActionType::Refresh>);
    }
    addAction(app, toolbar, LV_SYMBOL_SETTINGS, onClicked<ActionType::ShowFeeds>);

    if (empty) {
        createEmpty(app, tr("No feeds yet"), tr("Add one to start reading"), (std::string(LV_SYMBOL_PLUS " ") + tr("Add feed")).c_str(), onClicked<ActionType::AddFeed>);
        return;
    }

    if (app->fetcher.isBusy() && !app->validating) {
        app->progress = lv_bar_create(app->container);
        lv_obj_set_size(app->progress, LV_PCT(100), 3);
        lv_bar_set_range(app->progress, 0, static_cast<int32_t>(app->fetcher.getTotal()));
        lv_bar_set_value(app->progress, static_cast<int32_t>(app->fetcher.getCompleted()), LV_ANIM_OFF);
    }

    collectItems(app);
    if (app->shown.empty()) {
        const bool busy = app->fetcher.isBusy() && !app->validating;
        createEmpty(app, busy ? tr("Loading...") : tr("No articles"), busy ? "" : tr("Check Wi-Fi, then refresh"),
            tr("Retry"), onClicked<ActionType::Refresh>);
        return;
    }

    auto* list = lvgl_list_create(app->container);
    lv_obj_set_width(list, LV_PCT(100));
    lv_obj_set_flex_grow(list, 1);

    const int64_t now = time(nullptr);
    const int32_t focus = std::clamp<int32_t>(app->focusedItem, 0, static_cast<int32_t>(app->shown.size()) - 1);
    lv_obj_t* focused = nullptr;
    const int32_t lineHeight = lv_font_get_line_height(lvgl_get_text_font(FONT_SIZE_DEFAULT));
    for (size_t i = 0; i < app->shown.size(); i++) {
        const rss::Source* owner = nullptr;
        const auto* item = findItem(app, app->shown[i], &owner);
        if (item == nullptr) continue;
        auto* row = createRow(app, list);
        setValue(row, static_cast<int32_t>(i));
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
        lv_obj_add_event_cb(row, onValueClicked<ActionType::OpenItem>, LV_EVENT_SHORT_CLICKED, app);
        lv_obj_add_event_cb(row, onRowFocused, LV_EVENT_FOCUSED, app);

        auto* headline = createLabel(row, item->title.c_str());
        // At most two lines
        lv_label_set_long_mode(headline, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(headline, LV_SIZE_CONTENT);
        lv_obj_set_style_max_height(headline, lineHeight * 2, 0);
        if (item->read) lv_obj_set_style_text_opa(headline, LV_OPA_50, 0);

        std::string meta = item->read ? "" : LV_SYMBOL_BULLET " ";
        meta += owner->name;
        const auto age = rss::age(item->date, now);
        if (!age.empty()) meta += " - " + age;
        createSingleLine(row, meta.c_str(), true);
        if (static_cast<int32_t>(i) == focus) focused = row;
    }
    lvgl_list_hide_last_divider(list);
    if (focused != nullptr) {
        lv_group_focus_obj(focused);
        lv_obj_update_layout(list);
        lv_obj_scroll_to_view(focused, LV_ANIM_OFF);
    }
}

void onArticleKey(lv_event_t* event) {
    const auto key = lv_event_get_key(event);
    auto* app = appOf(event);
    if (key == LV_KEY_LEFT) pushAction(app, ActionType::Previous);
    else if (key == LV_KEY_RIGHT) pushAction(app, ActionType::Next);
    else if (key == LV_KEY_ESC) pushAction(app, ActionType::Back);
}

/** A focusable part of the article: moving the focus scrolls to it */
void addPart(App* app, lv_obj_t* parent, const std::string& text, bool small) {
    auto* label = createLabel(parent, text.c_str(), small);
    lv_obj_set_scroll_on_focus(label, true);
    lv_obj_add_event_cb(label, onArticleKey, LV_EVENT_KEY, app);
    lv_group_t* group = lv_group_get_default();
    if (group != nullptr) lv_group_add_obj(group, label);
    onTitleStyle(label);
}

/** Scrolls by a page, keeping a line of it in view */
void scrollArticle(App* app, int32_t direction) {
    auto* body = app->articleBody;
    if (body == nullptr) return;
    const int32_t line = lv_font_get_line_height(lvgl_get_text_font(FONT_SIZE_DEFAULT));
    const int32_t page = std::max<int32_t>(lv_obj_get_height(body) - line, line);
    lv_obj_scroll_by_bounded(body, 0, -direction * page, LV_ANIM_OFF);
}

void onPreviousPage(void* userData) {
    scrollArticle(static_cast<App*>(userData), -1);
}

void onNextPage(void* userData) {
    scrollArticle(static_cast<App*>(userData), 1);
}

void renderArticle(App* app) {
    const rss::Source* source = nullptr;
    const auto* item = app->current < app->shown.size() ? findItem(app, app->shown[app->current], &source) : nullptr;
    auto* toolbar = createToolbar(app, source != nullptr ? source->name.c_str() : tr("Article"), true);
    addAction(app, toolbar, LV_SYMBOL_LEFT, onClicked<ActionType::Previous>);
    addAction(app, toolbar, LV_SYMBOL_RIGHT, onClicked<ActionType::Next>);

    auto* body = createColumn(app->container);
    app->articleBody = body;
    system_bars_set_page_button_callbacks(onPreviousPage, onNextPage, app);
    system_bars_set_page_buttons_visible(true);
    lv_obj_set_style_pad_hor(body, 8, 0);
    lv_obj_set_style_pad_ver(body, 4, 0);
    lv_obj_set_style_pad_row(body, 4, 0);
    if (item == nullptr) {
        createLabel(body, tr("This article is no longer in the feed."));
        return;
    }

    addPart(app, body, item->title, false);
    lv_obj_set_style_text_font(lv_obj_get_child(body, 0), lvgl_get_text_font(FONT_SIZE_LARGE), 0);

    std::string meta;
    if (item->date > 0) {
        const time_t date = static_cast<time_t>(item->date);
        struct tm parts {};
        char buffer[32];
        if (localtime_r(&date, &parts) != nullptr && strftime(buffer, sizeof(buffer), tr("%d %b %Y"), &parts) > 0) meta = buffer;
    }
    if (!item->author.empty()) meta += (meta.empty() ? "" : " - ") + item->author;
    if (!meta.empty()) createLabel(body, meta.c_str(), true);

    const auto& text = item->body;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        if (end - start > PART_SIZE) {
            const auto space = text.rfind(' ', start + PART_SIZE);
            if (space != std::string::npos && space > start) {
                end = space;
            } else {
                // Text without spaces, such as Chinese: between characters
                end = start + PART_SIZE;
                while (end > start + 1 && (text[end] & 0xC0) == 0x80) end--;
            }
        }
        addPart(app, body, text.substr(start, end - start), false);
        start = end < text.size() && (text[end] == '\n' || text[end] == ' ') ? end + 1 : end;
    }
    if (text.empty()) addPart(app, body, tr("This feed has no text for the article."), false);
    // A part too, so that the keys can scroll to it
    if (!item->link.empty()) addPart(app, body, item->link, true);
}

void onSwitchChanged(lv_event_t* event) {
    pushAction(appOf(event), ActionType::ToggleFeed, valueOf(event));
}

void onSourceKey(lv_event_t* event) {
    const auto key = lv_event_get_key(event);
    if (key == ' ') pushAction(appOf(event), ActionType::ToggleFeed, valueOf(event));
}

void onSourceFocused(lv_event_t* event) {
    appOf(event)->focusedSource = valueOf(event);
}

void renderFeeds(App* app) {
    auto* toolbar = createToolbar(app, tr("Feeds"), true);
    if (app->store.sources.size() < rss::MAX_FEEDS) {
        addAction(app, toolbar, LV_SYMBOL_PLUS, onClicked<ActionType::AddFeed>);
    }
    if (app->store.sources.empty()) {
        createEmpty(app, tr("No feeds yet"), tr("Add one to start reading"), (std::string(LV_SYMBOL_PLUS " ") + tr("Add feed")).c_str(), onClicked<ActionType::AddFeed>);
        return;
    }

    auto* list = lvgl_list_create(app->container);
    lv_obj_set_width(list, LV_PCT(100));
    lv_obj_set_flex_grow(list, 1);
    lv_obj_t* focused = nullptr;
    for (const auto& source : app->store.sources) {
        auto* row = createRow(app, list);
        setValue(row, source.id);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_event_cb(row, onValueClicked<ActionType::EditFeed>, LV_EVENT_SHORT_CLICKED, app);
        lv_obj_add_event_cb(row, onSourceKey, LV_EVENT_KEY, app);
        lv_obj_add_event_cb(row, onSourceFocused, LV_EVENT_FOCUSED, app);

        auto* toggle = lv_switch_create(row);
        setValue(toggle, source.id);
        if (source.enabled) lv_obj_add_state(toggle, LV_STATE_CHECKED);
        // The keys toggle with Space on the row, so that each feed is one focus stop
        lv_group_remove_obj(toggle);
        lv_obj_add_event_cb(toggle, onSwitchChanged, LV_EVENT_VALUE_CHANGED, app);

        auto* texts = lv_obj_create(row);
        lv_obj_remove_style_all(texts);
        lv_obj_set_height(texts, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(texts, 1);
        lv_obj_set_flex_flow(texts, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_clickable(texts, false);
        createSingleLine(texts, source.name.c_str());
        const auto scheme = source.url.find("://");
        createSingleLine(texts, source.url.c_str() + (scheme == std::string::npos ? 0 : scheme + 3), true);

        auto* chevron = lv_label_create(row);
        lv_label_set_text(chevron, LV_SYMBOL_RIGHT);
        if (source.id == app->focusedSource) focused = row;
    }
    lvgl_list_hide_last_divider(list);
    if (focused != nullptr) lv_group_focus_obj(focused);
}

void onKnownFocused(lv_event_t* event) {
    appOf(event)->focusedKnown = valueOf(event);
}

// The categories of the catalog, which are translated where they are shown
[[maybe_unused]] const char* const CATEGORY_TEXTS[] = { tr_noop("News"), tr_noop("Technology") };

/** A pill per category, which wrap onto more lines when they don't fit */
void createCategoryPills(App* app) {
    auto* row = lv_obj_create(app->container);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_all(row, 4, 0);
    lv_obj_set_style_pad_gap(row, 6, 0);
    lvgl_grid_navigation_add(row);

    lv_obj_t* selected = nullptr;
    auto addPill = [app, row, &selected](const char* text, const char* category, int32_t value) {
        auto* chip = lvgl_chip_create(row);
        setValue(chip, value);
        lv_obj_add_event_cb(chip, onValueClicked<ActionType::SelectCategory>, LV_EVENT_SHORT_CLICKED, app);
        lv_obj_add_event_cb(chip, onEscape, LV_EVENT_KEY, app);
        lv_label_set_text(lv_label_create(chip), text);
        if (strcmp(app->category, category) == 0) {
            lv_obj_add_state(chip, LV_STATE_CHECKED);
            selected = chip;
        }
    };
    addPill(tr("All"), "", -1);
    const char* previous = "";
    for (int i = 0; rss::KNOWN_FEEDS[i].name != nullptr; i++) {
        const char* category = rss::KNOWN_FEEDS[i].category;
        if (strcmp(previous, category) != 0) addPill(tr(category), category, i);
        previous = category;
    }
    if (app->focusCategory && selected != nullptr) {
        lv_group_focus_obj(row);
        lvgl_grid_navigation_focus_without_touch(row, selected);
    }
}

void renderCatalog(App* app) {
    createToolbar(app, tr("Add feed"), true);
    createCategoryPills(app);
    auto* list = lvgl_list_create(app->container);
    lv_obj_set_width(list, LV_PCT(100));
    lv_obj_set_flex_grow(list, 1);

    auto* manual = createRow(app, list);
    createSingleLine(manual, (std::string(LV_SYMBOL_EDIT " ") + tr("Enter address")).c_str());
    lv_obj_add_event_cb(manual, onClicked<ActionType::EnterAddress>, LV_EVENT_SHORT_CLICKED, app);

    lv_obj_t* focused = nullptr;
    const char* category = "";
    for (int i = 0; rss::KNOWN_FEEDS[i].name != nullptr; i++) {
        const auto& known = rss::KNOWN_FEEDS[i];
        const bool all = app->category[0] == 0;
        if (!all && strcmp(app->category, known.category) != 0) continue;
        // The pill already names a single category
        if (all && strcmp(category, known.category) != 0) {
            category = known.category;
            lvgl_list_add_text(list, tr(category));
        }
        auto* row = createRow(app, list);
        setValue(row, i);
        lv_obj_add_event_cb(row, onValueClicked<ActionType::AddKnown>, LV_EVENT_SHORT_CLICKED, app);
        lv_obj_add_event_cb(row, onKnownFocused, LV_EVENT_FOCUSED, app);
        const bool added = std::any_of(app->store.sources.begin(), app->store.sources.end(),
            [&known](const rss::Source& source) { return source.url == known.url; });
        const std::string text = added ? std::string(LV_SYMBOL_OK " ") + known.name : std::string(known.name);
        createSingleLine(row, text.c_str());
        if (i == app->focusedKnown) focused = row;
    }
    lvgl_list_hide_last_divider(list);
    if (focused != nullptr) {
        lv_group_focus_obj(focused);
        lv_obj_update_layout(list);
        lv_obj_scroll_to_view(focused, LV_ANIM_OFF);
    }
}

void onUrlReady(lv_event_t* event) {
    lv_group_focus_obj(appOf(event)->nameInput);
}

/** Save can be pressed with a usable address, and not while it is being checked */
void updateSaveButton(App* app) {
    if (app->saveButton == nullptr || app->urlInput == nullptr) return;
    if (!app->validating && rss::isValidUrl(lv_textarea_get_text(app->urlInput))) {
        lv_obj_remove_state(app->saveButton, LV_STATE_DISABLED);
    } else {
        lv_obj_add_state(app->saveButton, LV_STATE_DISABLED);
    }
}

void onUrlChanged(lv_event_t* event) {
    updateSaveButton(appOf(event));
}

lv_obj_t* createInput(App* app, lv_obj_t* parent, const char* label, const char* value, const char* placeholder, uint32_t maxLength) {
    createLabel(parent, label, true);
    auto* input = lv_textarea_create(parent);
    lv_textarea_set_one_line(input, true);
    lv_textarea_set_max_length(input, maxLength);
    lv_textarea_set_placeholder_text(input, placeholder);
    lv_textarea_set_text(input, value);
    lv_obj_set_width(input, LV_PCT(100));
    lv_obj_add_event_cb(input, onEscape, LV_EVENT_KEY, app);
    return input;
}

void renderForm(App* app) {
    createToolbar(app, app->editId == 0 ? tr("Add feed") : tr("Edit feed"), true);

    auto* form = createColumn(app->container);
    lv_obj_set_style_pad_hor(form, 8, 0);
    lv_obj_set_style_pad_ver(form, 4, 0);
    lv_obj_set_style_pad_row(form, 4, 0);
    app->urlInput = createInput(app, form, tr("URL"), app->formUrl.c_str(), "https://", 256);
    app->nameInput = createInput(app, form, tr("Name"), app->formName.c_str(), tr("from feed title"), 64);
    lv_obj_add_event_cb(app->urlInput, onUrlReady, LV_EVENT_READY, app);
    lv_obj_add_event_cb(app->nameInput, onClicked<ActionType::Save>, LV_EVENT_READY, app);

    app->message = createLabel(form, app->formMessage.c_str());
    if (app->formError) lv_obj_set_style_text_color(app->message, lv_palette_main(LV_PALETTE_RED), 0);

    app->saveButton = createButton(app, form, tr("Save"), onClicked<ActionType::Save>);
    lv_obj_set_width(app->saveButton, LV_PCT(100));
    lv_obj_add_event_cb(app->urlInput, onUrlChanged, LV_EVENT_VALUE_CHANGED, app);
    updateSaveButton(app);

    if (app->editId != 0) {
        auto* button = createButton(app, form, tr("Delete feed"), onClicked<ActionType::AskDelete>);
        lv_obj_set_width(button, LV_PCT(100));
        lv_obj_set_style_bg_color(button, lv_palette_darken(LV_PALETTE_RED, 2), 0);
    }
}

void removeToast(App* app) {
    if (app->toastTimer != nullptr) lv_timer_delete(app->toastTimer);
    if (app->toastLabel != nullptr) lv_obj_delete(app->toastLabel);
    app->toastTimer = nullptr;
    app->toastLabel = nullptr;
}

void onToastTimeout(lv_timer_t* timer) {
    auto* app = static_cast<App*>(lv_timer_get_user_data(timer));
    app->toast.clear();
    removeToast(app);
}

void showToast(App* app) {
    app->toastLabel = createLabel(app->container, app->toast.c_str(), true);
    lv_obj_set_floating(app->toastLabel, true);
    lv_obj_set_width(app->toastLabel, LV_PCT(95));
    lv_obj_set_style_text_opa(app->toastLabel, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(app->toastLabel, lv_color_white(), 0);
    lv_obj_set_style_bg_color(app->toastLabel, lv_palette_darken(LV_PALETTE_RED, 4), 0);
    lv_obj_set_style_bg_opa(app->toastLabel, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(app->toastLabel, 6, 0);
    lv_obj_set_style_radius(app->toastLabel, 4, 0);
    lv_obj_align(app->toastLabel, LV_ALIGN_BOTTOM_MID, 0, -4);
    app->toastTimer = lv_timer_create(onToastTimeout, TOAST_MS, app);
}

/** Keeps what was typed, before the widgets go */
void readForm(App* app) {
    if (app->urlInput != nullptr) app->formUrl = lv_textarea_get_text(app->urlInput);
    if (app->nameInput != nullptr) app->formName = lv_textarea_get_text(app->nameInput);
}

void forgetWidgets(App* app) {
    app->articleBody = nullptr;
    app->progress = nullptr;
    app->urlInput = nullptr;
    app->nameInput = nullptr;
    app->message = nullptr;
    app->saveButton = nullptr;
    app->toastLabel = nullptr;
}

}

void pushAction(App* app, ActionType type, int32_t value) {
    app->actions.push_back({ type, value });
    task_event_group_signal(app->eventGroup, app->actionBit);
}

void render(App* app) {
    if (app->container == nullptr) return;
    // New widgets would join the focus group of the dialog
    if (app->dialogOpen) {
        app->renderPending = true;
        return;
    }
    app->renderPending = false;
    if (app->toastTimer != nullptr) lv_timer_delete(app->toastTimer);
    app->toastTimer = nullptr;
    forgetWidgets(app);
    lv_obj_clean(app->container);
    // Only the article uses the page buttons
    system_bars_set_page_buttons_visible(false);
    system_bars_set_page_button_callbacks(nullptr, nullptr, nullptr);
    switch (app->view) {
        case View::Headlines: renderHeadlines(app); break;
        case View::Article: renderArticle(app); break;
        case View::Feeds: renderFeeds(app); break;
        case View::Catalog: renderCatalog(app); break;
        case View::Form: renderForm(app); break;
    }
    if (!app->toast.empty()) showToast(app);
}

void createWidgets(lv_obj_t* parent, void* userData) {
    auto* app = static_cast<App*>(userData);
    lv_obj_set_scrollable(parent, false);
    // Dialogs are added to the parent, so views are built in a container that can be emptied
    app->container = lv_obj_create(parent);
    lv_obj_remove_style_all(app->container);
    lv_obj_set_size(app->container, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(app->container, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(app->container, false);
    app->dialogOpen = false;
    render(app);
}

void destroyWidgets(void* userData) {
    auto* app = static_cast<App*>(userData);
    if (app->view == View::Form) readForm(app);
    if (app->toastTimer != nullptr) lv_timer_delete(app->toastTimer);
    app->toastTimer = nullptr;
    forgetWidgets(app);
    app->container = nullptr;
}
