#include "App.h"
#include "core/Catalog.h"

#include <AppLocalisation.h>

#include <lvgl/lvgl.h>
#include <lvgl_window_manager/dialog.h>

#include <algorithm>
#include <cstring>

namespace {

void onFilterResult(int32_t index, void* userData) {
    lvgl_lock();
    pushAction(static_cast<App*>(userData), ActionType::FilterChosen, index);
    lvgl_unlock();
}

void onDeleteResult(int32_t button, void* userData) {
    lvgl_lock();
    pushAction(static_cast<App*>(userData), ActionType::DeleteChosen, button);
    lvgl_unlock();
}

/** Puts @a value where the translated text has "%s" */
void fill(std::string& text, const std::string& value) {
    const auto at = text.find("%s");
    if (at != std::string::npos) text.replace(at, 2, value);
}

void showFilter(App* app) {
    std::vector<std::string> labels = { tr("All feeds") };
    app->filterIds = { 0 };
    for (const auto& source : app->store.sources) {
        if (!source.enabled) continue;
        size_t unread = 0;
        for (const auto& item : source.items) {
            if (!item.read) unread++;
        }
        labels.push_back(source.name + (unread > 0 ? " (" + std::to_string(unread) + ")" : ""));
        app->filterIds.push_back(source.id);
    }
    labels.push_back(tr("Mark all read"));
    std::vector<const char*> items;
    for (const auto& label : labels) items.push_back(label.c_str());
    app->dialogOpen = window_manager_selection_dialog(app->appInstanceId, tr("Show"), items.data(), items.size(), onFilterResult, app) == ERROR_NONE;
}

void markAllRead(App* app) {
    for (auto& source : app->store.sources) {
        if (app->filter != 0 && source.id != app->filter) continue;
        for (auto& item : source.items) item.read = true;
        app->store.saveItems(source);
    }
}

void openItem(App* app, size_t index) {
    if (index >= app->shown.size()) return;
    app->current = index;
    app->focusedItem = static_cast<int32_t>(index);
    app->view = View::Article;
    auto* source = app->store.find(app->shown[index].sourceId);
    if (source == nullptr) return;
    for (auto& item : source->items) {
        if (item.key == app->shown[index].key && !item.read) {
            item.read = true;
            app->store.saveItems(*source);
        }
    }
}

void openForm(App* app, uint32_t id) {
    const auto* source = app->store.find(id);
    app->formReturn = app->view;
    app->editId = source != nullptr ? id : 0;
    app->formUrl = source != nullptr ? source->url : "https://";
    app->formName = source != nullptr ? source->name : "";
    app->formMessage.clear();
    app->formError = false;
    app->view = View::Form;
}

void openCatalog(App* app) {
    app->catalogReturn = app->view;
    app->focusedKnown = -1;
    app->category = "";
    app->focusCategory = false;
    app->toast.clear();
    app->view = View::Catalog;
}

/** The view after a feed was added or changed in the form */
View afterForm(const App* app) {
    return app->formReturn == View::Catalog ? app->catalogReturn : app->formReturn;
}

/** @return false when nothing changed */
bool addKnown(App* app, int32_t index) {
    const auto& known = rss::KNOWN_FEEDS[index];
    for (const auto& source : app->store.sources) {
        if (source.url == known.url) return false;
    }
    app->focusedKnown = index;
    app->focusCategory = false;
    if (app->store.sources.size() >= rss::MAX_FEEDS) {
        app->toast = tr("No room for more feeds");
        return true;
    }
    app->focusedSource = app->store.add(known.name, known.url).id;
    if (!app->store.saveSources()) app->toast = tr("Can't save the feed to storage");
    app->filter = 0;
    app->unfetched.push_back(app->focusedSource);
    return true;
}

void setFormMessage(App* app, const std::string& message, bool error) {
    app->formMessage = message;
    app->formError = error;
    render(app);
}

/** @return true when the address has to be fetched first, filling @a request */
bool save(App* app, FetchRequest& request) {
    if (app->urlInput == nullptr || app->validating) return false;
    app->formUrl = lv_textarea_get_text(app->urlInput);
    app->formName = lv_textarea_get_text(app->nameInput);
    const auto url = rss::normalizeUrl(app->formUrl);
    if (!rss::isValidUrl(url)) {
        setFormMessage(app, tr("Enter a web address"), true);
        return false;
    }
    for (const auto& source : app->store.sources) {
        if (source.url == url && source.id != app->editId) {
            setFormMessage(app, tr("This feed was added already"), true);
            return false;
        }
    }
    auto* existing = app->store.find(app->editId);
    if (existing != nullptr && existing->url == url) {
        const std::string previous = existing->name;
        if (!app->formName.empty()) existing->name = app->formName;
        if (!app->store.saveSources()) {
            existing->name = previous;
            setFormMessage(app, tr("Can't save the feed to storage"), true);
            return false;
        }
        app->view = afterForm(app);
        render(app);
        return false;
    }
    if (existing == nullptr && app->store.sources.size() >= rss::MAX_FEEDS) {
        setFormMessage(app, tr("No room for more feeds"), true);
        return false;
    }
    app->formUrl = url;
    app->validating = true;
    setFormMessage(app, tr("Checking feed..."), false);
    request = { app->editId, url };
    return true;
}

/** @return true when a check of the form's address has to be cancelled */
bool goBack(App* app) {
    const bool cancel = app->validating;
    app->validating = false;
    switch (app->view) {
        case View::Form: app->view = app->formReturn; break;
        case View::Catalog: app->view = app->catalogReturn; break;
        case View::Article:
        case View::Feeds: app->view = View::Headlines; break;
        case View::Headlines: break;
    }
    return cancel;
}

void addValidated(App* app, FetchResult& result) {
    app->validating = false;
    if (!result.error.empty()) {
        setFormMessage(app, result.error, true);
        return;
    }
    auto* source = app->store.find(app->editId);
    std::string name = app->formName;
    if (name.empty()) name = result.title;
    if (name.empty()) name = app->formUrl.substr(app->formUrl.find("://") + 3);
    if (source == nullptr) {
        source = &app->store.add(name, app->formUrl);
    } else {
        source->name = name;
        source->url = app->formUrl;
        source->items.clear();
    }
    rss::Store::update(*source, std::move(result.items));
    app->focusedSource = source->id;
    const bool saved = app->store.saveSources() && app->store.saveItems(*source);
    if (!saved) app->toast = tr("Can't save the feed to storage");
    app->view = afterForm(app);
    render(app);
}

}

