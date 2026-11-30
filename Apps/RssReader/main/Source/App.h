#pragma once

#include "Fetcher.h"
#include "core/Store.h"

#include <app/instance.h>
#include <lvgl.h>

#include <string>
#include <vector>

enum class View { Headlines, Article, Feeds, Catalog, Form };

enum class ActionType {
    Back, Refresh, ShowFilter, ShowFeeds, AddFeed, EditFeed, ToggleFeed, Save, AskDelete,
    OpenItem, Previous, Next,
    EnterAddress, AddKnown, SelectCategory,
    FilterChosen, DeleteChosen
};

struct Action {
    ActionType type;
    /** A source id, row index or dialog item */
    int32_t value = 0;
};

struct ItemRef {
    uint32_t sourceId = 0;
    std::string key;
};

/**
 * Widgets only push actions, which the app task handles, so that no widget is deleted from its own event.
 * Everything below is guarded by the LVGL lock, except the fetcher, which belongs to the app task.
 */
struct App {
    AppInstanceId appInstanceId = 0;
    TaskEventGroup* eventGroup = nullptr;
    uint32_t actionBit = 0;
    std::vector<Action> actions;

    rss::Store store;
    Fetcher fetcher;
    /** The fetch is the check of the form's address, instead of a refresh */
    bool validating = false;

    View view = View::Headlines;
    /** The source whose items are shown, 0 for all */
    uint32_t filter = 0;
    /** The items of the headlines in their order */
    std::vector<ItemRef> shown;
    size_t current = 0;
    /** The row that gets the focus when its view is built again */
    int32_t focusedItem = 0;
    uint32_t focusedSource = 0;
    /** The source ids behind the items of the filter dialog */
    std::vector<uint32_t> filterIds;
    bool dialogOpen = false;
    bool renderPending = false;

    /** Where the list of known feeds returns to */
    View catalogReturn = View::Feeds;
    int32_t focusedKnown = -1;
    /** The category of the known feeds that are listed, "" for all */
    const char* category = "";
    /** The pill of the category gets the focus */
    bool focusCategory = false;
    /** The ids of added feeds that weren't fetched yet */
    std::vector<uint32_t> unfetched;

    /** The source in the form, 0 for a new one */
    uint32_t editId = 0;
    View formReturn = View::Feeds;
    std::string formUrl;
    std::string formName;
    std::string formMessage;
    bool formError = false;
    std::string toast;

    // Widgets, nulled when destroyed
    lv_obj_t* container = nullptr;
    /** The scrolling text of the article */
    lv_obj_t* articleBody = nullptr;
    lv_obj_t* progress = nullptr;
    lv_obj_t* urlInput = nullptr;
    lv_obj_t* nameInput = nullptr;
    lv_obj_t* message = nullptr;
    lv_obj_t* saveButton = nullptr;
    lv_obj_t* toastLabel = nullptr;
    lv_timer_t* toastTimer = nullptr;
};

/** Requires the LVGL lock */
void pushAction(App* app, ActionType type, int32_t value = 0);
/** Builds the current view. Requires the LVGL lock. */
void render(App* app);
void createWidgets(lv_obj_t* parent, void* userData);
void destroyWidgets(void* userData);
/** On the app task, without the LVGL lock */
void handleActions(App* app);
void handleFetch(App* app);
void refresh(App* app);
