// SPDX-License-Identifier: GPL-3.0-or-later
#include "App.h"
#include "Pkce.h"
#include "Random.h"
#include "Text.h"

#include <AppLocalisation.h>
#include <Image.h>

#include <app/event.h>
#include <lvgl/lvgl.h>
#include <lvgl_window_manager/dialog.h>

#include <algorithm>
#include <cctype>
#include <optional>

namespace mastodon {
namespace {

/** Older posts aren't loaded past this, to bound the memory */
constexpr size_t MAX_TIMELINE = 60;

bool signedIn(const App* app) {
    return !app->credentials.token.empty();
}

bool isTimeline(Operation operation) {
    return operation == Operation::Home || operation == Operation::Public;
}

void resetPosition(App* app) {
    app->anchor.clear();
    app->anchorOffset = 0;
    app->seen.clear();
    app->markerVersion.clear();
    app->reportedAnchor.clear();
    app->reportedSeen.clear();
    app->newPosts = false;
    app->newerAvailable = false;
    app->newerCursor.clear();
    app->renderedIds.clear();
}

/** Every sign-in registers a client of its own, so a position is not resumed by another account of the server */
std::string positionOwner(const Credentials& credentials) {
    return credentials.origin + '\n' + credentials.clientId;
}

void setNotice(App* app, std::string text, bool error) {
    app->notice = std::move(text);
    app->noticeError = error;
}

void clearNotice(App* app) {
    app->notice.clear();
    app->noticeError = false;
}

constexpr size_t MAX_HISTORY = 16;

/** Copies a string into the external-memory type that the history keeps */
tt::std::string toHistoryString(const std::string& text) {
    return tt::std::string(text.begin(), text.end());
}

/** Shows another view, and remembers the one that was left with the post and the account open in it */
void navigate(App* app, View view) {
    if (app->history.size() >= MAX_HISTORY) app->history.erase(app->history.begin());
    app->history.push_back({ app->view, app->opened, app->revealed, toHistoryString(app->profileId) });
    app->view = view;
}

/** Forgets the open profile, before another one is loaded */
void resetProfile(App* app) {
    app->profile = {};
    app->profileLoaded = false;
    app->relationship = {};
    app->pinnedStatuses.clear();
    app->profileStatuses.clear();
    app->profileMoreAvailable = false;
    app->profileOlderCursor.clear();
}

/** Forgets what was opened of the account: after a sign-in, a sign-out or a change of server */
void forgetAccountViews(App* app) {
    app->history.clear();
    app->opened = Status();
    app->revealed = false;
    app->voteSelection = 0;
    app->searchInput.clear();
    app->search = SearchResult();
    app->searched = false;
    app->profileId.clear();
    resetProfile(app);
}

/** Changes every copy of the posts that match: in the lists, the detail view and the views that Back returns to */
template <typename Match, typename Change>
void changeWhere(App* app, Match match, Change change) {
    tt::std::vector<Status>* lists[] = { &app->statuses, &app->pinnedStatuses, &app->profileStatuses,
                                         &app->search.statuses };
    for (auto* list : lists) {
        for (auto& status : *list) {
            if (match(status)) change(status);
        }
    }
    if (match(app->opened)) change(app->opened);
    for (auto& entry : app->history) {
        if (match(entry.opened)) change(entry.opened);
    }
}

Job accountJob(const App* app, Operation operation, bool pinnedOnly = false, const std::string& cursor = {}) {
    Job job;
    job.operation = operation;
    job.credentials = app->credentials;
    job.accountId = app->profileId;
    job.pinnedOnly = pinnedOnly;
    job.cursor = cursor;
    return job;
}

/** Whether a page of the profile's posts is loading or waits */
bool profilePostsPending(const App* app) {
    if (app->busy && app->busyOperation == Operation::ProfileStatuses) return true;
    return std::any_of(app->queue.begin(), app->queue.end(),
                       [](const Job& job) { return job.operation == Operation::ProfileStatuses; });
}

/** Loads the profile of an account: its details, relationship, pinned posts and the newest posts */
void loadProfile(App* app, const std::string& id) {
    resetProfile(app);
    app->profileId = id;
    app->queue.erase(std::remove_if(app->queue.begin(), app->queue.end(),
                                    [](const Job& job) {
                                        return job.operation == Operation::Profile ||
                                               job.operation == Operation::ProfileStatuses ||
                                               job.operation == Operation::Relationship;
                                    }),
                     app->queue.end());
    app->queue.push_back(accountJob(app, Operation::Profile));
    app->queue.push_back(accountJob(app, Operation::ProfileStatuses, true));
    app->queue.push_back(accountJob(app, Operation::ProfileStatuses));
    if (id != app->account.id) app->queue.push_back(accountJob(app, Operation::Relationship));
}

void openProfile(App* app, const std::string& id) {
    navigate(app, View::Profile);
    loadProfile(app, id);
    clearNotice(app);
}

/** Goes back to the view that was left last, with its post and account, which are loaded again if needed */
void returnView(App* app) {
    if (app->history.empty()) {
        app->view = View::Timeline;
        return;
    }
    const NavEntry entry = app->history.back();
    app->history.pop_back();
    app->view = entry.view;
    app->opened = entry.opened;
    app->revealed = entry.revealed;
    app->mediaRevealed = false;
    app->voteSelection = 0;
    app->voteFocus = -1;
    const std::string profileId(entry.profileId.begin(), entry.profileId.end());
    if (profileId.empty()) {
        app->profileId.clear();
        resetProfile(app);
    } else if (profileId != app->profileId) {
        loadProfile(app, profileId);
    }
}

void applyProfilePosts(App* app, ApiResult& result) {
    if (app->runningCursor.empty()) {
        app->profileStatuses = std::move(result.statuses);
    } else {
        for (auto& status : result.statuses) {
            const bool known = std::any_of(app->profileStatuses.begin(), app->profileStatuses.end(),
                                           [&](const Status& other) { return other.cursorId == status.cursorId; });
            if (!known) app->profileStatuses.push_back(std::move(status));
        }
    }
    app->profileMoreAvailable = result.received > 0;
    app->profileOlderCursor = app->profileMoreAvailable ? result.nextCursor : std::string();
    if (app->profileStatuses.size() >= MAX_TIMELINE) {
        app->profileStatuses.resize(MAX_TIMELINE);
        app->profileMoreAvailable = false;
    }
}

/** Queues a change of the open profile's relationship. Nothing is sent for the own account. */
void queueAccountAction(App* app, Operation operation) {
    if (!signedIn(app) || app->profileId.empty() || app->profileId == app->account.id) return;
    app->queue.push_back(accountJob(app, operation));
    clearNotice(app);
}

/** Queues pinning or unpinning the open post, which must be an own post */
void queueStatusAction(App* app, Operation operation) {
    if (!signedIn(app) || app->opened.id.empty() || app->opened.accountId != app->account.id) return;
    Job job;
    job.operation = operation;
    job.credentials = app->credentials;
    job.statusId = app->opened.id;
    app->queue.push_back(std::move(job));
    clearNotice(app);
}

/** "Mastodon.Social/" and "https://mastodon.social" both become "https://mastodon.social" */
bool normalizeServer(const std::string& input, std::string& origin) {
    std::string text = input;
    text.erase(std::remove_if(text.begin(), text.end(), [](unsigned char c) { return std::isspace(c); }), text.end());
    if (text.find("://") == std::string::npos) text = "https://" + text;
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    return serverOrigin(text, origin);
}

Job timelineJob(const App* app, const std::string& cursor) {
    Job job;
    job.operation = app->feed == Feed::Home && signedIn(app) ? Operation::Home : Operation::Public;
    job.credentials = app->credentials;
    job.cursor = cursor;
    // A home timeline that is loaded from nothing resumes where it was left
    if (job.operation == Operation::Home && cursor.empty() && app->statuses.empty()) {
        job.resume = true;
        job.anchor = app->anchor;
        job.seen = app->seen;
        job.markerVersion = app->markerVersion;
    }
    return job;
}

bool timelinePending(const App* app) {
    if (app->busy && isTimeline(app->busyOperation)) return true;
    return std::any_of(app->queue.begin(), app->queue.end(), [](const Job& job) { return isTimeline(job.operation); });
}

void dropQueuedTimelines(App* app) {
    app->queue.erase(std::remove_if(app->queue.begin(), app->queue.end(),
                                    [](const Job& job) { return isTimeline(job.operation); }),
                     app->queue.end());
}

void clearDraft(App* app) {
    app->draftText.clear();
    app->draftSpoiler.clear();
    app->replyToId.clear();
    app->replyToAccount.clear();
    app->draftVisibility.clear();
    app->draftKey.clear();
    app->draftKeyFor.clear();
    app->draftPhotos.clear();
    app->sending = false;
    app->sendingFor.clear();
}

/** What the draft says, so that an edit after sending is told apart from the text that was sent */
std::string draftFingerprint(const App* app) {
    std::string fingerprint = app->draftText + '\x1f' + app->draftSpoiler + '\x1f' + app->replyToId;
    for (const auto& photo : app->draftPhotos) fingerprint += '\x1e' + photo.path + '\x1d' + photo.description;
    return fingerprint;
}

/** Actions that send requests with the token, which are not started once sign-out was confirmed */
bool usesToken(ActionType type) {
    switch (type) {
        case ActionType::Refresh:
        case ActionType::LoadMore:
        case ActionType::LoadNewer:
        case ActionType::JumpToNewest:
        case ActionType::SwitchFeed:
        case ActionType::Favourite:
        case ActionType::Boost:
        case ActionType::Send:
        case ActionType::AddPhoto:
        case ActionType::RunSearch:
        case ActionType::OpenProfile:
        case ActionType::ShowOwnProfile:
        case ActionType::Follow:
        case ActionType::Unfollow:
        case ActionType::Mute:
        case ActionType::Unmute:
        case ActionType::Block:
        case ActionType::Unblock:
        case ActionType::SubmitVote:
        case ActionType::Pin:
        case ActionType::Unpin:
            return true;
        default:
            return false;
    }
}

/** What handling an action needs done outside of the LVGL lock */
struct Effects {
    /** Cancel the running request */
    bool cancel = false;
    bool stopCallback = false;
    /** Start the callback server and register the app for a sign-in */
    bool startSignIn = false;
    /** Remove the saved sign-in from the device */
    bool removeStored = false;
};

/** Leaves the callback server running: the caller stops it, without the LVGL lock */
void forgetSignIn(App* app) {
    app->pending = {};
    app->verifier.clear();
    app->challenge.clear();
    app->oauthState.clear();
    app->redirectUri.clear();
    app->codeReason.clear();
    app->authUrl.clear();
    app->codeInput.clear();
    app->verifyPurpose = VerifyPurpose::None;
}

/** Continues with the authorization code typed in. The callback server must be stopped by the caller. */
void useCode(App* app, std::string reason) {
    app->redirectUri.clear();
    app->codeReason = std::move(reason);
    if (!app->pending.clientId.empty() && !app->challenge.empty()) {
        app->authUrl = authorizationUrl(app->pending, app->challenge, "", app->oauthState);
    }
}

void queueRegister(App* app, const std::string& redirectUri, const std::string& state) {
    app->oauthState = state;
    app->redirectUri = redirectUri;
    app->codeReason = redirectUri.empty() ? tr("This device isn't connected to Wi-Fi with an address that a phone could "
                                               "reach, so type the code instead.")
                                          : "";
    Job job;
    job.operation = Operation::Register;
    job.credentials = app->pending;
    job.redirectUri = redirectUri;
    app->queue.push_back(std::move(job));
}

/** Starts the next request. Requires the LVGL lock, but doesn't wait. */
void pump(App* app) {
    while (!app->busy && !app->queue.empty()) {
        Job job = std::move(app->queue.front());
        app->queue.pop_front();
        const Operation operation = job.operation;
        app->runningCursor = job.cursor;
        app->runningMinId = job.minId;
        app->runningStatusId = job.statusId;
        app->runningPhotoId = job.photoId;
        app->runningDescription = job.description;
        app->runningUndo = job.undo;
        if (app->worker.start(std::move(job))) {
            app->busy = true;
            app->busyOperation = operation;
        } else {
            if (operation == Operation::Upload) app->sending = false;
            setNotice(app, tr("Out of memory: could not start the request"), true);
        }
    }
}

void onSignOutResult(int32_t button, void* userData) {
    auto* app = static_cast<App*>(userData);
    lvgl_lock();
    app->dialogOpen = false;
    if (button == 1) {
        pushAction(app, ActionType::SignOut);
    } else if (app->renderPending) {
        task_event_group_signal(app->eventGroup, app->actionBit);
    }
    lvgl_unlock();
}

void onPhotoPicked(const char* const* paths, uint32_t count, void* userData) {
    auto* app = static_cast<App*>(userData);
    lvgl_lock();
    app->dialogOpen = false;
    readInputs(app);
    const bool add = count > 0 && app->view == View::Compose && !app->sending &&
                     app->draftPhotos.size() < MAX_POST_PHOTOS;
    if (add) {
        DraftPhoto photo;
        photo.id = ++app->nextPhotoId;
        photo.path = paths[0];
        app->draftPhotos.push_back(std::move(photo));
    }
    if (add) app->renderPending = true;
    if (app->renderPending) task_event_group_signal(app->eventGroup, app->actionBit);
    lvgl_unlock();
}

void pickPhoto(App* app) {
    static const char* const extensions[] = { "jpg", "jpeg", "png" };
    const WindowFileDialogOptions options = {
        .flags = 0,
        .path = nullptr,
        .name = nullptr,
        .extensions = extensions,
        .extension_count = 3,
    };
    app->dialogOpen = window_manager_file_dialog(app->appInstanceId, &options, onPhotoPicked, app) == ERROR_NONE;
    if (!app->dialogOpen) setNotice(app, tr("Couldn't open the file picker"), true);
}

void onBlockResult(int32_t button, void* userData) {
    auto* app = static_cast<App*>(userData);
    lvgl_lock();
    app->dialogOpen = false;
    if (button == 1) {
        pushAction(app, ActionType::Block);
    } else if (app->renderPending) {
        task_event_group_signal(app->eventGroup, app->actionBit);
    }
    lvgl_unlock();
}

/** @return whether to start the callback server and register */
bool startSignIn(App* app) {
    std::string origin;
    if (!normalizeServer(app->serverInput, origin)) {
        setNotice(app, tr("Enter the address of a Mastodon server, like mastodon.social"), true);
        return false;
    }
    if (app->busy || !app->queue.empty()) {
        setNotice(app, tr("Wait for the current request to finish"), true);
        return false;
    }
    app->serverInput = host(origin);
    forgetSignIn(app);
    app->pending.origin = origin;
    clearNotice(app);
    return true;
}

void browsePublic(App* app) {
    std::string origin;
    if (!normalizeServer(app->serverInput, origin)) {
        setNotice(app, tr("Enter the address of a Mastodon server, like mastodon.social"), true);
        return;
    }
    app->serverInput = host(origin);
    app->credentials = {};
    app->credentials.origin = origin;
    app->account = {};
    forgetAccountViews(app);
    app->feed = Feed::Public;
    app->statuses.clear();
    app->moreAvailable = false;
    app->reachedLimit = false;
    app->focusedRow = 0;
    app->view = View::Timeline;
    clearNotice(app);
    dropQueuedTimelines(app);
    app->queue.push_back(timelineJob(app, ""));
}

void submitCode(App* app) {
    std::string code = app->codeInput;
    code.erase(std::remove_if(code.begin(), code.end(), [](unsigned char c) { return std::isspace(c); }), code.end());
    if (code.empty()) {
        setNotice(app, tr("Enter the authorization code"), true);
        return;
    }
    if (app->busy) return;
    Job job;
    job.operation = Operation::Exchange;
    job.credentials = app->pending;
    job.verifier = app->verifier;
    job.code = code;
    job.redirectUri = app->redirectUri;
    app->queue.push_back(std::move(job));
    clearNotice(app);
}

void startPost(App* app) {
    if (app->busy && (app->busyOperation == Operation::Post || app->busyOperation == Operation::Upload)) return;
    if (std::any_of(app->queue.begin(), app->queue.end(), [](const Job& job) {
            return job.operation == Operation::Post || job.operation == Operation::Upload;
        })) return;
    app->sending = false;
    if (app->draftText.find_first_not_of(" \t\r\n") == std::string::npos && app->draftPhotos.empty()) {
        setNotice(app, tr("Write something first"), true);
        return;
    }
    // The photos go first, one by one. Each result comes back here.
    for (const auto& photo : app->draftPhotos) {
        if (!photo.mediaId.empty() && photo.uploadedDescription == photo.description) continue;
        Job upload;
        upload.operation = Operation::Upload;
        upload.credentials = app->credentials;
        upload.filePath = photo.path;
        upload.photoId = photo.id;
        upload.description = photo.description;
        app->queue.push_back(std::move(upload));
        app->sending = true;
        app->sendingFor = draftFingerprint(app);
        clearNotice(app);
        return;
    }
    // The same draft is sent with the same key, so that a server that received it already ignores it.
    // An edited draft is a new post.
    const std::string fingerprint = draftFingerprint(app);
    if (app->draftKey.empty() || app->draftKeyFor != fingerprint) {
        app->draftKey = randomKey();
        app->draftKeyFor = fingerprint;
        if (app->draftKey.empty()) {
            setNotice(app, tr("No secure random source: the post was not sent"), true);
            return;
        }
    }
    Job job;
    job.operation = Operation::Post;
    job.credentials = app->credentials;
    job.text = app->draftText;
    job.spoiler = app->draftSpoiler;
    job.statusId = app->replyToId;
    job.visibility = app->replyToId.empty() ? "" : app->draftVisibility;
    job.idempotencyKey = app->draftKey;
    for (const auto& photo : app->draftPhotos) job.mediaIds.push_back(photo.mediaId);
    app->queue.push_back(std::move(job));
    clearNotice(app);
}

void startReply(App* app) {
    if (app->opened.id.empty()) return;
    const Status status = app->opened;
    if (app->replyToId != status.id) {
        clearDraft(app);
        app->replyToId = status.id;
        app->replyToAccount = status.account;
        app->draftText = replyPrefix(status, app->account.acct);
        app->draftSpoiler = status.spoiler;
        app->draftVisibility = replyVisibility(app->account.privacy, status.visibility);
    }
    app->composeReturn = View::Detail;
    app->view = View::Compose;
    clearNotice(app);
}

void startInteraction(App* app, Operation operation) {
    if (app->opened.id.empty() || !signedIn(app)) return;
    const Status status = app->opened;
    Job job;
    job.operation = operation;
    job.credentials = app->credentials;
    job.statusId = status.id;
    job.undo = operation == Operation::Favourite ? status.favourited : status.reblogged;
    app->queue.push_back(std::move(job));
    clearNotice(app);
}

Effects goBack(App* app) {
    Effects effects;
    clearNotice(app);
    switch (app->view) {
        case View::SignIn:
            // Back to the posts that were browsed, if any
            if (!app->credentials.origin.empty()) {
                app->view = View::Timeline;
                effects.cancel = app->busy && app->busyOperation == Operation::Register;
                effects.stopCallback = true;
                app->queue.erase(std::remove_if(app->queue.begin(), app->queue.end(),
                                                [](const Job& job) { return job.operation == Operation::Register; }),
                                 app->queue.end());
                forgetSignIn(app);
                return effects;
            }
            app_event_emit_close(app->appInstanceId);
            return effects;
        case View::Timeline:
            app_event_emit_close(app->appInstanceId);
            return effects;
        case View::Authorize:
            effects.cancel = app->busy && (app->busyOperation == Operation::Exchange ||
                                           (app->busyOperation == Operation::Verify &&
                                            app->verifyPurpose == VerifyPurpose::SignIn));
            effects.stopCallback = true;
            app->queue.clear();
            forgetSignIn(app);
            app->view = View::SignIn;
            return effects;
        case View::Detail:
        case View::Search:
        case View::Profile:
        case View::Settings:
            returnView(app);
            return effects;
        case View::Compose:
            // The draft stays for later
            app->view = app->composeReturn == View::Detail && !app->opened.id.empty() ? View::Detail : View::Timeline;
            return effects;
    }
    return effects;
}

Effects apply(App* app, const Action& action, bool& changed) {
    changed = true;
    Effects effects;
    if (app->signingOut && usesToken(action.type)) {
        setNotice(app, tr("Wait for the sign-out to finish"), true);
        changed = false;
        return effects;
    }
    switch (action.type) {
        case ActionType::Back:
            return goBack(app);
        case ActionType::StartSignIn:
            effects.startSignIn = startSignIn(app);
            effects.stopCallback = effects.startSignIn;
            changed = false;
            break;
        case ActionType::UseCode:
            if (app->view != View::Authorize || app->redirectUri.empty()) break;
            useCode(app, "");
            effects.stopCallback = true;
            clearNotice(app);
            break;
        case ActionType::BrowsePublic:
            browsePublic(app);
            break;
        case ActionType::SubmitCode:
            submitCode(app);
            break;
        case ActionType::ShowSignIn:
            app->serverInput = host(app->credentials.origin);
            app->view = View::SignIn;
            clearNotice(app);
            break;
        case ActionType::Refresh:
            clearNotice(app);
            if (!timelinePending(app)) app->queue.push_back(timelineJob(app, ""));
            changed = false;
            break;
        case ActionType::LoadMore:
            if (app->view == View::Profile) {
                if (!profilePostsPending(app) && app->profileMoreAvailable && !app->profileOlderCursor.empty()) {
                    app->queue.push_back(accountJob(app, Operation::ProfileStatuses, false, app->profileOlderCursor));
                }
            } else if (!timelinePending(app) && app->moreAvailable && !app->reachedLimit && !app->olderCursor.empty()) {
                app->queue.push_back(timelineJob(app, app->olderCursor));
            }
            changed = false;
            break;
        case ActionType::LoadNewer:
            if (app->feed == Feed::Home && !timelinePending(app) && app->newerAvailable && !app->newerCursor.empty()) {
                Job job = timelineJob(app, "");
                job.minId = app->newerCursor;
                app->queue.push_back(std::move(job));
            }
            changed = false;
            break;
        case ActionType::JumpToNewest:
            clearNotice(app);
            dropQueuedTimelines(app);
            effects.cancel = app->busy && isTimeline(app->busyOperation);
            app->queue.push_back(timelineJob(app, ""));
            changed = false;
            break;
        case ActionType::PositionChanged:
            changed = false;
            break;
        case ActionType::SwitchFeed: {
            if (!signedIn(app)) break;
            app->feed = app->feed == Feed::Home ? Feed::Public : Feed::Home;
            app->newPosts = false;
            app->newerAvailable = false;
            app->statuses.clear();
            app->moreAvailable = false;
            app->reachedLimit = false;
            app->focusedRow = 0;
            clearNotice(app);
            dropQueuedTimelines(app);
            app->queue.push_back(timelineJob(app, ""));
            effects.cancel = app->busy && isTimeline(app->busyOperation);
            break;
        }
        case ActionType::Open: {
            // The post is found by its id: the list may have changed since the row was tapped
            const auto list = static_cast<StatusList>(action.value);
            const tt::std::vector<Status>& statuses = statusList(app, list);
            const auto found = std::find_if(statuses.begin(), statuses.end(),
                                            [&](const Status& status) { return status.cursorId == action.id; });
            if (found == statuses.end()) break;
            if (list == StatusList::Timeline) app->focusedRow = static_cast<int32_t>(found - statuses.begin());
            navigate(app, View::Detail);
            app->opened = *found;
            app->voteSelection = 0;
            app->voteFocus = -1;
            app->revealed = false;
            app->mediaRevealed = false;
            clearNotice(app);
            break;
        }
        case ActionType::ShowMedia:
            app->mediaRevealed = true;
            break;
        case ActionType::Reveal:
            app->revealed = !app->revealed;
            break;
        case ActionType::NewPost:
            if (!signedIn(app)) break;
            // A draft of a reply doesn't become a new post
            if (!app->replyToId.empty()) clearDraft(app);
            app->composeReturn = View::Timeline;
            app->view = View::Compose;
            clearNotice(app);
            break;
        case ActionType::Reply:
            if (signedIn(app)) startReply(app);
            break;
        case ActionType::Favourite:
            startInteraction(app, Operation::Favourite);
            changed = false;
            break;
        case ActionType::Boost:
            startInteraction(app, Operation::Boost);
            changed = false;
            break;
        case ActionType::Send:
            startPost(app);
            changed = false;
            break;
        case ActionType::AddPhoto:
            changed = false;
            if (app->view != View::Compose || !signedIn(app) || app->sending || app->dialogOpen ||
                app->draftPhotos.size() >= MAX_POST_PHOTOS) break;
            clearNotice(app);
            pickPhoto(app);
            break;
        case ActionType::RemovePhoto: {
            const auto found = std::find_if(app->draftPhotos.begin(), app->draftPhotos.end(), [&](const DraftPhoto& photo) {
                return photo.id == static_cast<uint32_t>(action.value);
            });
            // A post that waits or is underway already names its photos
            const bool posting = (app->busy && app->busyOperation == Operation::Post) ||
                                 std::any_of(app->queue.begin(), app->queue.end(),
                                             [](const Job& job) { return job.operation == Operation::Post; });
            if (app->sending || posting || found == app->draftPhotos.end()) {
                changed = false;
                break;
            }
            app->draftPhotos.erase(found);
            clearNotice(app);
            break;
        }
        case ActionType::ShowSettings:
            if (!signedIn(app)) break;
            navigate(app, View::Settings);
            clearNotice(app);
            break;
        case ActionType::ShowSearch:
            if (!signedIn(app)) break;
            navigate(app, View::Search);
            clearNotice(app);
            break;
        case ActionType::RunSearch: {
            if (!signedIn(app)) break;
            const bool queued = std::any_of(app->queue.begin(), app->queue.end(),
                                            [](const Job& job) { return job.operation == Operation::Search; });
            if (queued || (app->busy && app->busyOperation == Operation::Search)) break;
            app->search = SearchResult();
            app->searched = false;
            Job job;
            job.operation = Operation::Search;
            job.credentials = app->credentials;
            job.query = app->searchInput;
            app->queue.push_back(std::move(job));
            clearNotice(app);
            break;
        }
        case ActionType::OpenProfile:
            if (!signedIn(app) || action.id.empty()) break;
            openProfile(app, action.id);
            break;
        case ActionType::ShowOwnProfile:
            if (!signedIn(app) || app->account.id.empty()) break;
            openProfile(app, app->account.id);
            break;
        case ActionType::Follow:
            changed = false;
            queueAccountAction(app, Operation::Follow);
            break;
        case ActionType::Unfollow:
            changed = false;
            queueAccountAction(app, Operation::Unfollow);
            break;
        case ActionType::Mute:
            changed = false;
            queueAccountAction(app, Operation::Mute);
            break;
        case ActionType::Unmute:
            changed = false;
            queueAccountAction(app, Operation::Unmute);
            break;
        case ActionType::Unblock:
            changed = false;
            queueAccountAction(app, Operation::Unblock);
            break;
        case ActionType::AskBlock: {
            changed = false;
            if (app->dialogOpen || !signedIn(app) || !app->profileLoaded || app->profileId == app->account.id) break;
            const std::string message = format(
                tr("Block @%s? They can't see your posts and you won't see theirs. Follows between you are removed."),
                app->profile.acct.c_str());
            const char* const buttons[] = { tr("Cancel"), tr("Block") };
            app->dialogOpen = window_manager_alert_dialog(app->appInstanceId, tr("Block"), message.c_str(), buttons, 2,
                                                          onBlockResult, app) == ERROR_NONE;
            break;
        }
        case ActionType::Block:
            changed = false;
            queueAccountAction(app, Operation::Block);
            break;
        case ActionType::Vote: {
            const Poll& poll = app->opened.poll;
            if (!signedIn(app) || !app->opened.hasPoll || poll.voted || poll.expired ||
                static_cast<size_t>(action.value) >= poll.options.size()) {
                changed = false;
                break;
            }
            const uint32_t bit = 1u << action.value;
            if (poll.multiple) {
                app->voteSelection ^= bit;
            } else {
                app->voteSelection = app->voteSelection == bit ? 0 : bit;
            }
            app->voteFocus = action.value;
            break;
        }
        case ActionType::SubmitVote: {
            changed = false;
            const Poll& poll = app->opened.poll;
            if (!app->opened.hasPoll || poll.voted || poll.expired || app->voteSelection == 0 || !signedIn(app)) break;
            const bool queued = std::any_of(app->queue.begin(), app->queue.end(),
                                            [](const Job& job) { return job.operation == Operation::Vote; });
            if (queued || (app->busy && app->busyOperation == Operation::Vote)) break;
            Job job;
            job.operation = Operation::Vote;
            job.credentials = app->credentials;
            job.statusId = poll.id;
            for (size_t i = 0; i < poll.options.size() && i < 32; i++) {
                if (app->voteSelection & (1u << i)) job.choices.push_back(static_cast<uint32_t>(i));
            }
            app->queue.push_back(std::move(job));
            clearNotice(app);
            break;
        }
        case ActionType::Pin:
            changed = false;
            queueStatusAction(app, Operation::Pin);
            break;
        case ActionType::Unpin:
            changed = false;
            queueStatusAction(app, Operation::Unpin);
            break;
        case ActionType::AskSignOut: {
            changed = false;
            if (app->dialogOpen || !signedIn(app)) break;
            const std::string server = host(app->credentials.origin);
            const std::string message =
                app->account.acct.empty()
                    ? format(tr("Sign out on %s? The token is revoked on the server and removed from this device. "
                                "Any unsent draft is discarded."), server.c_str())
                    : format(tr("Sign out @%s on %s? The token is revoked on the server and removed from this device. "
                                "Any unsent draft is discarded."), app->account.acct.c_str(), server.c_str());
            const char* const buttons[] = { tr("Cancel"), tr("Sign out") };
            app->dialogOpen = window_manager_alert_dialog(app->appInstanceId, tr("Sign out"), message.c_str(), buttons, 2,
                                                          onSignOutResult, app) == ERROR_NONE;
            break;
        }
        case ActionType::SignOut: {
            if (!signedIn(app)) break;
            if (std::any_of(app->queue.begin(), app->queue.end(),
                            [](const Job& job) { return job.operation == Operation::Revoke; }) ||
                (app->busy && app->busyOperation == Operation::Revoke)) break;
            // Nothing else is sent with the token once sign-out started, except a post that is already underway
            app->queue.clear();
            Job job;
            job.operation = Operation::Revoke;
            job.credentials = app->credentials;
            app->queue.push_back(std::move(job));
            clearNotice(app);
            // Removed now rather than after the revocation, which an app close can interrupt
            app->signingOut = true;
            effects.removeStored = true;
            changed = false;
            effects.cancel = app->busy && app->busyOperation != Operation::Post;
            break;
        }
    }
    return effects;
}

void finishSignOut(App* app, const ApiResult& result, bool removed) {
    app->credentials = {};
    app->account = {};
    forgetAccountViews(app);
    app->unsaved = false;
    app->signingOut = false;
    resetPosition(app);
    app->statuses.clear();
    app->moreAvailable = false;
    app->reachedLimit = false;
    app->focusedRow = 0;
    clearDraft(app);
    app->feed = Feed::Home;
    app->view = View::SignIn;
    std::string problems;
    if (!removed) problems = std::string(" ") + tr("Not all saved data could be deleted from this device.");
    if (!result.error.empty()) {
        problems += " " + format(tr("The server did not confirm that the token was revoked (%s). "
                                    "Revoke \"%s\" in your account's settings."), result.error.c_str(), CLIENT_NAME);
    }
    setNotice(app, problems.empty() ? std::string(tr("Signed out")) : tr("Signed out.") + problems, !problems.empty());
}

/** Where a home timeline that replaced the shown one starts */
void applyHomePosition(App* app, const ApiResult& result) {
    app->newPosts = result.unseen;
    app->newerAvailable = result.newerAvailable;
    app->newerCursor = result.newerCursor;
    if (!result.markerVersion.empty()) app->markerVersion = result.markerVersion;
    if (!result.anchor.empty() && result.anchor != app->anchor) {
        app->anchor = result.anchor;
        app->anchorOffset = 0;
    }
    if (!result.seen.empty() && (app->seen.empty() || isNewerId(result.seen, app->seen))) app->seen = result.seen;
    const auto found = std::find_if(app->statuses.begin(), app->statuses.end(),
                                    [&](const Status& status) { return status.cursorId == app->anchor; });
    if (!result.anchor.empty() && found != app->statuses.end()) {
        app->focusedRow = static_cast<int32_t>(found - app->statuses.begin());
        return;
    }
    app->anchor.clear();
    app->anchorOffset = 0;
    if (app->statuses.empty()) return;
    // A saved post that is gone is replaced by the one that took its place
    if (!result.anchor.empty()) app->focusedRow = static_cast<int32_t>(std::min(result.newPosts, app->statuses.size() - 1));
    app->anchor = app->statuses[static_cast<size_t>(app->focusedRow)].cursorId;
    if (app->seen.empty() || isNewerId(app->anchor, app->seen)) app->seen = app->anchor;
}

void applyNewerPosts(App* app, ApiResult& result) {
    app->newerAvailable = result.newerAvailable && !result.newerCursor.empty();
    if (!result.newerCursor.empty()) app->newerCursor = result.newerCursor;
    tt::std::vector<Status> merged;
    for (auto& status : result.statuses) {
        const bool known = std::any_of(app->statuses.begin(), app->statuses.end(),
                                       [&](const Status& other) { return other.cursorId == status.cursorId; });
        if (!known) merged.push_back(std::move(status));
    }
    if (merged.empty()) return;
    if (isNewerId(merged.front().cursorId, app->seen)) app->newPosts = true;
    app->focusedRow = static_cast<int32_t>(merged.size()) - 1;
    for (auto& status : app->statuses) merged.push_back(std::move(status));
    app->statuses = std::move(merged);
    if (app->statuses.size() > MAX_TIMELINE) {
        app->statuses.resize(MAX_TIMELINE);
        app->moreAvailable = true;
        app->reachedLimit = false;
        app->olderCursor = app->statuses.back().cursorId;
        // A saved post that was cut off is replaced by the nearest one that is kept
        const bool kept = std::any_of(app->statuses.begin(), app->statuses.end(),
                                      [&](const Status& status) { return status.cursorId == app->anchor; });
        if (!kept) {
            app->focusedRow = static_cast<int32_t>(app->statuses.size()) - 1;
            app->anchor = app->statuses.back().cursorId;
            app->anchorOffset = 0;
        }
    }
}

void applyTimeline(App* app, ApiResult& result, bool& changed) {
    changed = false;
    // A page of another server is old: the server was changed while it was loading
    if (result.credentials.origin != app->credentials.origin) return;
    changed = app->view == View::Timeline;
    if (!result.error.empty()) {
        setNotice(app, result.error, true);
        return;
    }
    const Feed resultFeed = result.operation == Operation::Home ? Feed::Home : Feed::Public;
    if (resultFeed != app->feed && signedIn(app)) return;
    if (!app->runningMinId.empty()) {
        applyNewerPosts(app, result);
        return;
    }
    if (app->runningCursor.empty()) {
        app->statuses = std::move(result.statuses);
        app->focusedRow = 0;
        app->reachedLimit = false;
        if (resultFeed == Feed::Home) applyHomePosition(app, result);
    } else {
        for (auto& status : result.statuses) {
            const bool known = std::any_of(app->statuses.begin(), app->statuses.end(),
                                           [&](const Status& other) { return other.cursorId == status.cursorId; });
            if (!known) app->statuses.push_back(std::move(status));
        }
    }
    // An empty page is the end of the timeline. Pages of hidden posts are not: their statuses are not shown.
    app->moreAvailable = result.received > 0;
    app->olderCursor = app->moreAvailable ? result.nextCursor : std::string();
    if (app->statuses.size() >= MAX_TIMELINE) {
        app->statuses.resize(MAX_TIMELINE);
        app->reachedLimit = true;
    }
}

}

void startApp(App* app) {
    Credentials saved;
    switch (loadCredentials(saved)) {
        case LoadResult::Loaded: {
            app->credentials = saved;
            app->serverInput = host(saved.origin);
            app->view = View::Timeline;
            app->feed = Feed::Home;
            loadPosition(positionOwner(saved), app->anchor, app->seen, app->markerVersion);
            app->savedPosition = app->anchor + '\n' + app->seen + '\n' + app->markerVersion;
            app->reportedAnchor = app->anchor;
            app->reportedSeen = app->seen;
            app->verifyPurpose = VerifyPurpose::Startup;
            Job verify;
            verify.operation = Operation::Verify;
            verify.credentials = saved;
            app->queue.push_back(std::move(verify));
            app->queue.push_back(timelineJob(app, ""));
            break;
        }
        case LoadResult::Error:
            setNotice(app, tr("The saved sign-in could not be read. Sign in again."), true);
            break;
        case LoadResult::Missing:
            break;
    }
    WindowScope scope(app);
    pump(app);
    render(app);
}

void updateMedia(App* app) {
    if (app->media.isDone()) app->media.finish();
    tt::std::vector<PictureResult> ready = app->media.take();

    lvgl_lock();
    for (auto& result : ready) {
        auto* picture = tt::newObject<Picture>();
        if (picture == nullptr) {
            web::freeImageMemory(result.pixels);
            continue;
        }
        picture->request = std::move(result.request);
        picture->pixels = result.pixels;
        picture->error = result.error;
        if (result.pixels != nullptr) {
            uint32_t bytesPerPixel = 2;
            lv_color_format_t format = LV_COLOR_FORMAT_RGB565;
            if (result.format == PixelFormat::Argb8888) {
                bytesPerPixel = 4;
                format = LV_COLOR_FORMAT_ARGB8888;
            } else if (result.format == PixelFormat::Gray8) {
                bytesPerPixel = 1;
                format = LV_COLOR_FORMAT_L8;
            }
            picture->image.header.magic = LV_IMAGE_HEADER_MAGIC;
            picture->image.header.cf = format;
            picture->image.header.w = result.width;
            picture->image.header.h = result.height;
            picture->image.header.stride = result.width * bytesPerPixel;
            picture->image.data_size = result.width * result.height * bytesPerPixel;
            picture->image.data = result.pixels;
        }
        app->pictures.push_back(picture);
    }
    fillPictureSlots(app);

    tt::std::vector<PictureRequest> missing;
    bool runningIsWanted = false;
    // A photo doesn't wait for a batch of avatars
    bool photoWaiting = false;
    for (const auto& slot : app->slots) {
        const auto same = [&](const PictureRequest& other) { return other.matches(slot.request); };
        if (app->media.isRunning() &&
            std::any_of(app->media.requests().begin(), app->media.requests().end(), same)) {
            runningIsWanted = true;
        }
        const bool loaded = std::any_of(app->pictures.begin(), app->pictures.end(),
                                        [&](const Picture* picture) { return same(picture->request); });
        if (loaded || std::any_of(missing.begin(), missing.end(), same)) continue;
        missing.push_back(slot.request);
        if (!slot.request.avatar &&
            std::none_of(app->media.requests().begin(), app->media.requests().end(), same)) {
            photoWaiting = true;
        }
    }
    lvgl_unlock();
    // Photos first: avatars are held back until their batch is done
    std::stable_partition(missing.begin(), missing.end(), [](const PictureRequest& r) { return !r.avatar; });

    if (app->media.isRunning()) {
        if (app->media.isDone() || (runningIsWanted && !photoWaiting)) return;
        // What is loading isn't shown anymore
        app->media.cancel();
    }
    if (!missing.empty()) app->media.start(std::move(missing));
}

void storePosition(App* app) {
    lvgl_lock();
    const bool keep = signedIn(app) && !app->unsaved && !app->signingOut && !app->anchor.empty();
    const std::string owner = positionOwner(app->credentials);
    const std::string anchor = app->anchor;
    const std::string seen = app->seen.empty() ? anchor : app->seen;
    const std::string version = app->markerVersion;
    lvgl_unlock();
    const std::string position = anchor + '\n' + seen + '\n' + version;
    if (!keep || position == app->savedPosition) return;
    if (savePosition(owner, anchor, seen, version)) app->savedPosition = position;
}

void handleActions(App* app) {
    tt::std::vector<Action> actions;
    {
        WindowScope scope(app);
        actions.swap(app->actions);
        if (app->renderPending) render(app);
    }

    for (const auto& action : actions) {
        lvgl_lock();
        readInputs(app);
        bool changed = false;
        const Effects effects = apply(app, action, changed);
        lvgl_unlock();

        // These wait for tasks, so without the LVGL lock
        if (effects.cancel) app->worker.cancel();
        if (effects.stopCallback) app->callback.stop();
        if (effects.removeStored) {
            app->storageRemoved = removeCredentials();
            app->savedPosition.clear();
        }
        std::string state;
        std::string redirectUri;
        if (effects.startSignIn) {
            state = randomKey();
            if (!state.empty() && !app->callback.start(app->eventGroup, app->callbackBit, state, redirectUri)) {
                redirectUri.clear();
            }
        }

        WindowScope scope(app);
        if (effects.cancel) app->busy = false;
        if (effects.startSignIn) queueRegister(app, redirectUri, state);
        pump(app);
        if (changed) {
            render(app);
        } else {
            updateNotice(app);
        }
    }
    storePosition(app);
}

void handleResult(App* app) {
    if (!app->worker.isDone()) return;
    ApiResult result = app->worker.finish();

    // Storage is written before the LVGL lock is taken
    bool saved = false;
    const bool signInVerified = result.operation == Operation::Verify && result.error.empty() &&
                                app->verifyPurpose == VerifyPurpose::SignIn;
    if (signInVerified) {
        saved = saveCredentials(result.credentials);
        app->savedPosition.clear();
    }
    // A server that doesn't accept the local callback as a redirect URI: register again for the code alone
    const bool registerForCode = result.operation == Operation::Register && result.httpStatus == 422 &&
                                 !app->redirectUri.empty();
    // A failed registration ends the attempt, and so does the authorization from the browser being used up
    const bool registerFailed = result.operation == Operation::Register && !result.error.empty();
    const bool exchangeFailed = result.operation == Operation::Exchange && !result.error.empty();
    // Without a secure random source there is no PKCE verifier, which also ends the attempt
    uint8_t random[32] = {};
    const bool registered = result.operation == Operation::Register && result.error.empty();
    const bool noRandom = registered && !secureRandom(random, sizeof(random));
    if (registerFailed || exchangeFailed || noRandom) app->callback.stop();

    std::optional<WindowScope> scope(std::in_place, app);
    readInputs(app);
    app->busy = false;
    bool changed = false;
    switch (result.operation) {
        case Operation::Register:
            if (registerForCode && app->view == View::SignIn) {
                queueRegister(app, "", app->oauthState);
                app->codeReason = tr("This server doesn't allow signing in over the local network, so type the code "
                                     "instead.");
                break;
            }
            if (!result.error.empty()) {
                setNotice(app, result.error, true);
                break;
            }
            {
                if (noRandom) {
                    setNotice(app, tr("No secure random source: can't sign in"), true);
                    break;
                }
                makePkce(random, app->verifier, app->challenge);
                std::fill(std::begin(random), std::end(random), 0);
                app->pending = result.credentials;
                app->authUrl = authorizationUrl(app->pending, app->challenge, app->redirectUri, app->oauthState);
                app->codeInput.clear();
                clearNotice(app);
                if (app->view == View::SignIn) {
                    app->view = View::Authorize;
                    changed = true;
                }
            }
            break;
        case Operation::Exchange:
            if (!result.error.empty()) {
                if (!app->redirectUri.empty()) {
                    useCode(app, "");
                    setNotice(app, format(tr("Signing in failed (%s). Scan the code again and type the code that the "
                                              "server shows."), result.error.c_str()), true);
                    changed = app->view == View::Authorize;
                } else {
                    setNotice(app, result.error, true);
                }
                break;
            }
            {
                app->pending = result.credentials;
                app->verifyPurpose = VerifyPurpose::SignIn;
                Job verify;
                verify.operation = Operation::Verify;
                verify.credentials = app->pending;
                app->queue.push_front(std::move(verify));
            }
            break;
        case Operation::Verify:
            if (app->verifyPurpose == VerifyPurpose::SignIn) {
                if (!result.error.empty()) {
                    app->pending.token.clear();
                    // The code was used up by the exchange, and the local callback has stopped: type a new code
                    if (!app->redirectUri.empty()) {
                        useCode(app, "");
                        setNotice(app, format(tr("The account could not be checked (%s). Scan the code again and type "
                                                  "the code that the server shows."), result.error.c_str()), true);
                        changed = app->view == View::Authorize;
                    } else {
                        setNotice(app, format(tr("The account could not be checked: %s"), result.error.c_str()), true);
                    }
                    break;
                }
                app->credentials = result.credentials;
                app->account = result.account;
                app->unsaved = !saved;
                forgetSignIn(app);
                clearDraft(app);
                forgetAccountViews(app);
                app->feed = Feed::Home;
                resetPosition(app);
                app->statuses.clear();
                app->moreAvailable = false;
                app->reachedLimit = false;
                app->focusedRow = 0;
                app->view = View::Timeline;
                changed = true;
                if (saved) {
                    setNotice(app, format(tr("Signed in as @%s"), app->account.acct.c_str()), false);
                } else {
                    setNotice(app, format(tr("Signed in as @%s, but the sign-in could not be saved: sign in again next "
                                              "time"), app->account.acct.c_str()), true);
                }
                dropQueuedTimelines(app);
                app->queue.push_back(timelineJob(app, ""));
            } else if (result.error.empty()) {
                app->account = result.account;
            } else {
                setNotice(app, format(tr("The account could not be checked: %s"), result.error.c_str()), true);
            }
            app->verifyPurpose = VerifyPurpose::None;
            break;
        case Operation::Public:
        case Operation::Home:
            applyTimeline(app, result, changed);
            break;
        case Operation::Upload: {
            const bool wanted = app->sending;
            app->sending = false;
            if (!result.error.empty()) {
                setNotice(app, format(tr("Not posted: %s"), result.error.c_str()), true);
                break;
            }
            for (auto& photo : app->draftPhotos) {
                const bool uploaded = !photo.mediaId.empty() && photo.uploadedDescription == photo.description;
                if (photo.id != app->runningPhotoId || uploaded) continue;
                photo.mediaId = result.mediaId;
                photo.uploadedDescription = app->runningDescription;
                break;
            }
            if (!wanted) break;
            if (draftFingerprint(app) != app->sendingFor) {
                setNotice(app, tr("Not posted: the draft changed while its photos uploaded. Press Send again."), true);
                break;
            }
            startPost(app);
            break;
        }
        case Operation::Post:
            if (result.error.empty()) {
                // A draft edited while the post was sent is not the post that was sent: it stays open
                const bool revised = draftFingerprint(app) != app->draftKeyFor;
                setNotice(app, revised ? tr("Posted the earlier version. Your newer edits are still open.") : tr("Posted"),
                          false);
                if (!revised) {
                    const bool composing = app->view == View::Compose;
                    clearDraft(app);
                    if (composing) {
                        app->view = app->composeReturn == View::Detail && !app->opened.id.empty()
                                        ? View::Detail : View::Timeline;
                        changed = true;
                    }
                }
            } else if (result.uncertain) {
                setNotice(app, format(tr("The post may have been published (%s). Check your profile before you send it "
                                          "again."), result.error.c_str()), true);
            } else {
                setNotice(app, format(tr("Not posted: %s"), result.error.c_str()), true);
            }
            break;
        case Operation::Favourite:
        case Operation::Boost:
            if (!result.error.empty()) {
                setNotice(app, result.error, true);
                break;
            }
            {
                const bool favourite = result.operation == Operation::Favourite;
                const bool value = !app->runningUndo;
                changeWhere(app, [&](const Status& status) { return status.id == app->runningStatusId; },
                            [&](Status& status) {
                                if (favourite) status.favourited = value;
                                else status.reblogged = value;
                            });
            }
            changed = true;
            break;
        case Operation::Search:
            if (!result.error.empty()) {
                setNotice(app, result.error, true);
                break;
            }
            app->search = std::move(result.search);
            app->searched = true;
            changed = app->view == View::Search;
            break;
        case Operation::Profile:
            if (result.accountId != app->profileId) break;
            if (!result.error.empty()) {
                setNotice(app, result.error, true);
                break;
            }
            app->profile = result.profile;
            app->profileLoaded = true;
            changed = app->view == View::Profile;
            break;
        case Operation::ProfileStatuses:
            if (result.accountId != app->profileId) break;
            if (!result.error.empty()) {
                setNotice(app, result.error, true);
                break;
            }
            if (result.pinnedOnly) app->pinnedStatuses = std::move(result.statuses);
            else applyProfilePosts(app, result);
            changed = app->view == View::Profile;
            break;
        case Operation::Relationship:
            if (result.accountId != app->profileId) break;
            if (!result.error.empty()) {
                setNotice(app, result.error, true);
                break;
            }
            app->relationship = result.relationships[0];
            changed = app->view == View::Profile;
            break;
        case Operation::Follow:
        case Operation::Unfollow:
        case Operation::Mute:
        case Operation::Unmute:
        case Operation::Block:
        case Operation::Unblock:
            if (result.accountId != app->profileId) break;
            if (!result.error.empty()) {
                setNotice(app, result.error, true);
                break;
            }
            app->relationship = result.relationship;
            changed = app->view == View::Profile;
            break;
        case Operation::Vote:
            if (!result.error.empty()) {
                setNotice(app, result.error, true);
                break;
            }
            // Another poll may be open by now: its selection belongs to it
            if (app->opened.hasPoll && app->opened.poll.id == result.poll.id) {
                app->voteSelection = 0;
                app->voteFocus = -1;
            }
            changeWhere(app, [&](const Status& status) { return status.poll.id == result.poll.id; },
                        [&](Status& status) { status.poll = result.poll; });
            changed = true;
            break;
        case Operation::Pin:
        case Operation::Unpin: {
            if (!result.error.empty()) {
                setNotice(app, result.error, true);
                break;
            }
            const std::string id = result.status.id;
            const bool pinned = result.status.pinned;
            changeWhere(app, [&](const Status& status) { return status.id == id; },
                        [&](Status& status) { status.pinned = pinned; });
            setNotice(app, pinned ? tr("Pinned to your profile") : tr("Unpinned"), false);
            if (app->profileId == app->account.id) app->queue.push_back(accountJob(app, Operation::ProfileStatuses, true));
            changed = true;
            break;
        }
        case Operation::Revoke:
            finishSignOut(app, result, app->storageRemoved);
            changed = true;
            break;
    }
    pump(app);
    if (changed) {
        render(app);
    } else {
        updateNotice(app);
    }
    scope.reset();
    storePosition(app);
}

void handleCallback(App* app) {
    CallbackResult callback;
    if (!app->callback.take(callback)) return;
    // One redirect per sign-in: nothing more is listened for. Waits for the answer to the browser, without the lock.
    app->callback.stop();

    WindowScope scope(app);
    bool changed = false;
    if (app->view == View::Authorize && !app->redirectUri.empty() && !app->verifier.empty()) {
        if (!callback.error.empty()) {
            useCode(app, "");
            setNotice(app, format(tr("Access wasn't allowed (%s). Scan the code to try again."), callback.error.c_str()), true);
            changed = true;
        } else if (!app->busy) {
            Job job;
            job.operation = Operation::Exchange;
            job.credentials = app->pending;
            job.verifier = app->verifier;
            job.code = std::move(callback.code);
            job.redirectUri = app->redirectUri;
            app->queue.push_back(std::move(job));
            clearNotice(app);
            changed = true;
        }
    }
    pump(app);
    if (changed) {
        render(app);
    } else {
        updateNotice(app);
    }
}

}
