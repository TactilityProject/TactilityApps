// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Api.h"
#include "Callback.h"
#include "MediaLoader.h"
#include "Worker.h"

#include <lvgl_window_manager/window_manager.h>
#include <app/instance.h>
#include <lvgl.h>
#include <tactility/Memory.hpp>
#include <tactility/concurrent/task_event_group.h>
#include <tactility/std/deque.hpp>
#include <tactility/std/string.hpp>
#include <tactility/std/vector.hpp>

#include <string>

namespace mastodon {

enum class View { SignIn, Authorize, Timeline, Detail, Compose, Settings, Search, Profile };
enum class Feed { Home, Public };
/** A view that Back returns to, with the post and the account that were open in it */
struct NavEntry {
    View view = View::Timeline;
    Status opened;
    bool revealed = false;
    tt::std::string profileId;
};

/** The lists that show posts. The detail view opens a copy of a post, found in one of them by its id. */
enum class StatusList { Timeline, Pinned, Profile, Search };

/** A photo of the draft */
struct DraftPhoto {
    /** Names the photo in actions */
    uint32_t id = 0;
    std::string path;
    std::string description;
    /** Set once the photo is uploaded, together with the description that was sent with it */
    std::string mediaId;
    std::string uploadedDescription;
};

/** A downloaded picture, or why there is none */
struct Picture {
    PictureRequest request;
    uint8_t* pixels = nullptr;
    const char* error = nullptr;
    /** What the image widgets show. Its address stays the same while they exist. */
    lv_image_dsc_t image {};
};

/** A place in the view that shows a picture once it is loaded */
struct PictureSlot {
    lv_obj_t* holder = nullptr;
    /** Says that the picture is loading or why it is missing. nullptr for avatars, which stay blank. */
    lv_obj_t* label = nullptr;
    PictureRequest request;
    bool filled = false;
};

enum class ActionType {
    Back, ShowMedia, AddPhoto, RemovePhoto, StartSignIn, BrowsePublic, SubmitCode, Refresh, LoadMore, SwitchFeed, Open, Reveal,
    LoadNewer, JumpToNewest, PositionChanged, NewPost, Reply, Favourite, Boost, Send, ShowSettings, AskSignOut, SignOut, ShowSignIn, UseCode,
    ShowSearch, RunSearch, OpenProfile, ShowOwnProfile, Follow, Unfollow, Mute, Unmute, AskBlock, Block, Unblock,
    Vote, SubmitVote, Pin, Unpin
};

struct Action {
    ActionType type;
    int32_t value = 0;
    /** Open: the list of the post as StatusList, and the id of the post, so that it is found again when the list
     *  changed meanwhile. OpenProfile: the account id. Vote: the option index in value. */
    std::string id;
};

/** What to do when the worker returns a verified account */
enum class VerifyPurpose { None, SignIn, Startup };

/**
 * The state outlives the widgets, which are built from it again whenever the window is.
 * Everything is guarded by the LVGL lock, except the worker and the queue, which belong to the app task.
 * Widgets only push actions, which the app task handles, so that no widget is deleted from its own event and
 * no request is started or waited for with the LVGL lock held.
 */
struct App {
    AppInstanceId appInstanceId = 0;
    WindowId window = 0;
    TaskEventGroup* eventGroup = nullptr;
    uint32_t actionBit = 0;
    tt::std::vector<Action> actions;

    Worker worker;
    /** Receives the browser's redirect after authorization. Belongs to the app task. */
    CallbackServer callback;
    uint32_t callbackBit = 0;
    /** Requests that wait for the worker */
    tt::std::deque<Job> queue;
    /** The operation of the running request, for the "Loading" text */
    bool busy = false;
    Operation busyOperation = Operation::Public;
    /** What the running request is about, to apply its result */
    std::string runningCursor;
    std::string runningMinId;
    std::string runningStatusId;
    uint32_t runningPhotoId = 0;
    std::string runningDescription;
    bool runningUndo = false;

    View view = View::SignIn;
    /** Shown below the toolbar until the next navigation */
    std::string notice;
    bool noticeError = false;
    bool dialogOpen = false;
    /** The view must be built again by the app task, e.g. because it changed while a dialog was shown */
    bool renderPending = false;

    // Account. A token is only present when signed in; browsing without one only has an origin.
    Credentials credentials;
    Account account;
    VerifyPurpose verifyPurpose = VerifyPurpose::None;
    /** The token could not be saved, so the sign-in only lasts until the app closes */
    bool unsaved = false;
    /** Sign-out was confirmed and its revocation is pending: nothing else is sent with the token */
    bool signingOut = false;
    /** Whether the saved sign-in was removed from the device when sign-out was confirmed */
    bool storageRemoved = false;

    // Sign-in in progress
    std::string serverInput;
    Credentials pending;
    std::string verifier;
    std::string challenge;
    /** Ties the browser's redirect to this sign-in */
    std::string oauthState;
    /** The local callback while the redirect is awaited, empty when the code is typed */
    std::string redirectUri;
    /** Why the code has to be typed, shown with the code field */
    std::string codeReason;
    std::string authUrl;
    std::string codeInput;

