#pragma once

#include "Bookmarks.h"
#include "Downloads.h"
#include "Fetcher.h"
#include "PageView.h"
#include "ZoomFonts.h"

#include <app/instance.h>
#include <tactility/concurrent/task_event_group.h>

#include <lvgl.h>

#include <memory>
#include <string>
#include <vector>

/** What the user did. Widgets and dialogs queue these, and the app task carries them out. */
enum class ActionType {
    Go,
    Back,
    Forward,
    Overflow,
    Follow,
    DialogResult,
    DialogText,
    CloseScreen,
    StartModeChanged,
    OpenBookmark,
    BookmarkMenu,
    AcceptWarning,
    EditAddress,
    ImageMenu,
    DownloadMenu,
    ClearDownloads,
    /** The file dialog closed, with the picked path or an empty one */
    FileSelected,
    /** A form field of the page was clicked or entered */
    Field,
};

enum class Screen {
    /** Shown at start, until the risks are accepted */
    Warning,
    Page,
    Settings,
    Bookmarks,
    Downloads,
};

/** What the browser opens with, and what Home goes to. The values are saved. */
enum class StartMode {
    Empty,
    BuiltIn,
    Custom,
};

struct Action {
    ActionType type;
    int32_t value = 0;
    std::string text;
    /** The page that a field action is about */
    std::shared_ptr<Page> page = nullptr;
};

enum class Dialog {
    None,
    Overflow,
    Address,
    AddBookmark,
    BookmarkMenu,
    RenameBookmark,
    ImageMenu,
    OfferDownload,
    ReplaceFile,
    DownloadMenu,
    DeleteFile,
    FieldText,
    FieldSelect,
    Resubmit,
};

enum class OverflowItem {
    Reload,
    Stop,
    Home,
    Forward,
    LinkAddress,
    ClearCache,
    AddBookmark,
    ManageBookmarks,
    Downloads,
    Settings,
};

struct HistoryEntry {
    std::string url;
    int32_t scroll = 0;
    /** The page is the answer to a form: showing it again, once it was freed, sends the body again */
    bool post = false;
    std::string body;
    /** Kept for the entries near the current one */
    std::shared_ptr<Page> page;
};

/** A file that the user wants to save, while they choose where */
struct SaveRequest {
    std::string url;
    std::string name;
    /** Chosen, waiting for the confirmation to replace what is there */
    std::string path;
};

/** The row of a download on the downloads screen */
struct DownloadRow {
    uint32_t id;
    lv_obj_t* status;
};

/** A page that is being loaded, or waits for the previous load to end */
struct Navigation {
    bool active = false;
    bool started = false;
    std::string url;
    LoadMode mode = LoadMode::Normal;
    /** The history entry to show it in, or -1 to add one */
    int index = -1;
    int32_t scroll = 0;
    /** True once the page is on screen and in history */
    bool shown = false;
    /** Sends a form */
    bool post = false;
    std::string body;
};

struct Context {
    AppInstanceId appInstanceId = 0;
    TaskEventGroup* eventGroup = nullptr;
    uint32_t actionBit = 0;
    uint32_t loadBit = 0;

    // Everything below is guarded by the LVGL lock
    Limits limits {};
    Fetcher fetcher;
    PageView pageView;
    std::vector<Action> actions;
    std::vector<HistoryEntry> history;
    int current = -1;
    Navigation navigation;
    bool clearCacheWanted = false;
    Dialog dialog = Dialog::None;
    std::vector<OverflowItem> overflowItems;

    StartMode startMode = StartMode::BuiltIn;
    std::string customUrl;
    std::string builtInUrl;
    std::string settingsPath;
    Screen screen = Screen::Page;
    /** The chosen zoom of pages in percent, and the one that the fonts are for */
    int zoom = 100;
    /** True when the user chose the zoom: only then it is saved, and the screen's default doesn't apply */
    bool zoomChosen = false;
    int appliedZoom = 100;
    ZoomFonts fonts;
    std::string fontPath;
    /** What to open once the warning is accepted */
    std::string initialUrl;
    /** What the address field was last set to, so that typing isn't overwritten */
    std::string addressText;
    web::Bookmarks bookmarks;
    /** What the bookmark dialogs are about */
    std::string bookmarkUrl;
    size_t bookmarkIndex = 0;

    web::Downloads downloads;
    /** The download that the fetch task runs, or 0 */
    uint32_t activeDownload = 0;
    /** The one that a dialog is about */
    uint32_t targetDownload = 0;
    /** Its menu was opened after it had ended */
    bool downloadMenuFinished = false;
    SaveRequest save;
    /** The field that a dialog is about, and its page */
    std::shared_ptr<Page> fieldPage;
    uint16_t field = 0;
    /** The history entry that a form would be sent again for, and how far it was scrolled */
    int resubmitIndex = -1;
    int32_t resubmitScroll = 0;
    std::string menuImage;
    std::string menuLink;
    std::string downloadDirectory;
    /** About the last download, until the next navigation */
    std::string notice;

    std::vector<DownloadRow> downloadRows;

    // UI pointers (nulled when the widgets are destroyed)
    lv_obj_t* root = nullptr;
    lv_obj_t* startDropdown = nullptr;
    lv_obj_t* customInput = nullptr;
    lv_obj_t* zoomDropdown = nullptr;
    /** The text field of the top bar, or NULL in the side bar layout */
    lv_obj_t* address = nullptr;
    lv_obj_t* back = nullptr;
    lv_obj_t* forward = nullptr;
    lv_obj_t* progress = nullptr;
    lv_obj_t* status = nullptr;
};

/** Call before the window is created. @a url may be empty. */
void browserInit(Context* ctx, const std::string& url);

/** Builds the widgets of the window. Requires the LVGL lock. */
void browserCreateWidgets(lv_obj_t* parent, Context* ctx);
/** For LV_EVENT_DELETE of the window's root, before the other widgets are deleted */
void browserDestroyWidgets(lv_event_t* event);

/** Carry out what the event bits announce. Call on the app task, without the LVGL lock. */
void browserRunActions(Context* ctx);
void browserOnLoad(Context* ctx);
