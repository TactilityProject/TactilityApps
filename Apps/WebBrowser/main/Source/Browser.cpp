#include "Browser.h"

#include <AppLocalisation.h>
#include "Forms.h"
#include "Url.h"

#include <app/event.h>
#include <app/paths.h>
#include <tactility/preferences.h>
#include <lvgl/grid_navigation.h>
#include <lvgl/fonts.h>
#include <lvgl/icons/shared.h>
#include <lvgl/lvgl.h>
#include <lvgl/theme.h>
#include <lvgl/widgets/icon_button.h>
#include <lvgl/widgets/list.h>
#include <lvgl/widgets/text_button.h>
#include <lvgl/widgets/toolbar.h>
#include <lvgl_window_manager/dialog.h>
#include <lvgl_window_manager/system_bars.h>
#include <lvgl_window_manager/window_manager.h>
#include <tactility/memory.h>

#include <sys/stat.h>

#include <cerrno>

#include <cstdlib>
#include <ctime>
#include <unistd.h>

namespace {

constexpr const char* APP_ID = "tactility.webbrowser";
constexpr const char* BLANK_URL = "about:blank";
constexpr size_t MAX_URL_INPUT = 500;
// Zoom goes from one step to MAX_ZOOM
constexpr int ZOOM_STEP = 25;
constexpr int MAX_ZOOM = 200;
constexpr int64_t WARNING_INTERVAL = 7 * 24 * 60 * 60;
// Before 2024 the clock was never set
constexpr int64_t CLOCK_SET_AFTER = 1704067200;
constexpr size_t MAX_HISTORY = 100;
Limits chooseLimits() {
#ifdef ESP_PLATFORM
    const size_t external = memory_external_total();
    // Pictures need external memory
    if (external == 0) return { 32 * 1024, 256 * 1024, 1024 * 1024, 0, 0, 96 * 1024 };
    if (external < 16 * 1024 * 1024) return { 512 * 1024, 2 * 1024 * 1024, 8 * 1024 * 1024, 3, external / 4, external / 2 };
#endif
    return { 8 * 1024 * 1024, 32 * 1024 * 1024, 256 * 1024 * 1024, 20, 64 * 1024 * 1024, 64 * 1024 * 1024 };
}

/** @return the directory that the app saves in, created, or "" */
std::string dataDirectory() {
    char directory[256];
    if (app_paths_get_user_data_directory(APP_ID, directory, sizeof(directory)) != ERROR_NONE) return "";
    for (char* p = directory + 1; *p != '\0'; p++) {
        if (*p == '/') { *p = '\0'; mkdir(directory, 0755); *p = '/'; }
    }
    mkdir(directory, 0755);
    std::string root = directory;
    while (!root.empty() && root.back() == '/') root.pop_back();
    return root;
}

std::string builtInPageUrl() {
    char path[256];
    if (app_paths_get_assets_path(APP_ID, "start.html", path, sizeof(path)) != ERROR_NONE) return BLANK_URL;
    std::string absolute = path;
#ifndef ESP_PLATFORM
    // The simulator's paths are relative to its working directory, and a file URL needs a full path
    char* resolved = realpath(path, nullptr);
    if (resolved != nullptr) {
        absolute = resolved;
        free(resolved);
    }
#endif
    const std::string url = web::fileUrl(absolute);
    return url.empty() ? BLANK_URL : url;
}

/** Screens of 2.5:1 or wider have the bar on the left, as height is what they lack */
bool isUltraWide() {
    const int32_t width = lv_display_get_horizontal_resolution(nullptr);
    const int32_t height = lv_display_get_vertical_resolution(nullptr);
    return height > 0 && width * 2 >= height * 5;
}

/* ── Settings ─────────────────────────────────────────────────────── */

void loadSettings(Context* ctx) {
    if (ctx->settingsPath.empty()) return;
    Preferences* preferences = preferences_open(ctx->settingsPath.c_str());
    if (preferences == nullptr) return;
    int32_t mode = 0;
    if (preferences_opt_int32(preferences, "start_mode", &mode) && mode >= 0 && mode <= static_cast<int32_t>(StartMode::Custom)) {
        ctx->startMode = static_cast<StartMode>(mode);
    }
    int32_t zoom = 0;
    if (preferences_opt_int32(preferences, "zoom_override", &zoom) && zoom >= ZOOM_STEP && zoom <= MAX_ZOOM && zoom % ZOOM_STEP == 0) {
        ctx->zoom = zoom;
        ctx->zoomChosen = true;
    }
    char url[MAX_URL_INPUT + 1];
    if (preferences_opt_string(preferences, "start_url", url, sizeof(url)) == ERROR_NONE) ctx->customUrl = url;
    char folder[256];
    if (preferences_opt_string(preferences, "download_folder", folder, sizeof(folder)) == ERROR_NONE) ctx->downloadDirectory = folder;
    preferences_close(preferences);
}

void saveSettings(Context* ctx) {
    if (ctx->settingsPath.empty()) return;
    Preferences* preferences = preferences_open(ctx->settingsPath.c_str());
    if (preferences == nullptr) return;
    preferences_put_int32(preferences, "start_mode", static_cast<int32_t>(ctx->startMode));
    preferences_put_string(preferences, "start_url", ctx->customUrl.c_str());
    preferences_put_string(preferences, "download_folder", ctx->downloadDirectory.c_str());
    if (ctx->zoomChosen) preferences_put_int32(preferences, "zoom_override", ctx->zoom);
    preferences_close(preferences);
}

/** True when the warning was never accepted, or a week ago or longer */
bool isWarningDue(const Context* ctx) {
    if (ctx->settingsPath.empty()) return true;
    Preferences* preferences = preferences_open(ctx->settingsPath.c_str());
    if (preferences == nullptr) return true;
    int64_t accepted = 0;
    const bool found = preferences_opt_int64(preferences, "warning_accepted", &accepted);
    preferences_close(preferences);
    if (!found) return true;
    const int64_t now = time(nullptr);
    // Without a clock, a week can't be told: no reminder then
    return now > CLOCK_SET_AFTER && (now - accepted >= WARNING_INTERVAL || accepted > now);
}

void saveWarningAccepted(const Context* ctx) {
    if (ctx->settingsPath.empty()) return;
    Preferences* preferences = preferences_open(ctx->settingsPath.c_str());
    if (preferences == nullptr) return;
    preferences_put_int64(preferences, "warning_accepted", time(nullptr));
    preferences_close(preferences);
}

std::string startUrl(const Context* ctx) {
    if (ctx->startMode == StartMode::BuiltIn) return ctx->builtInUrl;
    if (ctx->startMode == StartMode::Custom) {
        const std::string url = web::urlFromInput(ctx->customUrl);
        if (!url.empty()) return url;
    }
    return BLANK_URL;
}

/** Requires the LVGL lock */
void queue(Context* ctx, ActionType type, int32_t value = 0, const std::string& text = "") {
    ctx->actions.push_back({ type, value, text });
    task_event_group_signal(ctx->eventGroup, ctx->actionBit);
}

/* ── UI state ─────────────────────────────────────────────────────── */

void setEnabled(lv_obj_t* obj, bool enabled) {
    if (enabled) lv_obj_remove_state(obj, LV_STATE_DISABLED);
    else lv_obj_add_state(obj, LV_STATE_DISABLED);
}

std::string displayUrl(const Context* ctx, const std::string& url) {
    if (url == BLANK_URL || web::withoutFragment(url) == ctx->builtInUrl) return "";
    // "http://" stays visible, as it is the exception
    return url.compare(0, 8, "https://") == 0 ? url.substr(8) : url;
}

/** The translated @a text with @a value where it has "%s" */
std::string filled(const char* text, const std::string& value) {
    std::string result = text;
    const auto at = result.find("%s");
    if (at != std::string::npos) result.replace(at, 2, value);
    return result;
}

/** The short form of a URL, when typing it again would lead to the same place */
std::string addressFor(const Context* ctx, const std::string& url) {
    const std::string shown = displayUrl(ctx, url);
    return shown.empty() || web::urlFromInput(shown) == url ? shown : url;
}

/** Fills the address field, scrolled to the start so that the host can be seen */
void showAddress(Context* ctx) {
    // The side bar has a button instead, which doesn't show the address
    if (ctx->address == nullptr) return;
    lv_textarea_set_text(ctx->address, ctx->addressText.c_str());
    lv_textarea_set_cursor_pos(ctx->address, 0);
}

void updateChrome(Context* ctx) {
    // Both layouts have a progress bar, only the page screen has one
    if (ctx->progress == nullptr) return;
    const Navigation& navigation = ctx->navigation;
    const bool loading = navigation.active;

    std::string url;
    if (loading) url = navigation.url;
    else if (ctx->current >= 0) url = ctx->history[ctx->current].url;
    const std::string text = addressFor(ctx, url);
    if (text != ctx->addressText) {
        ctx->addressText = text;
        showAddress(ctx);
    }

    setEnabled(ctx->back, ctx->current > 0);
    // The side bar has no forward button
    if (ctx->forward != nullptr) {
        setEnabled(ctx->forward, ctx->current >= 0 && ctx->current + 1 < static_cast<int>(ctx->history.size()));
    }

    const web::Download* download = ctx->downloads.getActive();
    if (loading || download != nullptr) {
        lv_obj_remove_flag(ctx->progress, LV_OBJ_FLAG_HIDDEN);
        const int percent = ctx->fetcher.getProgress();
        lv_bar_set_value(ctx->progress, percent < 0 ? 30 : percent, LV_ANIM_OFF);
    } else {
        lv_obj_add_flag(ctx->progress, LV_OBJ_FLAG_HIDDEN);
    }

    std::string status = ctx->pageView.getSelectedUrl();
    if (status.empty() && download != nullptr) {
        // A page waits for the download to end
        status = filled(loading ? tr("Waiting for %s") : tr("Downloading %s"), download->getName());
        if (ctx->fetcher.isDownloading() && ctx->fetcher.getProgress() >= 0) status += " " + std::to_string(ctx->fetcher.getProgress()) + "%";
    }
    if (status.empty() && loading) status = tr("Loading...");
    if (status.empty()) status = ctx->notice;
    if (status.empty() && ctx->pageView.getPage() != nullptr) status = ctx->pageView.getPage()->notice;
    if (status.empty()) {
        lv_obj_add_flag(ctx->status, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_label_set_text(ctx->status, status.c_str());
        lv_obj_remove_flag(ctx->status, LV_OBJ_FLAG_HIDDEN);
    }
}

/* ── Navigation ───────────────────────────────────────────────────── */

/** Remembers where the page on screen was scrolled to */
void saveScroll(Context* ctx) {
    if (ctx->current >= 0) {
        ctx->history[ctx->current].scroll = ctx->pageView.getScroll();
    }
}

/** Frees the documents that are far from the current history entry */
void trimPages(Context* ctx) {
    for (int i = 0; i < static_cast<int>(ctx->history.size()); i++) {
        const int distance = i > ctx->current ? i - ctx->current : ctx->current - i;
        if (distance > static_cast<int>(ctx->limits.keptPages) ||
            (ctx->history[i].page != nullptr && !ctx->history[i].page->complete && distance > 0)) {
            ctx->history[i].page = nullptr;
        }
    }
}

/** Frees the pictures of pages that aren't on screen: they load again, from the cache */
void releaseImages(Context* ctx) {
    const auto shown = ctx->pageView.getPage();
    for (auto& entry : ctx->history) {
        if (entry.page != nullptr && entry.page != shown) entry.page->images.clear();
    }
}

/** Loads the pictures of the page on screen when there is nothing else to do */
void startImages(Context* ctx) {
    const auto page = ctx->pageView.getPage();
    if (ctx->fetcher.isBusy() || ctx->navigation.active || ctx->screen != Screen::Page || ctx->limits.imageBytes == 0 ||
        page == nullptr || !page->hasPendingImages() || ctx->pageView.getContentWidth() <= 0) {
        return;
    }
    ctx->fetcher.setZoom(ctx->zoom);
    ctx->fetcher.startImages(page, ctx->pageView.getContentWidth());
}

/** Makes the fonts and pictures match the zoom setting. Call without the LVGL lock. */
void applyZoom(Context* ctx) {
    if (ctx->zoom == ctx->appliedZoom) return;
    // Pictures that load now have the old size
    if (ctx->fetcher.isBusy() && ctx->fetcher.isLoadingImages()) {
        ctx->fetcher.cancel();
        ctx->fetcher.join();
    }
    lvgl_lock();
    ctx->pageView.releaseResources();
    ctx->pageView.setFonts(nullptr, nullptr);
    ctx->pageView.releaseResources();
    for (auto& entry : ctx->history) {
        if (entry.page != nullptr) entry.page->images.clear();
    }
    lvgl_unlock();

    ctx->fonts.load(ctx->fontPath, ctx->zoom);
    ctx->appliedZoom = ctx->zoom;

    lvgl_lock();
    ctx->pageView.setFonts(ctx->fonts.getBody(), ctx->fonts.getHeading());
    lvgl_unlock();
}

/** Starts the download that waits longest when the fetch task is free. Requires the LVGL lock. */
void startDownload(Context* ctx) {
    // One that can't start doesn't hold up the others, as nothing would announce its end
    while (!ctx->fetcher.isBusy()) {
        const web::Download* next = ctx->downloads.nextWaiting();
        if (next == nullptr) return;
        const uint32_t id = next->id;
        const std::string url = next->url;
        const std::string path = next->path;
        if (ctx->fetcher.startDownload(url, path)) {
            ctx->activeDownload = id;
            ctx->downloads.setState(id, web::DownloadState::Active);
        } else {
            ctx->downloads.setState(id, web::DownloadState::Failed);
        }
    }
}

/** Where to scroll a page to that was asked for as @a url */
std::string anchorOf(const Page& page, const std::string& url) {
    return page.fragment ? *page.fragment : web::fragmentOf(url);
}

std::string sizeText(uint32_t bytes) {
    if (bytes >= 1024 * 1024) {
        return std::to_string(bytes / (1024 * 1024)) + "." + std::to_string(bytes % (1024 * 1024) * 10 / (1024 * 1024)) + " MB";
    }
    if (bytes >= 1024) return std::to_string(bytes / 1024) + " KB";
    return std::to_string(bytes) + " B";
}

std::string downloadStatus(const Context* ctx, const web::Download& download) {
    switch (download.state) {
        case web::DownloadState::Waiting:
            return tr("Waiting");
        case web::DownloadState::Active: {
            std::string text = tr("Downloading");
            if (ctx->fetcher.isDownloading()) {
                if (ctx->fetcher.getProgress() >= 0) text += " " + std::to_string(ctx->fetcher.getProgress()) + "%";
                text += ", " + sizeText(ctx->fetcher.getDownloadedBytes());
            }
            return text;
        }
        case web::DownloadState::Done:
            return filled(tr("Saved, %s"), sizeText(download.bytes));
        case web::DownloadState::Failed:
            return tr("Failed");
        default:
            return tr("Cancelled");
    }
}

/** True when the fetch task runs for something that is no longer wanted */
bool isFetchUnwanted(const Context* ctx) {
    if (!ctx->fetcher.isBusy()) return false;
    // A download runs until it ends or is cancelled
    if (ctx->fetcher.isDownloading()) return ctx->downloads.getActive() == nullptr;
    if (ctx->fetcher.isLoadingImages()) {
        // Pictures give way to anything else
        return ctx->navigation.active || ctx->downloads.nextWaiting() != nullptr || ctx->fetcher.getPage() != ctx->pageView.getPage();
    }
    return !ctx->navigation.active || !ctx->navigation.started;
}

/** Puts a page on screen and in history. @a index is -1 for a new entry. */
void commit(Context* ctx, const std::shared_ptr<Page>& page, const std::string& url, int index, int32_t scroll) {
    saveScroll(ctx);
    if (index < 0 || index >= static_cast<int>(ctx->history.size())) {
        ctx->history.resize(ctx->current + 1);
        if (ctx->history.size() >= MAX_HISTORY) ctx->history.erase(ctx->history.begin());
        ctx->history.push_back({});
        index = static_cast<int>(ctx->history.size()) - 1;
    }
    ctx->current = index;
    ctx->history[index].url = url;
    ctx->history[index].post = false;
    ctx->history[index].body.clear();
    ctx->history[index].page = page;
    ctx->history[index].scroll = scroll;
    trimPages(ctx);
    ctx->pageView.setPage(page, scroll);
    releaseImages(ctx);
}

/** Starts the waiting navigation when the fetch task is free */
void startNavigation(Context* ctx) {
    Navigation& navigation = ctx->navigation;
    if (!navigation.active || navigation.started || ctx->fetcher.isBusy()) return;
    const bool started = navigation.post ? ctx->fetcher.startPost(navigation.url, navigation.body)
                                         : ctx->fetcher.start(navigation.url, navigation.mode);
    if (started) {
        navigation.started = true;
    } else {
        navigation.active = false;
    }
}

/** Requires the LVGL lock */
void stopLoading(Context* ctx) {
    ctx->navigation.active = false;
}

std::shared_ptr<Page> createBlankPage(Context* ctx) {
    auto page = std::make_shared<Page>(ctx->limits.documentBytes);
    page->url = BLANK_URL;
    page->complete = true;
    return page;
}

/**
 * Requires the LVGL lock. The caller cancels the fetcher afterwards, when it's busy with something else.
 * @param index the history entry that this is, or -1 for a new one
 */
void navigate(Context* ctx, const std::string& url, LoadMode mode, int index, int32_t scroll) {
    stopLoading(ctx);
    ctx->notice.clear();
    if (url == BLANK_URL) {
        commit(ctx, createBlankPage(ctx), url, index, scroll);
        return;
    }
    ctx->navigation = { true, false, url, mode, index, scroll, false, false, "" };
}

void showQuestion(Context* ctx, Dialog dialog, const char* title, const std::string& message, bool ask = true);

/** Sends the form of a history entry again, if the user wants that */
void askResubmit(Context* ctx, int index, int32_t scroll) {
    ctx->resubmitIndex = index;
    ctx->resubmitScroll = scroll;
    showQuestion(ctx, Dialog::Resubmit, tr("Form"), tr("Send the form again?"));
}

void sendForm(Context* ctx, const std::string& url, const std::string& body, int index, int32_t scroll) {
    navigate(ctx, url, LoadMode::Normal, index, scroll);
    ctx->navigation.post = true;
    ctx->navigation.body = body;
}

void goTo(Context* ctx, int index) {
    if (index < 0 || index >= static_cast<int>(ctx->history.size())) return;
    saveScroll(ctx);
    const HistoryEntry entry = ctx->history[index];
    if (entry.page != nullptr && entry.page->complete) {
        stopLoading(ctx);
        ctx->current = index;
        trimPages(ctx);
        ctx->pageView.setPage(entry.page, entry.scroll);
        releaseImages(ctx);
    } else if (entry.post) {
        askResubmit(ctx, index, entry.scroll);
    } else {
        navigate(ctx, entry.url, LoadMode::History, index, entry.scroll);
    }
}

void follow(Context* ctx, const std::string& url) {
    const std::string anchor = web::fragmentOf(url);
    const auto page = ctx->pageView.getPage();
    // A link within the page doesn't load anything
    if (!anchor.empty() && page != nullptr && page->complete && web::withoutFragment(url) == web::withoutFragment(page->url)) {
        stopLoading(ctx);
        const HistoryEntry previous = ctx->current >= 0 ? ctx->history[ctx->current] : HistoryEntry {};
        commit(ctx, page, url, -1, ctx->pageView.getScroll());
        // Still the same answer
        ctx->history[ctx->current].post = previous.post;
        ctx->history[ctx->current].body = previous.body;
        ctx->pageView.scrollToAnchor(anchor);
        return;
    }
    navigate(ctx, url, LoadMode::Normal, -1, 0);
}

/* ── Dialogs ──────────────────────────────────────────────────────── */

void onDialogResult(int32_t button, void* userData) {
    auto* ctx = static_cast<Context*>(userData);
    lvgl_lock();
    queue(ctx, ActionType::DialogResult, button);
    lvgl_unlock();
}

void onDialogText(bool confirmed, const char* text, void* userData) {
    auto* ctx = static_cast<Context*>(userData);
    lvgl_lock();
    if (confirmed) queue(ctx, ActionType::DialogText, 0, text);
    else queue(ctx, ActionType::DialogResult, WINDOW_DIALOG_DISMISSED);
    lvgl_unlock();
}

void showAddressDialog(Context* ctx, const std::string& prefilled) {
    ctx->dialog = Dialog::Address;
    if (window_manager_input_dialog(ctx->appInstanceId, tr("Address"), tr("Address or search words"), prefilled.c_str(),
            tr("Go"), tr("Cancel"), onDialogText, ctx) != ERROR_NONE) {
        ctx->dialog = Dialog::None;
    }
}

void showNameDialog(Context* ctx, Dialog dialog, const char* title, const std::string& name) {
    ctx->dialog = dialog;
    if (window_manager_input_dialog(ctx->appInstanceId, title, tr("Name of the bookmark"), name.c_str(), tr("Save"), tr("Cancel"),
            onDialogText, ctx) != ERROR_NONE) {
        ctx->dialog = Dialog::None;
    }
}

void showAddBookmark(Context* ctx) {
    if (ctx->current < 0) return;
    const std::string& url = ctx->history[ctx->current].url;
    if (url == BLANK_URL) return;
    ctx->bookmarkUrl = url;
    const auto page = ctx->pageView.getPage();
    const std::string title = page != nullptr ? page->document.getTitle() : "";
    showNameDialog(ctx, Dialog::AddBookmark, tr("Add bookmark"), title.empty() ? url : title);
}

void showBookmarkMenu(Context* ctx, size_t index) {
    if (index >= ctx->bookmarks.getAll().size()) return;
    ctx->bookmarkIndex = index;
    const char* labels[] = { tr("Rename"), tr("Delete") };
    const char* icons[] = { LVGL_ICON_SHARED_EDIT, LVGL_ICON_SHARED_DELETE };
    ctx->dialog = Dialog::BookmarkMenu;
    if (window_manager_selection_dialog_with_icons(ctx->appInstanceId, ctx->bookmarks.getAll()[index].name.c_str(),
            labels, icons, 2, onDialogResult, ctx) != ERROR_NONE) {
        ctx->dialog = Dialog::None;
    }
}

void showSelection(Context* ctx, Dialog dialog, const std::string& title, const char* const* labels, const char* const* icons) {
    ctx->dialog = dialog;
    if (window_manager_selection_dialog_with_icons(ctx->appInstanceId, title.c_str(), labels, icons, 2, onDialogResult, ctx) != ERROR_NONE) {
        ctx->dialog = Dialog::None;
    }
}

/** The first button, with index 0, confirms. Without @a ask it only tells, with a single button. */
void showQuestion(Context* ctx, Dialog dialog, const char* title, const std::string& message, bool ask) {
    const char* const buttons[] = { ask ? tr("Yes") : tr("OK"), tr("No") };
    ctx->dialog = dialog;
    if (window_manager_alert_dialog(ctx->appInstanceId, title, message.c_str(), buttons, ask ? 2 : 1, onDialogResult, ctx) != ERROR_NONE) {
        ctx->dialog = Dialog::None;
    }
}

/** Runs on the dialog task */
void onFileDialogResult(const char* const* paths, uint32_t pathCount, void* userData) {
    auto* ctx = static_cast<Context*>(userData);
    lvgl_lock();
    queue(ctx, ActionType::FileSelected, 0, pathCount > 0 ? paths[0] : "");
    lvgl_unlock();
}

/** Asks where to save. The name field is filled in with the file's name. Picking only a folder keeps that name too. */
void chooseTarget(Context* ctx) {
    // A name that is free in the folder that is shown first, so that accepting it doesn't ask to replace a file
    std::string name = ctx->save.name;
    if (!ctx->downloadDirectory.empty()) {
        const std::string free = ctx->downloads.freeTarget(ctx->downloadDirectory + "/" + name);
        name = free.substr(free.rfind('/') + 1);
    }
    const WindowFileDialogOptions options = {
        .flags = WINDOW_FILE_DIALOG_NEW_FILE | WINDOW_FILE_DIALOG_FOLDER,
        .path = ctx->downloadDirectory.empty() ? nullptr : ctx->downloadDirectory.c_str(),
        .name = name.c_str(),
        .extensions = nullptr,
        .extension_count = 0,
    };
    if (window_manager_file_dialog(ctx->appInstanceId, &options, onFileDialogResult, ctx) != ERROR_NONE) {
        ctx->notice = tr("Can't open the file selection");
    }
}

void queueDownload(Context* ctx, const std::string& path) {
    // The list file separates with these
    if (path.find_first_of("\t\r\n") != std::string::npos) return;
    // A download that hasn't finished has no file yet, so nothing asked about replacing it
    ctx->downloads.add(ctx->save.url, ctx->downloads.isPending(path) ? ctx->downloads.freeTarget(path) : path);
    ctx->downloadDirectory = path.substr(0, path.rfind('/'));
    saveSettings(ctx);
    ctx->notice = tr("Download added");
}

void showDownloadMenu(Context* ctx, uint32_t id) {
    const web::Download* download = ctx->downloads.find(id);
    if (download == nullptr) return;
    ctx->targetDownload = id;
    // The download may end while the menu is open: the answer is about what the menu shows
    ctx->downloadMenuFinished = download->isFinished();
    // A selection with one item doesn't show, so there are always two
    if (!download->isFinished()) {
        const char* const labels[] = { tr("Cancel download"), tr("Close") };
        static const char* const icons[] = { LVGL_ICON_SHARED_DELETE, LVGL_ICON_SHARED_CLOSE };
        showSelection(ctx, Dialog::DownloadMenu, download->getName(), labels, icons);
    } else {
        const char* const labels[] = { tr("Delete file"), tr("Remove from list") };
        static const char* const icons[] = { LVGL_ICON_SHARED_DELETE, LVGL_ICON_SHARED_CLOSE };
        showSelection(ctx, Dialog::DownloadMenu, download->getName(), labels, icons);
    }
}

void showOverflow(Context* ctx) {
    std::vector<const char*> labels;
    std::vector<const char*> icons;
    ctx->overflowItems.clear();
    auto add = [&](OverflowItem item, const char* label, const char* icon) {
        ctx->overflowItems.push_back(item);
        labels.push_back(label);
        icons.push_back(icon);
    };
    if (ctx->navigation.active) add(OverflowItem::Stop, tr("Stop"), LVGL_ICON_SHARED_CLOSE);
    else add(OverflowItem::Reload, tr("Reload"), LVGL_ICON_SHARED_REFRESH);
    // The side bar has no button for it
    if (ctx->forward == nullptr && ctx->current >= 0 && ctx->current + 1 < static_cast<int>(ctx->history.size())) {
        add(OverflowItem::Forward, tr("Forward"), LVGL_ICON_SHARED_PLAY_ARROW);
    }
    add(OverflowItem::Home, tr("Home"), LVGL_ICON_SHARED_LANGUAGE);
    if (!ctx->pageView.getSelectedUrl().empty()) add(OverflowItem::LinkAddress, tr("Open link address"), LVGL_ICON_SHARED_LINK);
    if (ctx->current >= 0 && ctx->history[ctx->current].url != BLANK_URL) {
        add(OverflowItem::AddBookmark, tr("Add bookmark"), LVGL_ICON_SHARED_ADD);
    }
    add(OverflowItem::ManageBookmarks, tr("Manage bookmarks"), LVGL_ICON_SHARED_LISTS);
    add(OverflowItem::Downloads, tr("Downloads"), LVGL_ICON_SHARED_LIST_ALT);
    add(OverflowItem::ClearCache, tr("Clear cache"), LVGL_ICON_SHARED_DELETE);
    add(OverflowItem::Settings, tr("Settings"), LVGL_ICON_SHARED_SETTINGS);

    ctx->dialog = Dialog::Overflow;
    if (window_manager_selection_dialog_with_icons(ctx->appInstanceId, tr("Browser"), labels.data(), icons.data(),
            static_cast<uint32_t>(labels.size()), onDialogResult, ctx) != ERROR_NONE) {
        ctx->dialog = Dialog::None;
    }
}

void rebuildUi(Context* ctx);

void runOverflowItem(Context* ctx, OverflowItem item) {
    switch (item) {
        case OverflowItem::Reload:
            if (ctx->current >= 0 && ctx->history[ctx->current].post) {
                askResubmit(ctx, ctx->current, ctx->pageView.getScroll());
            } else if (ctx->current >= 0) {
                navigate(ctx, ctx->history[ctx->current].url, LoadMode::Reload, ctx->current, ctx->pageView.getScroll());
            }
            break;
        case OverflowItem::Stop:
            stopLoading(ctx);
            break;
        case OverflowItem::Forward:
            goTo(ctx, ctx->current + 1);
            break;
        case OverflowItem::Home:
            navigate(ctx, startUrl(ctx), LoadMode::Normal, -1, 0);
            break;
        case OverflowItem::LinkAddress:
            showAddressDialog(ctx, ctx->pageView.getSelectedUrl());
            break;
        case OverflowItem::ClearCache:
            ctx->clearCacheWanted = true;
            break;
        case OverflowItem::AddBookmark:
            showAddBookmark(ctx);
            break;
        case OverflowItem::ManageBookmarks:
            ctx->screen = Screen::Bookmarks;
            rebuildUi(ctx);
            break;
        case OverflowItem::Downloads:
            ctx->screen = Screen::Downloads;
            rebuildUi(ctx);
            break;
        case OverflowItem::Settings:
            ctx->screen = Screen::Settings;
            rebuildUi(ctx);
            break;
    }
}

/* ── Widget events ────────────────────────────────────────────────── */

Context* contextOf(lv_event_t* e) {
    return static_cast<Context*>(lv_event_get_user_data(e));
}

void onExit(lv_event_t* e) {
    app_event_emit_close(contextOf(e)->appInstanceId);
}

void onAddressEntered(lv_event_t* e) {
    auto* ctx = contextOf(e);
    queue(ctx, ActionType::Go, 0, lv_textarea_get_text(ctx->address));
}

void onAddressFocused(lv_event_t* e) {
    auto* ctx = contextOf(e);
    ctx->pageView.forgetFocus();
    lv_textarea_set_cursor_pos(ctx->address, LV_TEXTAREA_CURSOR_LAST);
}

/** Leaving the field drops what was typed but not entered */
void onAddressDefocused(lv_event_t* e) {
    showAddress(contextOf(e));
}

void onBack(lv_event_t* e) {
    queue(contextOf(e), ActionType::Back);
}

void onForward(lv_event_t* e) {
    queue(contextOf(e), ActionType::Forward);
}

void onOverflow(lv_event_t* e) {
    queue(contextOf(e), ActionType::Overflow);
}

void onHeaderFocused(lv_event_t* e) {
    contextOf(e)->pageView.forgetFocus();
}

void onFollowLink(const std::string& url, void* userData) {
    queue(static_cast<Context*>(userData), ActionType::Follow, 0, url);
}

/** The page buttons of the system bars. Called with the LVGL lock held. */
void onPreviousPage(void* userData) {
    static_cast<Context*>(userData)->pageView.scrollPage(-1);
}

void onNextPage(void* userData) {
    static_cast<Context*>(userData)->pageView.scrollPage(1);
}

void onSelectionChanged(void* userData) {
    updateChrome(static_cast<Context*>(userData));
}

void onViewBack(void* userData) {
    queue(static_cast<Context*>(userData), ActionType::Back);
}

void onFieldActivated(uint16_t field, void* userData) {
    auto* ctx = static_cast<Context*>(userData);
    queue(ctx, ActionType::Field, field);
    // The index only means something on this page, which another one may replace before the action runs
    ctx->actions.back().page = ctx->pageView.getPage();
}

void onImageLongPressed(const std::string& imageUrl, const std::string& linkUrl, void* userData) {
    auto* ctx = static_cast<Context*>(userData);
    ctx->menuImage = imageUrl;
    ctx->menuLink = linkUrl;
    queue(ctx, ActionType::ImageMenu);
}

lv_obj_t* createHeaderButton(Context* ctx, lv_obj_t* parent, const char* symbol, lv_event_cb_t callback) {
    lv_obj_t* button = lvgl_icon_button_create(parent);
    lv_obj_add_event_cb(button, callback, LV_EVENT_SHORT_CLICKED, ctx);
    lv_obj_add_event_cb(button, onHeaderFocused, LV_EVENT_FOCUSED, ctx);
    lv_obj_t* label = lv_label_create(button);
    lv_label_set_text(label, symbol);
    lv_obj_center(label);
    return button;
}

/** A row of header widgets that the arrow keys move along */
lv_obj_t* createHeaderGroup(lv_obj_t* parent, int32_t spacing) {
    lv_obj_t* group = lv_obj_create(parent);
    lv_obj_remove_style_all(group);
    lv_obj_set_size(group, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(group, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(group, spacing, 0);
    lvgl_grid_navigation_add(group);
    return group;
}

}

void browserInit(Context* ctx, const std::string& url) {
    ctx->limits = chooseLimits();
    const std::string data = dataDirectory();
    ctx->settingsPath = data.empty() ? "" : data + "/settings.properties";
    ctx->builtInUrl = builtInPageUrl();
    // Low screens show more of a page at a smaller size. A zoom that the user chose takes priority.
    lvgl_lock();
    if (isUltraWide()) ctx->zoom = 75;
    lvgl_unlock();
    loadSettings(ctx);
    char fontPath[256];
    if (app_paths_get_assets_path(APP_ID, "fonts/AdwaitaSans.ttf", fontPath, sizeof(fontPath)) == ERROR_NONE) {
        ctx->fontPath = fontPath;
    }
    ctx->bookmarks.load(data.empty() ? "" : data + "/bookmarks.txt");
    ctx->downloads.load(data.empty() ? "" : data + "/downloads.txt");
    ctx->fetcher.init(ctx->limits, ctx->eventGroup, ctx->loadBit, data.empty() ? "" : data + "/cache", pageFontHasGlyph, nullptr);
    ctx->pageView.setCallbacks(onFollowLink, onSelectionChanged, onViewBack, onImageLongPressed, ctx);
    ctx->pageView.setFieldCallback(onFieldActivated);
    applyZoom(ctx);

    lvgl_lock();
    const std::string wanted = web::urlFromInput(url);
    ctx->initialUrl = wanted.empty() ? startUrl(ctx) : wanted;
    // Nothing is loaded before the warning is accepted
    if (isWarningDue(ctx)) {
        ctx->screen = Screen::Warning;
    } else {
        navigate(ctx, ctx->initialUrl, LoadMode::Normal, -1, 0);
        startNavigation(ctx);
    }
    lvgl_unlock();
}

namespace {

void onEditAddress(lv_event_t* e) {
    queue(contextOf(e), ActionType::EditAddress);
}

void createPageView(Context* ctx, lv_obj_t* parent) {
    ctx->progress = lv_bar_create(parent);
    lv_obj_set_size(ctx->progress, LV_PCT(100), 3);
    lv_bar_set_range(ctx->progress, 0, 100);

    ctx->pageView.create(parent);
    system_bars_set_page_button_callbacks(onPreviousPage, onNextPage, ctx);
    system_bars_set_page_buttons_visible(true);

    ctx->status = lv_label_create(parent);
    lv_obj_set_width(ctx->status, LV_PCT(100));
    lv_obj_set_height(ctx->status, lvgl_get_text_font_height(FONT_SIZE_DEFAULT) + 2);
    lv_label_set_long_mode(ctx->status, LV_LABEL_LONG_MODE_DOTS);
}

/**
 * Close and address at the top, back and the menu at the bottom. The bar is only as wide as its
 * buttons, as the page needs the room.
 */
void createSideBarScreen(Context* ctx, lv_obj_t* parent) {
    const int32_t gap = LV_DPX(4);
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_all(parent, 0, 0);
    lv_obj_set_style_pad_column(parent, 0, 0);

    lv_obj_t* bar = lv_obj_create(parent);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, LV_SIZE_CONTENT, LV_PCT(100));
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(bar, gap, 0);
    lv_obj_set_style_pad_row(bar, gap, 0);

    createHeaderButton(ctx, bar, LV_SYMBOL_CLOSE, onExit);

    // An outline button: no filling, so the border is drawn here
    lv_obj_t* address = lvgl_text_button_create(bar);
    lv_obj_set_style_border_width(address, 1, 0);
    lv_obj_set_style_border_color(address, lv_theme_get_color_primary(address), 0);
    lv_obj_set_style_pad_left(address, gap, 0);
    lv_obj_set_style_pad_right(address, gap, 0);
    lv_obj_add_event_cb(address, onEditAddress, LV_EVENT_SHORT_CLICKED, ctx);
    lv_obj_add_event_cb(address, onHeaderFocused, LV_EVENT_FOCUSED, ctx);
    lv_obj_t* label = lv_label_create(address);
    lv_label_set_text(label, ">...");
    lv_obj_center(label);

    lv_obj_t* spacer = lv_obj_create(bar);
    lv_obj_remove_style_all(spacer);
    lv_obj_set_size(spacer, 1, 0);
    lv_obj_set_flex_grow(spacer, 1);
    lv_obj_set_clickable(spacer, false);

    ctx->back = createHeaderButton(ctx, bar, LV_SYMBOL_LEFT, onBack);
    createHeaderButton(ctx, bar, LV_SYMBOL_BARS, onOverflow);

    lv_obj_t* content = lv_obj_create(parent);
    lv_obj_remove_style_all(content);
    lv_obj_set_height(content, LV_PCT(100));
    lv_obj_set_flex_grow(content, 1);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    createPageView(ctx, content);

    // The status lies over the bottom of the page, as it would otherwise take height
    LvglThemeSettings theme;
    lvgl_theme_get_settings(&theme);
    lv_obj_add_flag(ctx->status, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_align(ctx->status, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_set_style_bg_color(ctx->status, theme.is_dark ? lv_color_black() : lv_color_white(), 0);
    lv_obj_set_style_bg_opa(ctx->status, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(ctx->status, gap, 0);

    updateChrome(ctx);
}

void createBrowserScreen(Context* ctx, lv_obj_t* parent) {
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(parent, 0, 0);
    lv_obj_set_style_pad_row(parent, 2, 0);

    const int32_t spacing = lvgl_theme_lerp(LV_DPX(2), LV_DPX(6), lvgl_theme_get_spacing());
    // One grid navigation for the whole header: left and right move between close, address and the actions
    lv_obj_t* header = createHeaderGroup(parent, spacing);
    lv_obj_set_width(header, LV_PCT(100));
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_left(header, spacing, 0);
    lv_obj_set_style_pad_right(header, spacing, 0);
    lv_obj_add_event_cb(header, onHeaderFocused, LV_EVENT_FOCUSED, ctx);
    lv_obj_add_event_cb(header, onAddressDefocused, LV_EVENT_DEFOCUSED, ctx);

    createHeaderButton(ctx, header, LV_SYMBOL_CLOSE, onExit);

    ctx->address = lv_textarea_create(header);
    lv_textarea_set_one_line(ctx->address, true);
    lv_textarea_set_max_length(ctx->address, MAX_URL_INPUT);
    lv_textarea_set_placeholder_text(ctx->address, tr("Address or search"));
    lv_obj_set_flex_grow(ctx->address, 1);
    // Flex grow would otherwise keep the default width
    lv_obj_set_width(ctx->address, 0);
    lv_obj_add_event_cb(ctx->address, onAddressEntered, LV_EVENT_READY, ctx);
    lv_obj_add_event_cb(ctx->address, onAddressFocused, LV_EVENT_FOCUSED, ctx);
    lv_obj_add_event_cb(ctx->address, onAddressDefocused, LV_EVENT_DEFOCUSED, ctx);
    ctx->addressText.clear();

    ctx->back = createHeaderButton(ctx, header, LV_SYMBOL_LEFT, onBack);
    ctx->forward = createHeaderButton(ctx, header, LV_SYMBOL_RIGHT, onForward);
    createHeaderButton(ctx, header, LV_SYMBOL_BARS, onOverflow);

    createPageView(ctx, parent);
    lv_obj_set_style_pad_left(ctx->status, spacing, 0);

    updateChrome(ctx);
}

void onSettingsBack(lv_event_t* e) {
    queue(contextOf(e), ActionType::CloseScreen);
}

void onStartModeChanged(lv_event_t* e) {
    queue(contextOf(e), ActionType::StartModeChanged);
}

void createSettingsScreen(Context* ctx, lv_obj_t* parent) {
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(parent, 0, 0);
    lv_obj_set_style_pad_row(parent, 0, 0);

    lv_obj_t* toolbar = window_manager_toolbar_create(parent, ctx->appInstanceId, tr("Settings"));
    lvgl_toolbar_set_nav_action(toolbar, LV_SYMBOL_LEFT, onSettingsBack, ctx);

    const int32_t spacing = lvgl_theme_lerp(LV_DPX(4), LV_DPX(10), lvgl_theme_get_spacing());
    lv_obj_t* content = lv_obj_create(parent);
    lv_obj_remove_style_all(content);
    lv_obj_set_width(content, LV_PCT(100));
    lv_obj_set_flex_grow(content, 1);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(content, spacing, 0);
    lv_obj_set_style_pad_row(content, spacing, 0);

    lv_label_set_text(lv_label_create(content), tr("Start page"));

    ctx->startDropdown = lv_dropdown_create(content);
    lv_obj_set_width(ctx->startDropdown, LV_PCT(100));
    // In the order of StartMode
    const std::string startModes = std::string(tr("Empty")) + "\n" + tr("Built-in") + "\n" + tr("Custom");
    lv_dropdown_set_options(ctx->startDropdown, startModes.c_str());
    lv_dropdown_set_selected(ctx->startDropdown, static_cast<uint32_t>(ctx->startMode));
    lv_obj_add_event_cb(ctx->startDropdown, onStartModeChanged, LV_EVENT_VALUE_CHANGED, ctx);

    ctx->customInput = lv_textarea_create(content);
    lv_obj_set_width(ctx->customInput, LV_PCT(100));
    lv_textarea_set_one_line(ctx->customInput, true);
    lv_textarea_set_max_length(ctx->customInput, MAX_URL_INPUT);
    lv_textarea_set_placeholder_text(ctx->customInput, "https:// or file://");
    lv_textarea_set_text(ctx->customInput, ctx->customUrl.c_str());
    lv_obj_add_event_cb(ctx->customInput, onSettingsBack, LV_EVENT_READY, ctx);
    if (ctx->startMode != StartMode::Custom) lv_obj_add_flag(ctx->customInput, LV_OBJ_FLAG_HIDDEN);

    lv_label_set_text(lv_label_create(content), tr("Zoom"));
    ctx->zoomDropdown = lv_dropdown_create(content);
    lv_obj_set_width(ctx->zoomDropdown, LV_PCT(100));
    lv_dropdown_set_options(ctx->zoomDropdown, "25%\n50%\n75%\n100%\n125%\n150%\n175%\n200%");
    lv_dropdown_set_selected(ctx->zoomDropdown, static_cast<uint32_t>(ctx->zoom / ZOOM_STEP - 1));
}

void onBookmarkPressed(lv_event_t* e) {
    const auto index = reinterpret_cast<uintptr_t>(lv_obj_get_user_data(lv_event_get_current_target_obj(e)));
    queue(contextOf(e), ActionType::OpenBookmark, static_cast<int32_t>(index));
}

void onBookmarkLongPressed(lv_event_t* e) {
    // The release would otherwise also open it
    lv_indev_t* indev = lv_indev_active();
    if (indev != nullptr) lv_indev_wait_release(indev);
    const auto index = reinterpret_cast<uintptr_t>(lv_obj_get_user_data(lv_event_get_current_target_obj(e)));
    queue(contextOf(e), ActionType::BookmarkMenu, static_cast<int32_t>(index));
}

void onBookmarkKey(lv_event_t* e) {
    const uint32_t key = lv_event_get_key(e);
    if (key == LV_KEY_DEL || key == LV_KEY_BACKSPACE) onBookmarkLongPressed(e);
}

void createBookmarkLabel(lv_obj_t* row, const std::string& text, LvglFontSize size) {
    lv_obj_t* label = lv_label_create(row);
    lv_obj_set_width(label, LV_PCT(100));
    lv_obj_set_height(label, lvgl_get_text_font_height(size) + 2);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(label, lvgl_get_text_font(size), 0);
    lv_label_set_text(label, text.c_str());
}

void createBookmarksScreen(Context* ctx, lv_obj_t* parent) {
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(parent, 0, 0);
    lv_obj_set_style_pad_row(parent, 0, 0);

    lv_obj_t* toolbar = window_manager_toolbar_create(parent, ctx->appInstanceId, tr("Bookmarks"));
    lvgl_toolbar_set_nav_action(toolbar, LV_SYMBOL_LEFT, onSettingsBack, ctx);

    if (ctx->bookmarks.getAll().empty()) {
        lv_obj_t* label = lv_label_create(parent);
        lv_obj_set_width(label, LV_PCT(100));
        lv_obj_set_style_pad_all(label, 8, 0);
        lv_label_set_text(label, tr("No bookmarks yet. Add one from the menu of a page."));
        return;
    }

    lv_obj_t* list = lvgl_list_create(parent);
    lv_obj_set_width(list, LV_PCT(100));
    lv_obj_set_flex_grow(list, 1);
    uintptr_t index = 0;
    for (const auto& bookmark : ctx->bookmarks.getAll()) {
        lv_obj_t* row = lvgl_list_add_button(list, nullptr, nullptr);
        lv_obj_set_height(row, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(row, 0, 0);
        lv_obj_set_user_data(row, reinterpret_cast<void*>(index++));
        lv_obj_add_event_cb(row, onBookmarkPressed, LV_EVENT_SHORT_CLICKED, ctx);
        lv_obj_add_event_cb(row, onBookmarkLongPressed, LV_EVENT_LONG_PRESSED, ctx);
        lv_obj_add_event_cb(row, onBookmarkKey, LV_EVENT_KEY, ctx);
        createBookmarkLabel(row, bookmark.name, FONT_SIZE_DEFAULT);
        createBookmarkLabel(row, bookmark.url, FONT_SIZE_SMALL);
    }
}

void onWarningAccepted(lv_event_t* e) {
    queue(contextOf(e), ActionType::AcceptWarning);
}

void createWarningScreen(Context* ctx, lv_obj_t* parent) {
    const int32_t spacing = lvgl_theme_lerp(LV_DPX(6), LV_DPX(14), lvgl_theme_get_spacing());
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(parent, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(parent, LV_DIR_NONE);
    lv_obj_set_style_pad_all(parent, spacing, 0);
    lv_obj_set_style_pad_row(parent, spacing, 0);

    lv_obj_t* title = lv_label_create(parent);
    lv_label_set_text(title, tr("Warning"));
    lv_obj_set_style_text_font(title, lvgl_get_text_font(FONT_SIZE_LARGE), 0);
    // The warning colour of the theme's status lines. Monochrome themes have no colours.
    if (!lvgl_theme_is_mono()) {
        LvglThemeSettings theme;
        lvgl_theme_get_settings(&theme);
        const lv_color_t colour = theme.is_dark ? lv_palette_lighten(LV_PALETTE_ORANGE, 2) : lv_palette_darken(LV_PALETTE_ORANGE, 1);
        lv_obj_set_style_text_color(title, colour, 0);
    }

    // Takes the space between the title and the buttons, and scrolls when the text doesn't fit
    lv_obj_t* body = lv_obj_create(parent);
    lv_obj_remove_style_all(body);
    lv_obj_set_width(body, LV_PCT(100));
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);

    lv_obj_t* message = lv_label_create(body);
    lv_obj_set_width(message, LV_PCT(100));
    lv_obj_set_style_text_align(message, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(message,
        tr("This browser is an experiment. A bug could let a harmful website take full control of this device "
           "and steal your personal details, passwords and more."));

    lv_obj_t* buttons = lv_obj_create(parent);
    lv_obj_remove_style_all(buttons);
    lv_obj_set_size(buttons, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(buttons, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(buttons, spacing, 0);
    lv_obj_set_style_pad_row(buttons, spacing, 0);

    // "Exit" comes first, so that it has the focus: a stray Enter doesn't accept
    lv_obj_t* exit = lv_button_create(buttons);
    lv_label_set_text(lv_label_create(exit), tr("Exit"));
    lv_obj_add_event_cb(exit, onExit, LV_EVENT_SHORT_CLICKED, ctx);
    lv_obj_t* accept = lv_button_create(buttons);
    lv_label_set_text(lv_label_create(accept), tr("I accept"));
    lv_obj_add_event_cb(accept, onWarningAccepted, LV_EVENT_SHORT_CLICKED, ctx);
    lvgl_grid_navigation_add(buttons);
    lvgl_grid_navigation_focus_without_touch(buttons, exit);

    // Keys can only scroll what has the focus: a long text is added after the buttons, so that "Exit" keeps it
    lv_obj_update_layout(parent);
    // Centred with padding: flex centring would put the start of a long text out of reach
    const int32_t room = lv_obj_get_height(body) - lv_obj_get_height(message);
    if (room > 0) {
        lv_obj_set_style_pad_top(body, room / 2, 0);
    } else if (lv_obj_get_scroll_bottom(body) > 0 && lv_group_get_default() != nullptr) {
        lv_group_add_obj(lv_group_get_default(), body);
    }
}

void onDownloadPressed(lv_event_t* e) {
    const auto id = reinterpret_cast<uintptr_t>(lv_obj_get_user_data(lv_event_get_current_target_obj(e)));
    queue(contextOf(e), ActionType::DownloadMenu, static_cast<int32_t>(id));
}

void onClearDownloads(lv_event_t* e) {
    queue(contextOf(e), ActionType::ClearDownloads);
}

/** The newest first */
void createDownloadsScreen(Context* ctx, lv_obj_t* parent) {
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(parent, 0, 0);
    lv_obj_set_style_pad_row(parent, 0, 0);

    lv_obj_t* toolbar = window_manager_toolbar_create(parent, ctx->appInstanceId, tr("Downloads"));
    lvgl_toolbar_set_nav_action(toolbar, LV_SYMBOL_LEFT, onSettingsBack, ctx);
    lvgl_toolbar_add_text_button_action(toolbar, tr("Clear history"), onClearDownloads, ctx);

    const auto& downloads = ctx->downloads.getAll();
    if (downloads.empty()) {
        lv_obj_t* label = lv_label_create(parent);
        lv_obj_set_width(label, LV_PCT(100));
        lv_obj_set_style_pad_all(label, 8, 0);
        lv_label_set_text(label, tr("No downloads. Long press an image, or follow a link to a file."));
        return;
    }

    lv_obj_t* list = lvgl_list_create(parent);
    lv_obj_set_width(list, LV_PCT(100));
    lv_obj_set_flex_grow(list, 1);
    for (size_t i = downloads.size(); i > 0; i--) {
        const web::Download& download = downloads[i - 1];
        lv_obj_t* row = lvgl_list_add_button(list, nullptr, nullptr);
        lv_obj_set_height(row, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(row, 0, 0);
        lv_obj_set_user_data(row, reinterpret_cast<void*>(static_cast<uintptr_t>(download.id)));
        lv_obj_add_event_cb(row, onDownloadPressed, LV_EVENT_SHORT_CLICKED, ctx);
        createBookmarkLabel(row, download.getName(), FONT_SIZE_DEFAULT);
        createBookmarkLabel(row, downloadStatus(ctx, download), FONT_SIZE_SMALL);
        ctx->downloadRows.push_back({ download.id, lv_obj_get_child(row, -1) });
    }
}

/** Shows the progress without rebuilding the list, which would lose the position */
void updateDownloadRows(Context* ctx) {
    for (const auto& row : ctx->downloadRows) {
        const web::Download* download = ctx->downloads.find(row.id);
        if (download != nullptr) lv_label_set_text(row.status, downloadStatus(ctx, *download).c_str());
    }
}

/** Takes over what the settings widgets show. Requires the LVGL lock. */
void applySettings(Context* ctx) {
    if (ctx->startDropdown == nullptr) return;
    ctx->startMode = static_cast<StartMode>(lv_dropdown_get_selected(ctx->startDropdown));
    ctx->customUrl = lv_textarea_get_text(ctx->customInput);
    const int zoom = (static_cast<int>(lv_dropdown_get_selected(ctx->zoomDropdown)) + 1) * ZOOM_STEP;
    if (zoom != ctx->zoom) ctx->zoomChosen = true;
    ctx->zoom = zoom;
    if (ctx->startMode == StartMode::Custom) lv_obj_remove_flag(ctx->customInput, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(ctx->customInput, LV_OBJ_FLAG_HIDDEN);
}

void forgetWidgets(Context* ctx) {
    // Only the page screen sets them again
    system_bars_set_page_button_callbacks(nullptr, nullptr, nullptr);
    system_bars_set_page_buttons_visible(false);
    ctx->pageView.destroy();
    if (ctx->address != nullptr) {
        lv_obj_remove_event_cb(ctx->address, onAddressDefocused);
        lv_obj_remove_event_cb(lv_obj_get_parent(ctx->address), onAddressDefocused);
    }
    ctx->address = nullptr;
    ctx->back = nullptr;
    ctx->forward = nullptr;
    ctx->progress = nullptr;
    ctx->status = nullptr;
    ctx->startDropdown = nullptr;
    ctx->customInput = nullptr;
    ctx->zoomDropdown = nullptr;
    ctx->downloadRows.clear();
}

void createScreen(Context* ctx) {
    switch (ctx->screen) {
        case Screen::Warning:
            createWarningScreen(ctx, ctx->root);
            break;
        case Screen::Page:
            if (isUltraWide()) createSideBarScreen(ctx, ctx->root);
            else createBrowserScreen(ctx, ctx->root);
            break;
        case Screen::Settings:
            createSettingsScreen(ctx, ctx->root);
            break;
        case Screen::Bookmarks:
            createBookmarksScreen(ctx, ctx->root);
            break;
        case Screen::Downloads:
            createDownloadsScreen(ctx, ctx->root);
            break;
    }
}

/** Switches screens, or shows changes of the current one. Requires the LVGL lock. */
void rebuildUi(Context* ctx) {
    if (ctx->root == nullptr) return;
    forgetWidgets(ctx);
    lv_obj_clean(ctx->root);
    createScreen(ctx);
}

/** Starts or asks about saving to what the file dialog returned */
void saveTo(Context* ctx, std::string path) {
    if (path.empty()) return;

    struct stat info {};
    const bool exists = stat(path.c_str(), &info) == 0;
    if (exists && S_ISDIR(info.st_mode)) {
        while (path.size() > 1 && path.back() == '/') path.pop_back();
        queueDownload(ctx, ctx->downloads.freeTarget(path + "/" + ctx->save.name));
    } else {
        // A typed name without an extension gets the file's
        const size_t dot = ctx->save.name.rfind('.');
        if (!exists && dot != std::string::npos && path.find('.', path.rfind('/') + 1) == std::string::npos) {
            path += ctx->save.name.substr(dot);
        }
        if (stat(path.c_str(), &info) == 0) {
            ctx->save.path = path;
            showQuestion(ctx, Dialog::ReplaceFile, tr("Replace file"), filled(tr("Replace %s?"), path.substr(path.rfind('/') + 1)));
            if (ctx->dialog == Dialog::None) ctx->notice = tr("Not saved: the file exists");
        } else {
            queueDownload(ctx, path);
        }
    }
}

}

/** @param button the field of the button that was used, or web::NO_FIELD */
void submitForm(Context* ctx, uint16_t form, uint16_t button) {
    const auto page = ctx->pageView.getPage();
    if (page == nullptr) return;
    web::FormRequest request;
    switch (web::formRequest(page->document, form, button, request)) {
        case web::SubmitError::None:
            if (request.post) sendForm(ctx, request.url, request.body, -1, 0);
            else navigate(ctx, request.url, LoadMode::Normal, -1, 0);
            break;
        case web::SubmitError::Unsupported:
            ctx->notice = tr("This kind of form isn't supported");
            break;
        case web::SubmitError::Password:
            ctx->notice = tr("Sign-in forms aren't supported");
            break;
        case web::SubmitError::Action:
            ctx->notice = tr("This form can't be sent");
            break;
    }
}

void activateField(Context* ctx, uint16_t index) {
    const auto page = ctx->pageView.getPage();
    if (page == nullptr || ctx->screen != Screen::Page || index >= page->document.getFields().size()) return;
    const web::Field& field = page->document.getFields()[index];
    ctx->fieldPage = page;
    ctx->field = index;
    ctx->notice.clear();
    const std::string title = !field.placeholder.empty() ? web::toStd(field.placeholder) : web::toStd(field.name);
    switch (field.type) {
        case web::FieldType::Text:
            ctx->dialog = Dialog::FieldText;
            if (window_manager_input_dialog(ctx->appInstanceId, tr("Form"), title.empty() ? tr("Text") : title.c_str(),
                    web::toStd(field.value).c_str(), tr("OK"), tr("Cancel"), onDialogText, ctx) != ERROR_NONE) {
                ctx->dialog = Dialog::None;
            }
            break;
        case web::FieldType::Select: {
            // A selection with one item doesn't show, and there is nothing to choose
            if (field.labels.size() < 2) break;
            std::vector<std::string> options;
            std::vector<const char*> labels;
            for (const auto& label : field.labels) options.push_back(web::toStd(label));
            for (const auto& option : options) labels.push_back(option.c_str());
            ctx->dialog = Dialog::FieldSelect;
            if (window_manager_selection_dialog_with_icons(ctx->appInstanceId, title.empty() ? tr("Choose") : title.c_str(), labels.data(),
                    nullptr, static_cast<uint32_t>(labels.size()), onDialogResult, ctx) != ERROR_NONE) {
                ctx->dialog = Dialog::None;
            }
            break;
        }
        case web::FieldType::Checkbox:
        case web::FieldType::Radio:
            page->document.toggle(index);
            ctx->pageView.refresh();
            break;
        case web::FieldType::Submit:
            submitForm(ctx, field.form, index);
            break;
        case web::FieldType::Password:
            ctx->notice = tr("Sign-in forms aren't supported");
            break;
        case web::FieldType::Hidden:
            break;
    }
}

/** What a dialog about a field returned. Ignored when another page is on screen by now. */
void setFieldText(Context* ctx, const std::string& text) {
    const auto page = ctx->pageView.getPage();
    if (page == nullptr || page != ctx->fieldPage || ctx->field >= page->document.getFields().size()) return;
    page->document.setValue(ctx->field, text);
    ctx->pageView.refresh();
    // A form without a button is sent by entering its text, as search boxes are
    const uint16_t form = page->document.getFields()[ctx->field].form;
    if (web::formButton(page->document, form) == web::NO_FIELD) submitForm(ctx, form, web::NO_FIELD);
}

void browserCreateWidgets(lv_obj_t* parent, void* userData) {
    auto* ctx = static_cast<Context*>(userData);
    ctx->root = parent;
    createScreen(ctx);
}

void browserDestroyWidgets(void* userData) {
    auto* ctx = static_cast<Context*>(userData);
    // The text field is saved when the window goes away while the settings are open
    if (ctx->screen == Screen::Settings) {
        applySettings(ctx);
        saveSettings(ctx);
    }
    forgetWidgets(ctx);
    ctx->root = nullptr;
}

void browserRunActions(Context* ctx) {
    lvgl_lock();
    std::vector<Action> actions;
    actions.swap(ctx->actions);
    for (const Action& action : actions) {
        switch (action.type) {
            case ActionType::StartModeChanged:
                applySettings(ctx);
                break;
            case ActionType::CloseScreen:
                if (ctx->screen == Screen::Page || ctx->screen == Screen::Warning) break;
                if (ctx->screen == Screen::Settings) {
                    applySettings(ctx);
                    saveSettings(ctx);
                }
                ctx->screen = Screen::Page;
                rebuildUi(ctx);
                break;
            case ActionType::ImageMenu: {
                // A selection with one item doesn't show, so there is always a second one
                const bool linked = !ctx->menuLink.empty();
                const char* labels[] = { tr("Save as..."), linked ? tr("Open link") : tr("Close") };
                const char* icons[] = { LVGL_ICON_SHARED_SAVE_AS, linked ? LVGL_ICON_SHARED_LINK : LVGL_ICON_SHARED_CLOSE };
                showSelection(ctx, Dialog::ImageMenu, tr("Image"), labels, icons);
                break;
            }
            case ActionType::DownloadMenu:
                if (ctx->screen == Screen::Downloads) showDownloadMenu(ctx, static_cast<uint32_t>(action.value));
                break;
            case ActionType::ClearDownloads:
                ctx->downloads.clearFinished();
                rebuildUi(ctx);
                break;
            case ActionType::AcceptWarning:
                if (ctx->screen != Screen::Warning) break;
                saveWarningAccepted(ctx);
                ctx->screen = Screen::Page;
                rebuildUi(ctx);
                navigate(ctx, ctx->initialUrl, LoadMode::Normal, -1, 0);
                break;
            case ActionType::OpenBookmark: {
                if (ctx->screen != Screen::Bookmarks || action.value < 0 ||
                    action.value >= static_cast<int32_t>(ctx->bookmarks.getAll().size())) break;
                const std::string url = ctx->bookmarks.getAll()[action.value].url;
                ctx->screen = Screen::Page;
                rebuildUi(ctx);
                navigate(ctx, url, LoadMode::Normal, -1, 0);
                break;
            }
            case ActionType::BookmarkMenu:
                if (ctx->screen == Screen::Bookmarks && action.value >= 0) showBookmarkMenu(ctx, action.value);
                break;
            case ActionType::EditAddress: {
                const std::string url = ctx->current >= 0 ? ctx->history[ctx->current].url : "";
                showAddressDialog(ctx, addressFor(ctx, url));
                break;
            }
            case ActionType::Go: {
                const std::string url = web::urlFromInput(action.text);
                if (url.empty()) break;
                ctx->pageView.focus();
                // The address of the current page loads it again in its history entry, instead of adding one
                const bool same = ctx->current >= 0 && ctx->history[ctx->current].url == url;
                navigate(ctx, url, LoadMode::Normal, same ? ctx->current : -1, 0);
                break;
            }
            case ActionType::Back:
                goTo(ctx, ctx->current - 1);
                break;
            case ActionType::Forward:
                goTo(ctx, ctx->current + 1);
                break;
            case ActionType::Overflow:
                showOverflow(ctx);
                break;
            case ActionType::Follow:
                follow(ctx, action.text);
                break;
            case ActionType::FileSelected:
                saveTo(ctx, action.text);
                break;
            case ActionType::Field:
                if (action.page == ctx->pageView.getPage()) activateField(ctx, static_cast<uint16_t>(action.value));
                break;
            case ActionType::DialogResult: {
                const Dialog dialog = ctx->dialog;
                ctx->dialog = Dialog::None;
                if (dialog == Dialog::ImageMenu && action.value == 0) {
                    ctx->save = { ctx->menuImage, web::downloadName(ctx->menuImage, "", ""), "" };
                    chooseTarget(ctx);
                } else if (dialog == Dialog::ImageMenu && action.value == 1 && !ctx->menuLink.empty()) {
                    follow(ctx, ctx->menuLink);
                } else if (dialog == Dialog::OfferDownload && action.value == 0) {
                    chooseTarget(ctx);
                } else if (dialog == Dialog::FieldSelect && action.value >= 0) {
                    if (ctx->pageView.getPage() == ctx->fieldPage && ctx->fieldPage != nullptr) {
                        ctx->fieldPage->document.select(ctx->field, static_cast<size_t>(action.value));
                        ctx->pageView.refresh();
                    }
                } else if (dialog == Dialog::Resubmit && action.value == 0) {
                    if (ctx->resubmitIndex >= 0 && ctx->resubmitIndex < static_cast<int>(ctx->history.size())) {
                        const HistoryEntry entry = ctx->history[ctx->resubmitIndex];
                        if (entry.post) sendForm(ctx, entry.url, entry.body, ctx->resubmitIndex, ctx->resubmitScroll);
                    }
                } else if (dialog == Dialog::ReplaceFile && action.value == 0) {
                    queueDownload(ctx, ctx->save.path);
                } else if (dialog == Dialog::DownloadMenu && action.value >= 0) {
                    const web::Download* download = ctx->downloads.find(ctx->targetDownload);
                    if (download == nullptr) break;
                    if (!ctx->downloadMenuFinished) {
                        // "Close" does nothing. isFetchUnwanted() stops the task when this was the active one.
                        if (action.value != 0 || download->isFinished()) break;
                        ctx->downloads.setState(download->id, web::DownloadState::Cancelled);
                    } else if (action.value == 0) {
                        showQuestion(ctx, Dialog::DeleteFile, tr("Delete file"), filled(tr("Delete %s?"), download->getName()));
                        break;
                    } else {
                        ctx->downloads.remove(download->id);
                    }
                    rebuildUi(ctx);
                } else if (dialog == Dialog::DeleteFile && action.value == 0) {
                    const web::Download* download = ctx->downloads.find(ctx->targetDownload);
                    if (download == nullptr) break;
                    // Only what was saved: a failed download has no file of its own
                    // Only a file that is known to be absent counts as removed
                    if (download->state == web::DownloadState::Done && remove(download->path.c_str()) != 0 && errno != ENOENT) {
                        // Stays listed, to try again
                        showQuestion(ctx, Dialog::None, tr("Delete file"), filled(tr("Can't delete %s"), download->getName()), false);
                        break;
                    }
                    ctx->downloads.remove(download->id);
                    rebuildUi(ctx);
                } else if (dialog == Dialog::Overflow && action.value >= 0 && action.value < static_cast<int32_t>(ctx->overflowItems.size())) {
                    runOverflowItem(ctx, ctx->overflowItems[action.value]);
                } else if (dialog == Dialog::BookmarkMenu && action.value == 0 &&
                           ctx->bookmarkIndex < ctx->bookmarks.getAll().size()) {
                    showNameDialog(ctx, Dialog::RenameBookmark, tr("Rename bookmark"), ctx->bookmarks.getAll()[ctx->bookmarkIndex].name);
                } else if (dialog == Dialog::BookmarkMenu && action.value == 1) {
                    ctx->bookmarks.remove(ctx->bookmarkIndex);
                    rebuildUi(ctx);
                }
                break;
            }
            case ActionType::DialogText: {
                const Dialog dialog = ctx->dialog;
                ctx->dialog = Dialog::None;
                if (dialog == Dialog::AddBookmark) {
                    ctx->bookmarks.add(ctx->bookmarkUrl, action.text);
                } else if (dialog == Dialog::RenameBookmark) {
                    ctx->bookmarks.rename(ctx->bookmarkIndex, action.text);
                    rebuildUi(ctx);
                } else if (dialog == Dialog::FieldText) {
                    setFieldText(ctx, action.text);
                } else if (dialog == Dialog::Address) {
                    const std::string url = web::urlFromInput(action.text);
                    if (!url.empty()) navigate(ctx, url, LoadMode::Normal, -1, 0);
                }
                break;
            }
        }
    }
    // What ran may have been stopped, replaced or cancelled
    const bool cancel = isFetchUnwanted(ctx);
    lvgl_unlock();
    if (cancel) ctx->fetcher.cancel();
    applyZoom(ctx);
    browserOnLoad(ctx);
}

void browserOnLoad(Context* ctx) {
    // Joined without the LVGL lock, which the fetch task may be waiting for
    const bool ended = ctx->fetcher.isBusy() && ctx->fetcher.isDone();
    const bool wasDownload = ended && ctx->fetcher.isDownloading();
    if (ended) ctx->fetcher.join();

    lvgl_lock();
    Navigation& navigation = ctx->navigation;
    if (wasDownload) {
        const web::Download* download = ctx->downloads.find(ctx->activeDownload);
        const bool saved = ctx->fetcher.isDownloadSaved();
        // A cancel that came too late doesn't undo a saved file. Otherwise cancelling already set the state.
        if (download != nullptr && (saved || download->state == web::DownloadState::Active)) {
            ctx->notice = filled(saved ? tr("Saved %s") : tr("Download failed: %s"), download->getName());
            ctx->downloads.setState(download->id, saved ? web::DownloadState::Done : web::DownloadState::Failed,
                saved ? ctx->fetcher.getDownloadedBytes() : 0);
        }
        ctx->activeDownload = 0;
        if (ctx->screen == Screen::Downloads) rebuildUi(ctx);
    }
    if (navigation.active && navigation.started && !ctx->fetcher.isDownloading() && !ctx->fetcher.isLoadingImages()) {
        const std::shared_ptr<Page> page = ctx->fetcher.getPage();
        if (ended && !page->downloadUrl.empty()) {
            // Nothing to show: the page stays, and the file is offered
            ctx->save = { page->downloadUrl, page->downloadName, "" };
            navigation.active = false;
            showQuestion(ctx, Dialog::OfferDownload, tr("Download"), filled(tr("Would you like to download %s?"), page->downloadName));
        } else if (!navigation.shown && (ended || !page->document.getBlocks().empty())) {
            // A load that ends without anything to show, leaves the previous page
            if (!page->document.getBlocks().empty()) {
                const std::string anchor = anchorOf(*page, navigation.url);
                const std::string url = anchor.empty() ? page->url : web::withoutFragment(page->url) + "#" + anchor;
                commit(ctx, page, url, navigation.index, navigation.scroll);
                // Not when a redirect turned the answer into an ordinary page
                if (navigation.post && page->post) {
                    ctx->history[ctx->current].post = true;
                    ctx->history[ctx->current].body = navigation.body;
                }
                navigation.shown = true;
            }
        } else if (navigation.shown) {
            ctx->pageView.refresh();
        }
        if (ended) {
            if (navigation.shown) {
                ctx->pageView.refresh();
                const std::string anchor = anchorOf(*page, navigation.url);
                if (!anchor.empty() && navigation.scroll == 0) ctx->pageView.scrollToAnchor(anchor);
            }
            navigation.active = false;
        }
    }
    if (ctx->fetcher.isLoadingImages()) {
        if (ctx->fetcher.getPage() == ctx->pageView.getPage()) ctx->pageView.refresh();
        else if (ended) releaseImages(ctx);
    }
    if (ctx->clearCacheWanted && !ctx->fetcher.isBusy()) {
        ctx->fetcher.clearCache();
        ctx->clearCacheWanted = false;
    }
    startNavigation(ctx);
    startDownload(ctx);
    startImages(ctx);
    updateDownloadRows(ctx);
    updateChrome(ctx);
    lvgl_unlock();
}