    // Timeline
    Feed feed = Feed::Home;
    tt::std::vector<Status> statuses;
    bool moreAvailable = false;
    /** The max_id of the next older page, which can differ from the last visible post when filters hid it */
    std::string olderCursor;
    bool reachedLimit = false;
    /** The row that gets the focus when the timeline is built again */
    int32_t focusedRow = 0;
    /** The topmost visible post of the home timeline, and how far it is scrolled past the top in pixels */
    std::string anchor;
    int32_t anchorOffset = 0;
    /** The newest post that was at the top of the screen */
    std::string seen;
    /** The version of the server's home marker when it was last read */
    std::string markerVersion;
    /** The anchor and the seen post that were last handed to the app task to save */
    std::string reportedAnchor;
    std::string reportedSeen;
    /** The anchor, the seen post and the marker version as they are on the device. Belongs to the app task. */
    std::string savedPosition;
    /** Posts arrived above the resumed position and the newest wasn't reached yet */
    bool newPosts = false;
    /** The server can have posts above the loaded ones */
    bool newerAvailable = false;
    std::string newerCursor;
    /** The cursor ids of the post rows that are on screen, in row order */
    tt::std::vector<std::string> renderedIds;

    // Views that were left, the newest last: back goes to the newest
    tt::std::vector<NavEntry> history;

    // Detail. The post is a copy, as it can come from a profile or a search.
    Status opened;
    bool revealed = false;
    /** Sensitive or blurred media of the open post was asked for */
    bool mediaRevealed = false;
    /** The options of the poll that are selected to vote for, as bits of their indexes */
    uint32_t voteSelection = 0;
    /** The option that was toggled last, which keeps the focus when the view is built again */
    int32_t voteFocus = -1;

    // Pictures. The slots belong to the widgets and are what is wanted, the pictures outlive them.
    MediaLoader media;
    uint32_t mediaBit = 0;
    tt::std::vector<Picture*> pictures;
    tt::std::vector<PictureSlot> slots;

    // Search
    std::string searchInput;
    SearchResult search;
    /** A search finished for the current results, so that "nothing found" can be shown */
    bool searched = false;

    // Profile of an account, empty when none is open
    std::string profileId;
    Profile profile;
    /** Whether the profile arrived, so that the view doesn't show a placeholder as the profile */
    bool profileLoaded = false;
    Relationship relationship;
    tt::std::vector<Status> pinnedStatuses;
    tt::std::vector<Status> profileStatuses;
    bool profileMoreAvailable = false;
    std::string profileOlderCursor;

    // Compose. The draft stays until the server confirmed the post.
    std::string draftText;
    std::string draftSpoiler;
    std::string replyToId;
    std::string replyToAccount;
    std::string draftVisibility;
    /** Sent as Idempotency-Key, so that the server ignores a repeat of the same post */
    std::string draftKey;
    /** The text that draftKey was used for: a changed draft needs a new key */
    std::string draftKeyFor;
    View composeReturn = View::Timeline;
    tt::std::vector<DraftPhoto> draftPhotos;
    uint32_t nextPhotoId = 0;
    /** Send was pressed, and the post follows once its photos are uploaded */
    bool sending = false;
    /** The draft as it was when Send was pressed */
    std::string sendingFor;

    // Widgets, nulled when destroyed
    lv_obj_t* container = nullptr;
    lv_obj_t* noticeLabel = nullptr;
    lv_obj_t* serverField = nullptr;
    lv_obj_t* codeField = nullptr;
    lv_obj_t* textField = nullptr;
    lv_obj_t* spoilerField = nullptr;
    lv_obj_t* counter = nullptr;
    lv_obj_t* searchField = nullptr;
    /** One description field per photo of the draft */
    tt::std::vector<lv_obj_t*> descriptionFields;
    lv_obj_t* timelineList = nullptr;
    lv_obj_t* newPostsButton = nullptr;
};

/** Owns an App allocated with tt::newObject() */
struct AppDeleter {
    void operator()(App* app) const { tt::deleteObject(app); }
};

/** Requires the LVGL lock */
void pushAction(App* app, ActionType type, int32_t value = 0, std::string id = {});
/** The list of posts that a StatusList names */
tt::std::vector<Status>& statusList(App* app, StatusList list);
/**
 * Holds the LVGL lock for a scope, on the app task. When the window is shown, its widgets can be created in it:
 * they join the focus group of the window.
 */
class WindowScope {
public:
    explicit WindowScope(App* app);
    ~WindowScope();
    WindowScope(const WindowScope&) = delete;
    WindowScope& operator=(const WindowScope&) = delete;

private:
    WindowId window;
    bool shown;
};

/** Builds the current view. Requires a WindowScope. */
void render(App* app);
/** Updates the notice without building the view again. Requires the LVGL lock. */
void updateNotice(App* app);
/** Copies the text fields of the view into the state. Requires the LVGL lock. */
void readInputs(App* app);
/** Puts the loaded pictures into their slots. Requires the LVGL lock. */
void fillPictureSlots(App* app);
/** Frees every picture. Only when no widgets are left. */
void freePictures(App* app);

/** On the app task, without the LVGL lock */
void startApp(App* app);
void handleActions(App* app);
void handleResult(App* app);
void handleCallback(App* app);
/** Shows the pictures that arrived and loads the ones that the view wants */
void updateMedia(App* app);
/** Saves the position in the home timeline when it changed */
void storePosition(App* app);

}
