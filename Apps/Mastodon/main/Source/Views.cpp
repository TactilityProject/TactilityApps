// SPDX-License-Identifier: GPL-3.0-or-later
#include "App.h"
#include "Text.h"

#include <AppLocalisation.h>
#include <Image.h>

#include <app/event.h>
#include <lvgl/fonts.h>
#include <lvgl/grid_navigation.h>
#include <lvgl/lvgl.h>
#include <lvgl/widgets/list.h>
#include <lvgl/widgets/qr.h>
#include <lvgl/widgets/toolbar.h>
#include <lvgl_window_manager/window_manager.h>

#include <algorithm>

namespace mastodon {
namespace {

/** Characters of a post that a timeline row shows */
constexpr size_t PREVIEW_LENGTH = 240;
/** A paragraph of a post is split into focusable parts of about this size, so that keys can scroll through it */
constexpr size_t PART_LENGTH = 200;
constexpr int32_t PADDING = 6;

App* appOf(lv_event_t* event) {
    return static_cast<App*>(lv_event_get_user_data(event));
}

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

template <StatusList kind>
void onRowClicked(lv_event_t* event) {
    auto* app = appOf(event);
    const auto& statuses = statusList(app, kind);
    const int32_t index = valueOf(event);
    if (index < 0 || static_cast<size_t>(index) >= statuses.size()) return;
    pushAction(app, ActionType::Open, static_cast<int32_t>(kind), statuses[static_cast<size_t>(index)].cursorId);
}

lv_event_cb_t rowClick(StatusList kind) {
    switch (kind) {
        case StatusList::Timeline: return onRowClicked<StatusList::Timeline>;
        case StatusList::Pinned: return onRowClicked<StatusList::Pinned>;
        case StatusList::Profile: return onRowClicked<StatusList::Profile>;
        case StatusList::Search: return onRowClicked<StatusList::Search>;
    }
    return onRowClicked<StatusList::Timeline>;
}

void onEscape(lv_event_t* event) {
    if (lv_event_get_key(event) == LV_KEY_ESC) pushAction(appOf(event), ActionType::Back);
}

void onClose(lv_event_t* event) {
    app_event_emit_close(appOf(event)->appInstanceId);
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

/** A scrolling column below the toolbar */
lv_obj_t* createPage(App* app) {
    auto* page = lv_obj_create(app->container);
    lv_obj_remove_style_all(page);
    lv_obj_set_width(page, LV_PCT(100));
    lv_obj_set_flex_grow(page, 1);
    lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(page, PADDING, 0);
    lv_obj_set_style_pad_row(page, PADDING, 0);
    lv_obj_set_scroll_dir(page, LV_DIR_VER);
    return page;
}

lv_obj_t* createRow(lv_obj_t* parent) {
    auto* row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(row, PADDING, 0);
    lv_obj_set_scrollable(row, false);
    return row;
}

lv_obj_t* createToolbar(App* app, const char* title, bool back) {
    auto* toolbar = window_manager_toolbar_create(app->container, app->appInstanceId, title);
    if (back) {
        lvgl_toolbar_set_nav_action(toolbar, LV_SYMBOL_LEFT, onClicked<ActionType::Back>, app);
    } else {
        lvgl_toolbar_set_nav_action(toolbar, LV_SYMBOL_CLOSE, onClose, app);
    }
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

lv_obj_t* createInput(App* app, lv_obj_t* parent, const char* value, const char* placeholder, uint32_t maxLength,
                      bool oneLine) {
    auto* input = lv_textarea_create(parent);
    lv_textarea_set_one_line(input, oneLine);
    lv_textarea_set_max_length(input, maxLength);
    lv_textarea_set_placeholder_text(input, placeholder);
    lv_textarea_set_text(input, value);
    lv_obj_set_width(input, LV_PCT(100));
    lv_obj_add_event_cb(input, onEscape, LV_EVENT_KEY, app);
    return input;
}

void createNotice(App* app, lv_obj_t* parent) {
    app->noticeLabel = createLabel(parent, "");
    lv_obj_set_style_text_color(app->noticeLabel, lv_palette_main(LV_PALETTE_RED), LV_STATE_USER_1);
    updateNotice(app);
}

const char* busyText(Operation operation) {
    switch (operation) {
        case Operation::Register: return tr("Contacting the server...");
        case Operation::Exchange: return tr("Signing in...");
        case Operation::Verify: return tr("Checking the account...");
        case Operation::Public:
        case Operation::Home: return tr("Loading...");
        case Operation::Post: return tr("Sending...");
        case Operation::Favourite:
        case Operation::Boost: return tr("Updating...");
        case Operation::Revoke: return tr("Signing out...");
        case Operation::Search: return tr("Searching...");
        case Operation::Profile:
        case Operation::ProfileStatuses:
        case Operation::Relationship: return tr("Loading...");
        case Operation::Follow:
        case Operation::Unfollow:
        case Operation::Mute:
        case Operation::Unmute:
        case Operation::Block:
        case Operation::Unblock:
        case Operation::Pin:
        case Operation::Unpin: return tr("Updating...");
        case Operation::Vote: return tr("Voting...");
        case Operation::Upload: return tr("Uploading photo...");
    }
    return "";
}

bool signedIn(const App* app) {
    return !app->credentials.token.empty();
}

/** Whether a post has a content warning or a filter that hides its text */
bool concealed(const Status& status) {
    return !status.spoiler.empty() || status.filtered;
}

/** Only the post open in the detail view can be revealed */
bool hidden(const App* app, const Status& status) {
    return concealed(status) && !app->revealed;
}

/** A text after an icon */
std::string iconText(const char* symbol, const char* text) {
    return std::string(symbol) + " " + text;
}

/** The name of a visibility of the API */
const char* visibilityText(const std::string& visibility) {
    if (visibility == "public") return tr("public");
    if (visibility == "unlisted") return tr("unlisted");
    if (visibility == "private") return tr("followers only");
    if (visibility == "direct") return tr("mentioned people only");
    return visibility.c_str();
}

std::string warning(const Status& status) {
    if (!status.spoiler.empty()) return status.spoiler;
    return status.filterTitle.empty() ? tr("Filtered") : format(tr("Filtered: %s"), status.filterTitle.c_str());
}

std::string author(const Status& status) {
    return (status.displayName.empty() ? status.account : status.displayName) + " @" + status.account;
}

/** "2024-05-01T12:34:56.000Z" becomes "2024-05-01 12:34" (UTC) */
std::string date(const std::string& iso) {
    if (iso.size() < 16 || iso[10] != 'T') return iso;
    return iso.substr(0, 10) + " " + iso.substr(11, 5) + " UTC";
}

/** Shortens at a character boundary */
std::string preview(const std::string& text, size_t length) {
    if (text.size() <= length) return text;
    size_t end = length;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) --end;
    return text.substr(0, end) + "...";
}

std::string badges(const Status& status) {
    std::string text;
    auto add = [&](const std::string& badge) {
        if (!text.empty()) text += "  ";
        text += badge;
    };
    if (status.visibility != "public") add(visibilityText(status.visibility));
    if (status.pinned) add(tr("Pinned"));
    if (status.favourited) add(iconText(LV_SYMBOL_OK, tr("Favourited")));
    if (status.reblogged) add(iconText(LV_SYMBOL_LOOP, tr("Boosted")));
    if (status.hasMedia) add(iconText(LV_SYMBOL_IMAGE, tr("Media")));
    if (status.hasPoll) add(iconText(LV_SYMBOL_LIST, tr("Poll")));
    return text;
}

void renderSignIn(App* app) {
    createToolbar(app, "Mastodon", false);
    auto* page = createPage(app);
    createLabel(page, tr("Server"));
    app->serverField = createInput(app, page, app->serverInput.c_str(), "mastodon.social", 253, true);
    lv_obj_add_event_cb(app->serverField, onClicked<ActionType::StartSignIn>, LV_EVENT_READY, app);
    createNotice(app, page);
    // One under the other: side by side, the labels don't fit narrow screens
    lv_obj_set_width(createButton(app, page, tr("Sign in"), onClicked<ActionType::StartSignIn>), LV_PCT(100));
    lv_obj_set_width(createButton(app, page, tr("Browse public posts"), onClicked<ActionType::BrowsePublic>), LV_PCT(100));
    createLabel(page,
        tr("To sign in, scan a QR code with a phone and allow access there. "
           "The access token is stored unencrypted on this device: anyone who can read its storage can use "
           "your account until you sign out."), true);
}

void renderAuthorize(App* app) {
    createToolbar(app, tr("Sign in"), true);
    auto* page = createPage(app);
    const bool local = !app->redirectUri.empty();
    if (local) {
        createLabel(page, format(tr("Scan the code with a phone on the same Wi-Fi as this device. Sign in to %s "
                                    "and allow access: this device then signs in by itself."),
                                 host(app->pending.origin).c_str()).c_str(), true);
    } else {
        if (!app->codeReason.empty()) createLabel(page, app->codeReason.c_str(), true);
        createLabel(page, format(tr("Scan the code, sign in to %s and allow access. Then type the authorization "
                                    "code that it shows."), host(app->pending.origin).c_str()).c_str(), true);
    }

    auto* display = lv_display_get_default();
    int32_t side = 200;
    if (display != nullptr) {
        side = std::min(lv_display_get_horizontal_resolution(display), lv_display_get_vertical_resolution(display)) -
               4 * PADDING;
    }
    auto* qr = lvgl_qr_create(page);
    // The code is drawn centered in the view
    lv_obj_set_size(qr, LV_PCT(100), side);
    if (lvgl_qr_set_data(qr, app->authUrl.c_str()) != ERROR_NONE) {
        lv_obj_delete(qr);
        createLabel(page, tr("The address doesn't fit in a QR code. Open it on another device instead:"));
    } else if (lvgl_qr_get_min_size(qr) > side) {
        lv_obj_delete(qr);
        createLabel(page, tr("The QR code is too large for this screen. Open the address on another device instead:"));
    }
    createLabel(page, app->authUrl.c_str(), true);

    if (local) {
        createNotice(app, page);
        if (!app->busy) createLabel(page, tr("Waiting for your phone..."));
        auto* button = createButton(app, page, tr("Type a code instead"), onClicked<ActionType::UseCode>);
        lv_obj_set_width(button, LV_PCT(100));
        return;
    }
    createLabel(page, tr("Authorization code"));
    app->codeField = createInput(app, page, app->codeInput.c_str(), tr("Code"), 128, true);
    lv_obj_add_event_cb(app->codeField, onClicked<ActionType::SubmitCode>, LV_EVENT_READY, app);
    createNotice(app, page);
    lv_obj_set_width(createButton(app, page, tr("Continue"), onClicked<ActionType::SubmitCode>), LV_PCT(100));
}

void hideNewPosts(App* app) {
    app->newPosts = false;
    if (app->newPostsButton != nullptr) lv_obj_set_hidden(app->newPostsButton, true);
}

/** Remembers the topmost visible post, and drops the pop-up once the newest post is reached */
void onTimelineScrolled(lv_event_t* event) {
    auto* app = appOf(event);
    auto* list = app->timelineList;
    if (list == nullptr) return;
    lv_area_t view;
    lv_obj_get_coords(list, &view);
    const auto children = static_cast<int32_t>(lv_obj_get_child_count(list));
    const int32_t first = app->newerAvailable ? 1 : 0;
    for (size_t i = 0; i < app->renderedIds.size() && first + static_cast<int32_t>(i) < children; i++) {
        lv_area_t row;
        lv_obj_get_coords(lv_obj_get_child(list, first + static_cast<int32_t>(i)), &row);
        if (row.y2 <= view.y1) continue;
        app->anchor = app->renderedIds[i];
        app->anchorOffset = view.y1 - row.y1;
        if (app->seen.empty() || isNewerId(app->anchor, app->seen)) app->seen = app->anchor;
        break;
    }
    if (app->newPosts && !app->newerAvailable && lv_obj_get_scroll_y(list) <= LV_DPX(4)) hideNewPosts(app);
}

void onTimelineScrollEnd(lv_event_t* event) {
    auto* app = appOf(event);
    if (app->anchor == app->reportedAnchor && app->seen == app->reportedSeen) return;
    app->reportedAnchor = app->anchor;
    app->reportedSeen = app->seen;
    pushAction(app, ActionType::PositionChanged);
}

void onNewPostsClicked(lv_event_t* event) {
    auto* app = appOf(event);
    if (app->newerAvailable) {
        // The newest posts aren't loaded yet
        pushAction(app, ActionType::JumpToNewest);
        return;
    }
    auto* list = app->timelineList;
    if (list == nullptr || lv_obj_get_child_count(list) == 0) return;
    app->focusedRow = 0;
    lv_group_focus_obj(lv_obj_get_child(list, 0));
    hideNewPosts(app);
    lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
    if (!app->renderedIds.empty()) {
        app->anchor = app->renderedIds.front();
        app->anchorOffset = 0;
        app->seen = app->anchor;
        app->reportedAnchor = app->anchor;
        app->reportedSeen = app->seen;
        pushAction(app, ActionType::PositionChanged);
    }
}

void onRowFocused(lv_event_t* event) {
    appOf(event)->focusedRow = valueOf(event);
}

void onAuthorClicked(lv_event_t* event) {
    auto* app = appOf(event);
    pushAction(app, ActionType::OpenProfile, 0, app->opened.accountId);
}

void onFoundAccountClicked(lv_event_t* event) {
    auto* app = appOf(event);
    const int32_t index = valueOf(event);
    if (index < 0 || static_cast<size_t>(index) >= app->search.accounts.size()) return;
    pushAction(app, ActionType::OpenProfile, 0, app->search.accounts[static_cast<size_t>(index)].id);
}

void onVoteClicked(lv_event_t* event) {
    pushAction(appOf(event), ActionType::Vote, valueOf(event));
}

void addPictureSlot(App* app, lv_obj_t* holder, lv_obj_t* label, PictureRequest request) {
    PictureSlot slot;
    slot.holder = holder;
    slot.label = label;
    slot.request = std::move(request);
    app->slots.push_back(std::move(slot));
}

/**
 * A profile picture with a column for text to the right of it. The square is there without a picture too, so that
 * nothing moves when one arrives.
 * @return the column
 */
lv_obj_t* createAuthor(App* app, lv_obj_t* parent, const std::string& url, int32_t size) {
    auto* row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, LV_DPX(6), 0);
    lv_obj_set_scrollable(row, false);
    lv_obj_set_clickable(row, false);

    auto* holder = lv_obj_create(row);
    lv_obj_remove_style_all(holder);
    lv_obj_set_size(holder, size, size);
    lv_obj_set_scrollable(holder, false);
    lv_obj_set_clickable(holder, false);
    if (!url.empty()) {
        const auto side = static_cast<uint32_t>(size);
        addPictureSlot(app, holder, nullptr, { url, side, side, true });
    }

    auto* column = lv_obj_create(row);
    lv_obj_remove_style_all(column);
    lv_obj_set_height(column, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(column, 1);
    lv_obj_set_flex_flow(column, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(column, false);
    lv_obj_set_clickable(column, false);
    return column;
}

lv_obj_t* addStatusRow(App* app, lv_obj_t* list, const Status& status, StatusList kind, int32_t index) {
    const int32_t lineHeight = lv_font_get_line_height(lvgl_get_text_font(FONT_SIZE_DEFAULT));
    auto* row = lvgl_list_add_button(list, nullptr, nullptr);
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
    setValue(row, index);
    lv_obj_add_event_cb(row, rowClick(kind), LV_EVENT_SHORT_CLICKED, app);
    if (kind == StatusList::Timeline) lv_obj_add_event_cb(row, onRowFocused, LV_EVENT_FOCUSED, app);
    lv_obj_add_event_cb(row, onEscape, LV_EVENT_KEY, app);

    auto* byline = createAuthor(app, row, status.avatarUrl, LV_DPX(28));
    if (!status.boostedBy.empty()) {
        createSingleLine(byline, iconText(LV_SYMBOL_LOOP, format(tr("%s boosted"), status.boostedBy.c_str()).c_str()).c_str(), true);
    }
    createSingleLine(byline, author(status).c_str(), true);
    // Rows keep their warnings even when the open post was revealed
    const std::string text = concealed(status) ? LV_SYMBOL_WARNING " " + warning(status)
                                                : preview(status.content, PREVIEW_LENGTH);
    auto* body = createLabel(row, text.empty() ? tr("(no text)") : text.c_str());
    lv_label_set_long_mode(body, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(body, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(body, lineHeight * 4, 0);
    const std::string meta = badges(status);
    if (!meta.empty()) createSingleLine(row, meta.c_str(), true);
    return row;
}

void renderTimeline(App* app) {
    std::string title = !signedIn(app) ? host(app->credentials.origin) : (app->feed == Feed::Home ? tr("Home") : tr("Public"));
    auto* toolbar = createToolbar(app, title.c_str(), false);
    if (signedIn(app)) {
        addAction(app, toolbar, app->feed == Feed::Home ? tr("Public") : tr("Home"), onClicked<ActionType::SwitchFeed>);
        addAction(app, toolbar, tr("Find"), onClicked<ActionType::ShowSearch>);
        addAction(app, toolbar, LV_SYMBOL_EDIT, onClicked<ActionType::NewPost>);
        addAction(app, toolbar, LV_SYMBOL_REFRESH, onClicked<ActionType::Refresh>);
        addAction(app, toolbar, LV_SYMBOL_SETTINGS, onClicked<ActionType::ShowSettings>);
    } else {
        addAction(app, toolbar, LV_SYMBOL_REFRESH, onClicked<ActionType::Refresh>);
        addAction(app, toolbar, tr("Sign in"), onClicked<ActionType::ShowSignIn>);
    }

    createNotice(app, app->container);
    lv_obj_set_style_pad_hor(app->noticeLabel, PADDING, 0);

    if (app->statuses.empty()) {
        auto* page = createPage(app);
        lv_obj_set_flex_align(page, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        // A page of hidden posts only has the older posts behind it
        auto* label = createLabel(page, app->busy || app->moreAvailable ? "" : tr("No posts to show"));
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
        if (app->moreAvailable && !app->reachedLimit) {
            createButton(app, page, iconText(LV_SYMBOL_DOWN, tr("Load older posts")).c_str(), onClicked<ActionType::LoadMore>);
        }
        createButton(app, page, tr("Refresh"), onClicked<ActionType::Refresh>);
        return;
    }

    const bool home = signedIn(app) && app->feed == Feed::Home;
    // Holds the list and the pop-up that floats over it
    auto* area = lv_obj_create(app->container);
    lv_obj_remove_style_all(area);
    lv_obj_set_width(area, LV_PCT(100));
    lv_obj_set_flex_grow(area, 1);
    lv_obj_set_scrollable(area, false);
    // Created before the rows, so that keys reach it without going through them
    lv_obj_t* pill = nullptr;
    if (home && app->newPosts) {
        pill = createButton(app, area, (std::string(tr("New posts")) + " " LV_SYMBOL_UP).c_str(), onNewPostsClicked);
        lv_obj_align(pill, LV_ALIGN_TOP_MID, 0, LV_DPX(6));
        app->newPostsButton = pill;
    }
    auto* list = lvgl_list_create(area);
    lv_obj_set_size(list, LV_PCT(100), LV_PCT(100));
    if (pill != nullptr) lv_obj_move_foreground(pill);
    if (home && app->newerAvailable) {
        auto* row = lvgl_list_add_button(list, LV_SYMBOL_UP, tr("Load newer posts"));
        setValue(row, 0);
        lv_obj_add_event_cb(row, onClicked<ActionType::LoadNewer>, LV_EVENT_SHORT_CLICKED, app);
        lv_obj_add_event_cb(row, onEscape, LV_EVENT_KEY, app);
    }
    const auto count = static_cast<int32_t>(app->statuses.size());
    const int32_t focus = std::clamp<int32_t>(app->focusedRow, 0, count);
    lv_obj_t* focused = nullptr;
    for (int32_t i = 0; i < count; i++) {
        auto* row = addStatusRow(app, list, app->statuses[static_cast<size_t>(i)], StatusList::Timeline, i);
        if (i == focus) focused = row;
    }
    if (app->moreAvailable && !app->reachedLimit) {
        auto* row = lvgl_list_add_button(list, LV_SYMBOL_DOWN, tr("Load older posts"));
        setValue(row, count);
        lv_obj_add_event_cb(row, onClicked<ActionType::LoadMore>, LV_EVENT_SHORT_CLICKED, app);
        lv_obj_add_event_cb(row, onRowFocused, LV_EVENT_FOCUSED, app);
        lv_obj_add_event_cb(row, onEscape, LV_EVENT_KEY, app);
        if (focus == count) focused = row;
    } else if (app->reachedLimit) {
        lvgl_list_add_text(list, tr("Refresh to start again from the newest posts"));
    }
    lvgl_list_hide_last_divider(list);
    if (focused != nullptr) {
        lv_group_focus_obj(focused);
        lv_obj_update_layout(list);
        lv_obj_scroll_to_view(focused, LV_ANIM_OFF);
    }
    if (!home) return;
    app->renderedIds.clear();
    for (const auto& status : app->statuses) app->renderedIds.push_back(status.cursorId);
    const auto anchor = std::find(app->renderedIds.begin(), app->renderedIds.end(), app->anchor);
    lv_obj_update_layout(list);
    if (anchor != app->renderedIds.end()) {
        auto* row = lv_obj_get_child(list, static_cast<int32_t>(anchor - app->renderedIds.begin()) +
                                           (app->newerAvailable ? 1 : 0));
        lv_area_t view, coords;
        lv_obj_get_coords(list, &view);
        lv_obj_get_coords(row, &coords);
        lv_obj_scroll_by_bounded(list, 0, view.y1 - coords.y1 - app->anchorOffset, LV_ANIM_OFF);
    } else {
        lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
    }
    // Attached after the position is restored, so that building the list doesn't change it
    app->timelineList = list;
    lv_obj_add_event_cb(list, onTimelineScrolled, LV_EVENT_SCROLL, app);
    lv_obj_add_event_cb(list, onTimelineScrollEnd, LV_EVENT_SCROLL_END, app);
}

/** A focusable part of a post: moving the focus scrolls to it */
void createPart(lv_obj_t* parent, const std::string& text) {
    auto* label = createLabel(parent, text.c_str());
    lv_obj_set_scroll_on_focus(label, true);
    lv_group_t* group = lv_group_get_default();
    if (group != nullptr) lv_group_add_obj(group, label);
}

void createContent(lv_obj_t* parent, const std::string& content) {
    size_t start = 0;
    while (start <= content.size()) {
        size_t end = content.find('\n', start);
        if (end == std::string::npos) end = content.size();
        std::string paragraph = content.substr(start, end - start);
        while (paragraph.size() > PART_LENGTH * 3 / 2) {
            size_t cut = paragraph.rfind(' ', PART_LENGTH);
            if (cut == std::string::npos || cut == 0) cut = PART_LENGTH;
            while (cut > 0 && (static_cast<unsigned char>(paragraph[cut]) & 0xc0) == 0x80) --cut;
            if (cut == 0) break;
            createPart(parent, paragraph.substr(0, cut));
            paragraph.erase(0, paragraph[cut] == ' ' ? cut + 1 : cut);
        }
        if (!paragraph.empty()) createPart(parent, paragraph);
        start = end + 1;
    }
}

/** The options of a poll: buttons to vote while it is open, else the votes. Returns the widget to focus. */
lv_obj_t* renderPoll(App* app, lv_obj_t* page, const Poll& poll) {
    if (signedIn(app) && !poll.voted && !poll.expired) {
        createLabel(page, poll.multiple ? tr("Choose one or more options:") : tr("Choose an option:"), true);
        auto* options = createRow(page);
        lv_obj_t* focus = nullptr;
        for (size_t i = 0; i < poll.options.size(); i++) {
            const bool chosen = (app->voteSelection & (1u << i)) != 0;
            const std::string text = std::string(chosen ? "[x] " : "[ ] ") + poll.options[i].title;
            auto* button = createButton(app, options, text.c_str(), onVoteClicked);
            setValue(button, static_cast<int32_t>(i));
            if (static_cast<int32_t>(i) == app->voteFocus) focus = button;
        }
        lvgl_grid_navigation_add(options);
        auto* submit = createButton(app, page, tr("Vote"), onClicked<ActionType::SubmitVote>);
        lv_obj_set_width(submit, LV_PCT(100));
        if (app->voteSelection != 0) focus = submit;
        return focus;
    }
    uint32_t total = 0;
    for (const auto& option : poll.options) total += option.votes;
    if (poll.expired) createLabel(page, tr("Poll closed"), true);
    else if (!signedIn(app)) createLabel(page, tr("Sign in to vote in this poll. Results so far:"), true);
    else createLabel(page, tr("Poll results"), true);
    for (size_t i = 0; i < poll.options.size(); i++) {
        const auto& option = poll.options[i];
        const uint32_t percent = total == 0 ? 0 : option.votes * 100 / total;
        const bool own = std::find(poll.ownVotes.begin(), poll.ownVotes.end(), static_cast<uint32_t>(i)) !=
                         poll.ownVotes.end();
        std::string text = option.title + ": " + std::to_string(option.votes) + " (" + std::to_string(percent) + "%)";
        if (own) text += std::string(" ") + tr("(your vote)");
        createLabel(page, text.c_str());
    }
    return nullptr;
}

void renderMedia(App* app, lv_obj_t* page, const Status& status) {
    if (!status.hasMedia) return;
    if (!mediaAllowed(status, app->revealed, app->mediaRevealed)) {
        auto* button = createButton(app, page, iconText(LV_SYMBOL_IMAGE, tr("Show media")).c_str(), onClicked<ActionType::ShowMedia>);
        lv_obj_set_width(button, LV_PCT(100));
        return;
    }
    auto* display = lv_display_get_default();
    if (display == nullptr) return;
    // Leaves room for the padding of the page and its scrollbar
    const auto maxWidth =
        static_cast<uint32_t>(std::max<int32_t>(lv_display_get_horizontal_resolution(display) - 4 * PADDING, 1));
    const auto maxHeight =
        static_cast<uint32_t>(std::max<int32_t>(lv_display_get_vertical_resolution(display) * 3 / 4, 1));
    for (const auto& attachment : status.media) {
        if (attachment.type == "audio") {
            createLabel(page, iconText(LV_SYMBOL_AUDIO, tr("Audio, which this app doesn't play.")).c_str(), true);
        } else if (attachment.type == "video" || attachment.type == "gifv") {
            createLabel(page, iconText(LV_SYMBOL_VIDEO, tr("Video. Only its preview is shown.")).c_str(), true);
        }
        if (!attachment.previewUrl.empty()) {
            auto* holder = lv_obj_create(page);
            lv_obj_remove_style_all(holder);
            lv_obj_set_scrollable(holder, false);
            if (attachment.width > 0 && attachment.height > 0) {
                uint32_t width = 0;
                uint32_t height = 0;
                fitPicture(attachment.width, attachment.height, maxWidth, maxHeight, width, height);
                lv_obj_set_size(holder, static_cast<int32_t>(width), static_cast<int32_t>(height));
            } else {
                lv_obj_set_size(holder, LV_PCT(100), LV_SIZE_CONTENT);
            }
            auto* label = createLabel(holder, tr("Loading picture..."), true);
            lv_obj_set_scroll_on_focus(holder, true);
            lv_group_t* group = lv_group_get_default();
            if (group != nullptr) lv_group_add_obj(group, holder);
            addPictureSlot(app, holder, label, { attachment.previewUrl, maxWidth, maxHeight, false });
        }
        if (!attachment.description.empty()) createContent(page, format(tr("Description: %s"), attachment.description.c_str()));
    }
}

void renderDetail(App* app) {
    createToolbar(app, tr("Post"), true);
    auto* page = createPage(app);
    if (app->opened.id.empty()) return;
    const Status& status = app->opened;

    if (!status.boostedBy.empty()) {
        createLabel(page, iconText(LV_SYMBOL_LOOP, format(tr("Boosted by %s"), status.boostedBy.c_str()).c_str()).c_str(), true);
    }
    auto* byline = createAuthor(app, page, status.avatarUrl, LV_DPX(40));
    createLabel(byline, status.displayName.empty() ? status.account.c_str() : status.displayName.c_str());
    createLabel(byline, ("@" + status.account).c_str(), true);
    createLabel(page, (date(status.createdAt) + "  " + visibilityText(status.visibility)).c_str(), true);

    createNotice(app, page);
    if (signedIn(app)) {
        auto* actions = createRow(page);
        createButton(app, actions, iconText(LV_SYMBOL_EDIT, tr("Reply")).c_str(), onClicked<ActionType::Reply>);
        createButton(app, actions, (status.favourited ? iconText(LV_SYMBOL_CLOSE, tr("Unfavourite"))
                                                       : iconText(LV_SYMBOL_OK, tr("Favourite"))).c_str(),
                     onClicked<ActionType::Favourite>);
        if (canBoost(status)) {
            createButton(app, actions, (status.reblogged ? iconText(LV_SYMBOL_CLOSE, tr("Unboost"))
                                                          : iconText(LV_SYMBOL_LOOP, tr("Boost"))).c_str(),
                         onClicked<ActionType::Boost>);
        }
        if (!status.accountId.empty() && status.accountId != app->account.id) {
            createButton(app, actions, tr("Profile"), onAuthorClicked);
        }
        if (!status.accountId.empty() && status.accountId == app->account.id) {
            createButton(app, actions, status.pinned ? tr("Unpin") : tr("Pin"),
                         status.pinned ? onClicked<ActionType::Unpin> : onClicked<ActionType::Pin>);
        }
    }

    if (!status.spoiler.empty() || status.filtered) {
        auto* cw = createLabel(page, (LV_SYMBOL_WARNING " " + warning(status)).c_str());
        lv_obj_set_style_text_color(cw, lv_palette_main(LV_PALETTE_ORANGE), 0);
        createButton(app, page, app->revealed ? tr("Hide post") : tr("Show post"), onClicked<ActionType::Reveal>);
    }
    if (!hidden(app, status)) {
        createContent(page, status.content.empty() ? std::string(tr("(no text)")) : status.content);
    }
    if (status.truncated) createLabel(page, tr("Part of this post was too long to show."), true);
    if (!hidden(app, status)) renderMedia(app, page, status);
    lv_obj_t* focus = nullptr;
    if (status.hasPoll && !hidden(app, status)) focus = renderPoll(app, page, status.poll);
    if (focus != nullptr) lv_group_focus_obj(focus);
}

void updateCounter(App* app) {
    if (app->counter == nullptr || app->textField == nullptr) return;
    // Characters as the server counts them, roughly: it counts links as 23
    size_t characters = 0;
    for (const char* c = lv_textarea_get_text(app->textField); *c != '\0'; ++c) {
        if ((static_cast<unsigned char>(*c) & 0xc0) != 0x80) characters++;
    }
    lv_label_set_text_fmt(app->counter, "%u / %u", static_cast<unsigned>(characters),
                          static_cast<unsigned>(MAX_POST_LENGTH));
}

void onTextChanged(lv_event_t* event) {
    updateCounter(appOf(event));
}

void onRemovePhotoClicked(lv_event_t* event) {
    pushAction(appOf(event), ActionType::RemovePhoto, valueOf(event));
}

void renderCompose(App* app) {
    const bool reply = !app->replyToId.empty();
    createToolbar(app, reply ? tr("Reply") : tr("New post"), true);
    auto* page = createPage(app);
    if (reply) {
        createLabel(page, format(tr("To @%s, visibility: %s"), app->replyToAccount.c_str(),
                                 visibilityText(app->draftVisibility)).c_str(), true);
    } else {
        createLabel(page, tr("Visible to: your account's default"), true);
    }
    app->spoilerField = createInput(app, page, app->draftSpoiler.c_str(), tr("Content warning (optional)"), 100, true);
    app->textField = createInput(app, page, app->draftText.c_str(), tr("What's on your mind?"), MAX_POST_LENGTH, false);
    lv_obj_set_height(app->textField, lv_font_get_line_height(lvgl_get_text_font(FONT_SIZE_DEFAULT)) * 4 + 2 * PADDING);
    lv_obj_add_event_cb(app->textField, onTextChanged, LV_EVENT_VALUE_CHANGED, app);
    app->counter = createLabel(page, "", true);
    updateCounter(app);
    for (size_t i = 0; i < app->draftPhotos.size(); i++) {
        const auto& photo = app->draftPhotos[i];
        const std::string name = photo.path.substr(photo.path.find_last_of('/') + 1);
        createSingleLine(page, (LV_SYMBOL_IMAGE " " + name).c_str(), true);
        app->descriptionFields.push_back(
            createInput(app, page, photo.description.c_str(), tr("Describe this photo (optional)"), 1000, true));
        auto* remove = createButton(app, page, iconText(LV_SYMBOL_CLOSE, tr("Remove photo")).c_str(), onRemovePhotoClicked);
        setValue(remove, static_cast<int32_t>(photo.id));
        lv_obj_set_width(remove, LV_PCT(100));
    }
    if (app->draftPhotos.size() < MAX_POST_PHOTOS) {
        lv_obj_set_width(createButton(app, page, iconText(LV_SYMBOL_IMAGE, tr("Add photo")).c_str(), onClicked<ActionType::AddPhoto>),
                         LV_PCT(100));
    }
    createNotice(app, page);
    lv_obj_set_width(createButton(app, page, iconText(LV_SYMBOL_UPLOAD, tr("Send")).c_str(), onClicked<ActionType::Send>), LV_PCT(100));
    lv_group_focus_obj(app->textField);
}

void renderSettings(App* app) {
    createToolbar(app, tr("Settings"), true);
    auto* page = createPage(app);
    if (signedIn(app)) {
        createLabel(page, format(tr("Signed in as @%s on %s"), app->account.acct.c_str(),
                                 host(app->credentials.origin).c_str()).c_str(), true);
    }
    if (signedIn(app)) {
        lv_obj_set_width(createButton(app, page, tr("My profile"), onClicked<ActionType::ShowOwnProfile>), LV_PCT(100));
    }
    createNotice(app, page);
    lv_obj_set_width(createButton(app, page, iconText(LV_SYMBOL_POWER, tr("Sign out")).c_str(), onClicked<ActionType::AskSignOut>), LV_PCT(100));
}

void renderSearch(App* app) {
    createToolbar(app, tr("Search"), true);
    auto* page = createPage(app);
    app->searchField = createInput(app, page, app->searchInput.c_str(), tr("Name, @account or text"), MAX_SEARCH_QUERY,
                                   true);
    lv_obj_add_event_cb(app->searchField, onClicked<ActionType::RunSearch>, LV_EVENT_READY, app);
    lv_group_focus_obj(app->searchField);
    createNotice(app, page);
    lv_obj_set_width(createButton(app, page, tr("Search"), onClicked<ActionType::RunSearch>), LV_PCT(100));
    if (app->searched && app->search.accounts.empty() && app->search.statuses.empty()) {
        createLabel(page, tr("Nothing found"));
    }
    if (!app->search.accounts.empty()) {
        createLabel(page, tr("Accounts"), true);
        auto* list = lvgl_list_create(page);
        lv_obj_set_width(list, LV_PCT(100));
        for (size_t i = 0; i < app->search.accounts.size(); i++) {
            const auto& profile = app->search.accounts[i];
            auto* row = lvgl_list_add_button(list, nullptr, nullptr);
            setValue(row, static_cast<int32_t>(i));
            lv_obj_add_event_cb(row, onFoundAccountClicked, LV_EVENT_SHORT_CLICKED, app);
            lv_obj_add_event_cb(row, onEscape, LV_EVENT_KEY, app);
            auto* names = createAuthor(app, row, profile.avatarUrl, LV_DPX(28));
            createSingleLine(names, (profile.displayName.empty() ? profile.acct : profile.displayName).c_str());
            createSingleLine(names, ("@" + profile.acct).c_str(), true);
        }
        lvgl_list_hide_last_divider(list);
    }
    if (!app->search.statuses.empty()) {
        createLabel(page, tr("Posts"), true);
        auto* list = lvgl_list_create(page);
        lv_obj_set_width(list, LV_PCT(100));
        for (size_t i = 0; i < app->search.statuses.size(); i++) {
            addStatusRow(app, list, app->search.statuses[i], StatusList::Search, static_cast<int32_t>(i));
        }
        lvgl_list_hide_last_divider(list);
    }
}

/** What the relationship with the account is, as words, empty when there is nothing to say */
std::string relationshipText(const Relationship& relationship) {
    std::string text;
    auto add = [&](const char* word) {
        if (!text.empty()) text += "  ";
        text += word;
    };
    if (relationship.followedBy) add(tr("Follows you"));
    if (relationship.blockedBy) add(tr("Blocks you"));
    if (relationship.following) add(tr("Following"));
    if (relationship.requested) add(tr("Requested"));
    if (relationship.muting) add(tr("Muted"));
    if (relationship.blocking) add(tr("Blocked"));
    return text;
}

void renderProfile(App* app) {
    const bool own = app->profileId == app->account.id;
    const std::string title = !app->profileLoaded ? std::string(tr("Profile"))
                              : app->profile.displayName.empty() ? app->profile.acct : app->profile.displayName;
    createToolbar(app, title.c_str(), true);
    auto* page = createPage(app);
    createNotice(app, page);
    if (app->profileLoaded) {
        auto* names = createAuthor(app, page, app->profile.avatarUrl, LV_DPX(56));
        if (!app->profile.displayName.empty()) createLabel(names, app->profile.displayName.c_str());
        createLabel(names, ("@" + app->profile.acct).c_str(), true);
        createLabel(page, format(tr("Followers: %u, following: %u, posts: %u"),
                                 static_cast<unsigned>(app->profile.followers),
                                 static_cast<unsigned>(app->profile.following),
                                 static_cast<unsigned>(app->profile.statuses)).c_str(), true);
        if (!app->profile.note.empty()) createLabel(page, app->profile.note.c_str());
        if (!own) {
            const std::string relation = relationshipText(app->relationship);
            if (!relation.empty()) createLabel(page, relation.c_str(), true);
            auto* actions = createRow(page);
            const bool followed = app->relationship.following || app->relationship.requested;
            createButton(app, actions, followed ? tr("Unfollow") : tr("Follow"),
                         followed ? onClicked<ActionType::Unfollow> : onClicked<ActionType::Follow>);
            createButton(app, actions, app->relationship.muting ? tr("Unmute") : tr("Mute"),
                         app->relationship.muting ? onClicked<ActionType::Unmute> : onClicked<ActionType::Mute>);
            if (app->relationship.blocking) {
                createButton(app, actions, tr("Unblock"), onClicked<ActionType::Unblock>);
            } else {
                createButton(app, actions, tr("Block"), onClicked<ActionType::AskBlock>);
            }
            lvgl_grid_navigation_add(actions);
        }
    }

    if (!app->pinnedStatuses.empty()) {
        createLabel(page, tr("Pinned"), true);
        auto* list = lvgl_list_create(page);
        lv_obj_set_width(list, LV_PCT(100));
        for (size_t i = 0; i < app->pinnedStatuses.size(); i++) {
            addStatusRow(app, list, app->pinnedStatuses[i], StatusList::Pinned, static_cast<int32_t>(i));
        }
        lvgl_list_hide_last_divider(list);
    }
    if (app->profileLoaded) createLabel(page, tr("Posts"), true);
    if (!app->profileStatuses.empty()) {
        auto* list = lvgl_list_create(page);
        lv_obj_set_width(list, LV_PCT(100));
        for (size_t i = 0; i < app->profileStatuses.size(); i++) {
            addStatusRow(app, list, app->profileStatuses[i], StatusList::Profile, static_cast<int32_t>(i));
        }
        lvgl_list_hide_last_divider(list);
    } else if (app->profileLoaded) {
        createLabel(page, tr("No posts to show"));
    }
    if (app->profileMoreAvailable) {
        createButton(app, page, iconText(LV_SYMBOL_DOWN, tr("Load older posts")).c_str(), onClicked<ActionType::LoadMore>);
    }
}

/** Frees the pictures that no slot shows. Avatars stay for other views, up to a limit. */
void dropUnusedPictures(App* app) {
    constexpr size_t MAX_PICTURES = 128;
    auto& pictures = app->pictures;
    for (size_t i = pictures.size(); i-- > 0;) {
        Picture* picture = pictures[i];
        const bool used = std::any_of(app->slots.begin(), app->slots.end(),
                                      [&](const PictureSlot& slot) { return slot.request.matches(picture->request); });
        const bool keep = picture->request.avatar && picture->error == nullptr && pictures.size() <= MAX_PICTURES;
        if (used || keep) continue;
        web::freeImageMemory(picture->pixels);
        tt::deleteObject(picture);
        pictures.erase(pictures.begin() + static_cast<long>(i));
    }
}

void forgetWidgets(App* app) {
    app->slots.clear();
    app->descriptionFields.clear();
    app->noticeLabel = nullptr;
    app->serverField = nullptr;
    app->codeField = nullptr;
    app->textField = nullptr;
    app->spoilerField = nullptr;
    app->counter = nullptr;
    app->searchField = nullptr;
    app->timelineList = nullptr;
    app->newPostsButton = nullptr;
}

void onRootDeleted(lv_event_t* event) {
    auto* app = static_cast<App*>(lv_event_get_user_data(event));
    readInputs(app);
    forgetWidgets(app);
    app->container = nullptr;
    task_event_group_signal(app->eventGroup, app->mediaBit);
}

}

tt::std::vector<Status>& statusList(App* app, StatusList list) {
    switch (list) {
        case StatusList::Timeline: return app->statuses;
        case StatusList::Pinned: return app->pinnedStatuses;
        case StatusList::Profile: return app->profileStatuses;
        case StatusList::Search: return app->search.statuses;
    }
    return app->statuses;
}

void fillPictureSlots(App* app) {
    for (auto& slot : app->slots) {
        if (slot.filled) continue;
        const auto found = std::find_if(app->pictures.begin(), app->pictures.end(),
                                        [&](const Picture* picture) { return picture->request.matches(slot.request); });
        if (found == app->pictures.end()) continue;
        const Picture* picture = *found;
        slot.filled = true;
        if (picture->pixels != nullptr) {
            if (slot.label != nullptr) lv_obj_set_hidden(slot.label, true);
            auto* image = lv_image_create(slot.holder);
            lv_image_set_src(image, &picture->image);
            lv_obj_center(image);
            if (!slot.request.avatar) {
                lv_obj_set_size(slot.holder, static_cast<int32_t>(picture->image.header.w),
                                static_cast<int32_t>(picture->image.header.h));
            }
        } else if (slot.label != nullptr) {
            lv_label_set_text(slot.label, tr(picture->error));
            lv_obj_set_size(slot.holder, LV_PCT(100), LV_SIZE_CONTENT);
        }
    }
}

void freePictures(App* app) {
    app->slots.clear();
    for (Picture* picture : app->pictures) {
        web::freeImageMemory(picture->pixels);
        tt::deleteObject(picture);
    }
    app->pictures.clear();
}

void pushAction(App* app, ActionType type, int32_t value, std::string id) {
    app->actions.push_back({ type, value, std::move(id) });
    task_event_group_signal(app->eventGroup, app->actionBit);
}

void updateNotice(App* app) {
    if (app->noticeLabel == nullptr) return;
    const bool showBusy = app->notice.empty() && app->busy;
    const std::string text = showBusy ? busyText(app->busyOperation) : app->notice;
    lv_label_set_text(app->noticeLabel, text.c_str());
    lv_obj_set_hidden(app->noticeLabel, text.empty());
    if (app->noticeError && !showBusy) {
        lv_obj_add_state(app->noticeLabel, LV_STATE_USER_1);
    } else {
        lv_obj_remove_state(app->noticeLabel, LV_STATE_USER_1);
    }
}

void readInputs(App* app) {
    if (app->serverField != nullptr) app->serverInput = lv_textarea_get_text(app->serverField);
    if (app->codeField != nullptr) app->codeInput = lv_textarea_get_text(app->codeField);
    if (app->textField != nullptr) app->draftText = lv_textarea_get_text(app->textField);
    if (app->spoilerField != nullptr) app->draftSpoiler = lv_textarea_get_text(app->spoilerField);
    if (app->searchField != nullptr) app->searchInput = lv_textarea_get_text(app->searchField);
    for (size_t i = 0; i < app->descriptionFields.size() && i < app->draftPhotos.size(); i++) {
        app->draftPhotos[i].description = lv_textarea_get_text(app->descriptionFields[i]);
    }
}

void render(App* app) {
    if (app->container == nullptr) return;
    // New widgets would join the focus group of the dialog
    if (app->dialogOpen) {
        app->renderPending = true;
        return;
    }
    app->renderPending = false;
    forgetWidgets(app);
    lv_obj_clean(app->container);
    switch (app->view) {
        case View::SignIn: renderSignIn(app); break;
        case View::Authorize: renderAuthorize(app); break;
        case View::Timeline: renderTimeline(app); break;
        case View::Detail: renderDetail(app); break;
        case View::Compose: renderCompose(app); break;
        case View::Settings: renderSettings(app); break;
        case View::Search: renderSearch(app); break;
        case View::Profile: renderProfile(app); break;
    }
    dropUnusedPictures(app);
    fillPictureSlots(app);
    task_event_group_signal(app->eventGroup, app->mediaBit);
}

static void createWidgets(lv_obj_t* parent, App* app) {
    lv_obj_add_event_cb(parent, onRootDeleted, LV_EVENT_DELETE, app);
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

WindowScope::WindowScope(App* app) : window(app->window) {
    WindowContent content {};
    shown = window_manager_begin(window, &content);
    if (!shown) lvgl_lock();
    else if (content.is_new) createWidgets(content.root, app);
}

WindowScope::~WindowScope() {
    if (shown) window_manager_end(window);
    else lvgl_unlock();
}

}