/** True when a refresh would fetch an added feed: another feed may be selected, which keeps it waiting */
static bool hasUnfetched(App* app) {
    for (const uint32_t id : app->unfetched) {
        const auto* source = app->store.find(id);
        if (source != nullptr && source->enabled && (app->filter == 0 || app->filter == id)) return true;
    }
    return false;
}

void refresh(App* app) {
    std::vector<FetchRequest> requests;
    lvgl_lock();
    for (const auto& source : app->store.sources) {
        if (source.enabled && (app->filter == 0 || app->filter == source.id)) {
            requests.push_back({ source.id, source.url });
        }
    }
    const bool allowed = !app->validating && !requests.empty();
    lvgl_unlock();
    if (!allowed || app->fetcher.isBusy()) return;
    std::vector<uint32_t> fetched;
    for (const auto& request : requests) fetched.push_back(request.sourceId);
    app->fetcher.start(std::move(requests));
    lvgl_lock();
    for (const uint32_t id : fetched) {
        app->unfetched.erase(std::remove(app->unfetched.begin(), app->unfetched.end(), id), app->unfetched.end());
    }
    app->toast.clear();
    render(app);
    lvgl_unlock();
}

void handleFetch(App* app) {
    if (!app->fetcher.isBusy() && !app->fetcher.isDone()) return;
    if (!app->fetcher.isDone()) {
        lvgl_lock();
        if (app->progress != nullptr) {
            lv_bar_set_value(app->progress, static_cast<int32_t>(app->fetcher.getCompleted()), LV_ANIM_OFF);
        }
        lvgl_unlock();
        return;
    }
    auto results = app->fetcher.finish();
    bool wantsRefresh = false;
    lvgl_lock();
    if (app->validating) {
        if (!results.empty()) addValidated(app, results.front());
    } else {
        for (auto& result : results) {
            auto* source = app->store.find(result.sourceId);
            if (source == nullptr) continue;
            if (!result.error.empty()) {
                app->toast = source->name + ": " + result.error;
                continue;
            }
            rss::Store::update(*source, std::move(result.items));
            app->store.saveItems(*source);
        }
        // Elsewhere, the view isn't affected and may hold a position or input
        if (app->view == View::Headlines) render(app);
    }
    // Feeds that were added while this fetch ran
    if (app->view == View::Headlines && hasUnfetched(app)) wantsRefresh = true;
    lvgl_unlock();
    if (wantsRefresh) refresh(app);
}

