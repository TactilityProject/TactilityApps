// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Http.h"
#include "Status.h"
#include "Storage.h"

#include <tactility/std/vector.hpp>

#include <cstdint>
#include <vector>

namespace mastodon {

enum class Operation {
    Register, Exchange, Verify, Public, Home, Post, Favourite, Boost, Revoke,
    Search, Profile, ProfileStatuses, Relationship, Follow, Unfollow, Mute, Unmute, Block, Unblock, Vote, Pin, Unpin,
    Upload
};

struct Job {
    Operation operation = Operation::Public;
    Credentials credentials;
    std::string verifier;
    std::string code;
    /** The max_id of the next page, empty for the newest */
    std::string cursor;
    /** Home: the saved post to resume at, loaded together with the posts right above it */
    std::string anchor;
    /** Home with anchor: the newest post that was seen */
    std::string seen;
    /** Home: read the home marker of the server first, and resume there when it changed */
    bool resume = false;
    /** Home with resume: the version of the marker when it was last read, empty when it never was */
    std::string markerVersion;
    /** Home: loads the page of posts right above this id */
    std::string minId;
    std::string statusId;
    /** Profile, ProfileStatuses, Relationship, Follow and the other account actions */
    std::string accountId;
    std::string query;
    /** ProfileStatuses: only the pinned posts */
    bool pinnedOnly = false;
    /** Vote: the indexes of the options, for the poll whose id is in statusId */
    tt::std::vector<uint32_t> choices;
    std::string text;
    std::string spoiler;
    /** Empty for the account's default */
    std::string visibility;
    std::string idempotencyKey;
    /** Upload: the photo on the device, and its description (alt text) */
    std::string filePath;
    std::string description;
    /** Upload: names the photo of the draft */
    uint32_t photoId = 0;
    /** Post: the uploaded photos */
    tt::std::vector<std::string> mediaIds;
    /**
     * Register: a local callback to allow besides the out-of-band code, or empty for the code only.
     * Exchange: the redirect URI that the authorization used, empty for the out-of-band code.
     */
    std::string redirectUri;
    bool undo = false;
};

struct ApiResult {
    Operation operation = Operation::Public;
    Credentials credentials;
    Account account;
    tt::std::vector<Status> statuses;
    /** Timeline: statuses on the page before filtering, and the max_id of the next older page */
    size_t received = 0;
    std::string nextCursor;
    /** Home with minId or anchor: the min_id of the next newer page, and whether there can be one */
    std::string newerCursor;
    bool newerAvailable = false;
    /** Home with anchor: how many of the statuses are above the saved one */
    size_t newPosts = 0;
    /** Home with anchor: there are posts newer than the newest one that was seen */
    bool unseen = false;
    /** Home with resume: the position that was resumed at, the newest seen post and the marker's version */
    std::string anchor;
    std::string seen;
    std::string markerVersion;
    /** The account or search that the job was for, to tell whether the result is still wanted */
    std::string accountId;
    std::string query;
    bool pinnedOnly = false;
    Profile profile;
    SearchResult search;
    Relationship relationship;
    tt::std::vector<Relationship> relationships;
    Poll poll;
    /** Upload: the id to attach to a post */
    std::string mediaId;
    /** Pin and unpin: the post with its new state */
    Status status;
    /** The HTTP status, 0 when no response arrived */
    int httpStatus = 0;
    std::string error;
    /** A post may have been published although it failed */
    bool uncertain = false;
};

constexpr const char* OAUTH_SCOPE = "read:accounts read:statuses read:search read:follows write:statuses "
                                    "write:favourites write:follows write:mutes write:blocks write:accounts write:media";
constexpr const char* OAUTH_REDIRECT = "urn:ietf:wg:oauth:2.0:oob";
constexpr const char* CLIENT_NAME = "Tactility Mastodon";
constexpr size_t TIMELINE_PAGE = 20;
constexpr size_t MAX_SEARCH_QUERY = 256;
constexpr size_t MAX_POST_LENGTH = 500;
constexpr size_t MAX_POST_PHOTOS = 4;

/** @param redirectUri the local callback, or empty for the out-of-band code */
std::string authorizationUrl(const Credentials& credentials, const std::string& challenge,
                             const std::string& redirectUri, const std::string& state);
ApiResult execute(Http& http, const Job& job);
/** Whether a status id is newer than another. Mastodon's ids are increasing numbers. */
bool isNewerId(const std::string& id, const std::string& other);

/** The visibility of a reply: the account's default, but never more public than the post it replies to */
std::string replyVisibility(const std::string& accountDefault, const std::string& source);
/** "@author @mention " for a reply, without the own account and without duplicates */
std::string replyPrefix(const Status& status, const std::string& ownAcct);
/** Favourites are always allowed, boosts only for public and unlisted posts */
bool canBoost(const Status& status);

}