void handleActions(App* app) {
    lvgl_lock();
    std::vector<Action> actions;
    actions.swap(app->actions);
    lvgl_unlock();

    for (const auto& action : actions) {
        bool wantsRefresh = false;
        bool wantsCancel = false;
        bool wantsFetch = false;
        FetchRequest request;

        lvgl_lock();
        bool changed = true;
        switch (action.type) {
            case ActionType::Back:
                wantsCancel = goBack(app);
                break;
            case ActionType::Refresh:
                wantsRefresh = true;
                changed = false;
                break;
            case ActionType::ShowFilter:
                if (!app->dialogOpen) showFilter(app);
                changed = false;
                break;
            case ActionType::FilterChosen: {
                app->dialogOpen = false;
                const auto index = action.value;
                if (index >= 0 && index < static_cast<int32_t>(app->filterIds.size())) {
                    app->filter = app->filterIds[index];
                    app->focusedItem = 0;
                } else if (index == static_cast<int32_t>(app->filterIds.size())) {
                    markAllRead(app);
                } else {
                    changed = app->renderPending;
                }
                break;
            }
            case ActionType::ShowFeeds:
                app->view = View::Feeds;
                break;
            case ActionType::AddFeed:
                openCatalog(app);
                break;
            case ActionType::AddKnown:
                changed = addKnown(app, action.value);
                break;
            case ActionType::SelectCategory:
                // The value is a feed of the category, or -1 for all
                app->category = action.value < 0 ? "" : rss::KNOWN_FEEDS[action.value].category;
                app->focusedKnown = -1;
                app->focusCategory = true;
                break;
            case ActionType::EnterAddress:
                openForm(app, 0);
                break;
            case ActionType::EditFeed:
                openForm(app, action.value);
                break;
            case ActionType::ToggleFeed:
                if (auto* source = app->store.find(action.value)) {
                    source->enabled = !source->enabled;
                    app->focusedSource = source->id;
                    app->store.saveSources();
                }
                break;
            case ActionType::Save:
                wantsFetch = save(app, request);
                changed = false;
                break;
            case ActionType::AskDelete: {
                changed = false;
                const auto* source = app->store.find(app->editId);
                if (source == nullptr || app->dialogOpen) break;
                std::string title = tr("Delete \"%s\"?");
                fill(title, source->name);
                // The first button gets the focus
                const char* const buttons[] = { tr("Cancel"), tr("Delete") };
                app->dialogOpen = window_manager_alert_dialog(app->appInstanceId, title.c_str(),
                    tr("Its cached articles are removed too."), buttons, 2, onDeleteResult, app) == ERROR_NONE;
                break;
            }
            case ActionType::DeleteChosen:
                app->dialogOpen = false;
                changed = app->renderPending;
                if (action.value == 1) {
                    wantsCancel = app->validating;
                    app->validating = false;
                    app->unfetched.erase(std::remove(app->unfetched.begin(), app->unfetched.end(), app->editId), app->unfetched.end());
                    app->store.remove(app->editId);
                    app->store.saveSources();
                    app->view = View::Feeds;
                    changed = true;
                }
                break;
            case ActionType::OpenItem:
                openItem(app, action.value);
                break;
            case ActionType::Previous:
                if (app->view == View::Article && app->current > 0) openItem(app, app->current - 1);
                else changed = false;
                break;
            case ActionType::Next:
                if (app->view == View::Article && app->current + 1 < app->shown.size()) openItem(app, app->current + 1);
                else changed = false;
                break;
        }
        if (app->view == View::Headlines && !app->fetcher.isBusy() && hasUnfetched(app)) wantsRefresh = true;
        // The form still has the typed text, which rebuilding it would lose
        if (changed) render(app);
        lvgl_unlock();

        // Without the lock, as these wait for the fetch task
        if (wantsCancel) app->fetcher.cancel();
        if (wantsFetch) {
            app->fetcher.start({ request });
        }
        if (wantsRefresh) refresh(app);
    }
}
