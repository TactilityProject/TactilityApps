// SPDX-License-Identifier: GPL-3.0-or-later
#include "Api.h"
#include "Text.h"

#include <AppLocalisation.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace mastodon {
namespace {

constexpr size_t MAX_UPLOAD_SIZE = 4 * 1024 * 1024;
constexpr const char* BOUNDARY = "TactilityMastodonUploadBoundary7MA4YWxk";

std::string field(const char* key, const std::string& value) {
    return std::string(key) + "=" + formEncode(value);
}

bool needsToken(Operation operation) {
    switch (operation) {
        case Operation::Verify:
        case Operation::Home:
        case Operation::Post:
        case Operation::Favourite:
        case Operation::Boost:
        case Operation::Revoke:
        case Operation::Search:
        case Operation::Relationship:
        case Operation::Follow:
        case Operation::Unfollow:
        case Operation::Mute:
        case Operation::Unmute:
        case Operation::Block:
        case Operation::Unblock:
        case Operation::Vote:
        case Operation::Pin:
        case Operation::Unpin:
        case Operation::Upload:
            return true;
        default:
            return false;
    }
}

/** Operations that need a scope which tokens signed in before the search and account features don't have */
bool needsNewScope(Operation operation) {
    switch (operation) {
        case Operation::Search:
        case Operation::Relationship:
        case Operation::Follow:
        case Operation::Unfollow:
        case Operation::Mute:
        case Operation::Unmute:
        case Operation::Block:
        case Operation::Unblock:
        case Operation::Pin:
        case Operation::Unpin:
        case Operation::Upload:
            return true;
        default:
            return false;
    }
}

/** The path segment of the account action, which the server names like this */
const char* accountAction(Operation operation) {
    switch (operation) {
        case Operation::Follow: return "follow";
        case Operation::Unfollow: return "unfollow";
        case Operation::Mute: return "mute";
        case Operation::Unmute: return "unmute";
        case Operation::Block: return "block";
        case Operation::Unblock: return "unblock";
        default: return "";
    }
}

// From most to least public
int visibilityRank(const std::string& visibility) {
    if (visibility == "public") return 0;
    if (visibility == "unlisted") return 1;
    if (visibility == "private") return 2;
    if (visibility == "direct") return 3;
    return -1;
}

bool validStatusId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    return std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_';
    });
}

/** Appends the file of a photo to the body as the last part. @return an error, or nullptr */
const char* appendPhoto(const std::string& path, std::string& body) {
    FILE* file = fopen(path.c_str(), "rb");
    if (file == nullptr) return tr("This photo could not be read");
    long size = -1;
    if (fseek(file, 0, SEEK_END) == 0) size = ftell(file);
    if (size < 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return tr("This photo could not be read");
    }
    if (static_cast<size_t>(size) > MAX_UPLOAD_SIZE) {
        fclose(file);
        return tr("This photo is larger than 4 MB");
    }
    unsigned char magic[8] = {};
    const size_t head = fread(magic, 1, sizeof(magic), file);
    static constexpr unsigned char PNG[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    const bool png = head == 8 && memcmp(magic, PNG, 8) == 0;
    const bool jpeg = head >= 2 && magic[0] == 0xFF && magic[1] == 0xD8;
    if (!png && !jpeg) {
        fclose(file);
        return tr("Only JPEG and PNG photos can be attached");
    }
    body += std::string("--") + BOUNDARY + "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"photo." +
            (png ? "png\"\r\nContent-Type: image/png" : "jpg\"\r\nContent-Type: image/jpeg") + "\r\n\r\n";
    // Read straight into the body, so that the photo is in memory once
    const size_t start = body.size();
    const size_t needed = start + static_cast<size_t>(size) + 128;
    // A failed allocation of std::string aborts, so it is tried first. volatile keeps the compiler from removing this.
    void* volatile trial = std::malloc(needed + 1);
    if (trial == nullptr) {
        fclose(file);
        return tr("Not enough memory to upload this photo");
    }
    std::free(trial);
    body.reserve(needed);
    body.resize(start + static_cast<size_t>(size));
    const bool read = fseek(file, 0, SEEK_SET) == 0 &&
                      fread(&body[start], 1, static_cast<size_t>(size), file) == static_cast<size_t>(size);
    fclose(file);
    if (!read) return tr("This photo could not be read");
    body += std::string("\r\n--") + BOUNDARY + "--\r\n";
    return nullptr;
}

/** Takes the id of an uploaded photo, waiting until the server has processed it */
void finishUpload(Http& http, const Job& job, const HttpResult& response, ApiResult& result) {
    std::string id;
    if (!jsonObjectString(response.body, "id", id) || !validStatusId(id)) {
        result.error = tr("Invalid upload response");
        return;
    }
    int status = response.status;
    // 202 and 206 mean that the server is still working on it
    for (int attempt = 0; status == 202 || status == 206; attempt++) {
        if (attempt == 20) {
            result.error = tr("The server took too long to process the photo");
            return;
        }
        if (!http.wait(1500)) {
            result.error = tr("Request cancelled");
            return;
        }
        HttpResult check = http.request(job.credentials.origin, "/api/v1/media/" + id, "GET", job.credentials.token);
        if (!check.error.empty()) {
            result.error = check.error;
            return;
        }
        status = check.status;
    }
    result.mediaId = std::move(id);
}

bool newerId(const std::string& id, const std::string& other) {
    return id.size() != other.size() ? id.size() > other.size() : id > other;
}

/**
 * Sets the position to resume at: the server's home marker when another app moved it, else the saved one.
 * @return false when the server didn't answer
 */
bool resolvePosition(Http& http, Job& job, ApiResult& result) {
    HttpResult response = http.request(job.credentials.origin, "/api/v1/markers?timeline[]=home", "GET",
                                       job.credentials.token, "", "");
    if (response.status == 0 && !response.error.empty()) {
        result.error = response.error;
        return false;
    }
    std::string id;
    uint32_t number = 0;
    if (response.error.empty() && parseHomeMarker(response.body, id, number) && validStatusId(id)) {
        const std::string version = std::to_string(number);
        // A position without a marker version can be newer than a marker that was set long ago
        const bool moved = job.markerVersion.empty() ? job.anchor.empty() || newerId(id, job.anchor)
                                                     : version != job.markerVersion;
        if (moved) {
            job.anchor = id;
            if (job.seen.empty() || newerId(id, job.seen)) job.seen = id;
        }
        job.markerVersion = version;
    }
    result.anchor = job.anchor;
    result.seen = job.seen;
    result.markerVersion = job.markerVersion;
    return true;
}

/** The home timeline around a saved post, or above a loaded one */
void executeHomeWindow(Http& http, const Job& job, ApiResult& result) {
    const std::string& minId = job.minId.empty() ? job.anchor : job.minId;
    if (!validStatusId(minId)) {
        result.error = tr("Invalid timeline position");
        return;
    }
    const std::string base = "/api/v1/timelines/home?limit=" + std::to_string(TIMELINE_PAGE);
    auto load = [&](const std::string& query, tt::std::vector<Status>& statuses, size_t& received, std::string& last,
                    std::string* first) {
        HttpResult response = http.request(job.credentials.origin, base + query, "GET", job.credentials.token, "", "");
        result.httpStatus = response.status;
        if (!response.error.empty()) {
            result.error = response.error;
            return false;
        }
        return parseTimeline(response.body, statuses, result.error, received, last, first);
    };

    tt::std::vector<Status> newer;
    size_t newerReceived = 0;
    std::string oldestNewer, newestNewer;
    if (!load("&" + field("min_id", minId), newer, newerReceived, oldestNewer, &newestNewer)) return;
    result.newerAvailable = newerReceived >= TIMELINE_PAGE;
    result.newerCursor = std::move(newestNewer);
    if (!job.minId.empty()) {
        result.statuses = std::move(newer);
        result.received = newerReceived;
        return;
    }
    if (newerReceived == 0) {
        std::string first;
        if (load("", result.statuses, result.received, result.nextCursor, &first) && !job.seen.empty()) {
            result.unseen = result.received > 0 && newerId(first, job.seen);
        }
        return;
    }
    if (!validStatusId(oldestNewer)) {
        result.error = tr("Invalid timeline position");
        return;
    }
    // max_id is exclusive, so the page below the oldest newer post starts with the saved one
    tt::std::vector<Status> older;
    if (!load("&" + field("max_id", oldestNewer), older, result.received, result.nextCursor, nullptr)) return;
    result.newPosts = newer.size();
    result.statuses = std::move(newer);
    for (auto& status : older) result.statuses.push_back(std::move(status));
    if (job.seen.empty()) return;
    result.unseen = newerId(result.newerCursor, job.seen);
    if (!result.unseen && result.newerAvailable) {
        // The loaded posts were all seen, so only the newest one tells whether more arrived
        tt::std::vector<Status> newest;
        size_t received = 0;
        std::string last, first;
        if (load("", newest, received, last, &first)) {
            result.unseen = received > 0 && newerId(first, job.seen);
        } else {
            // The indicator is optional, the loaded pages are shown without it
            result.error.clear();
        }
    }
}

}

std::string authorizationUrl(const Credentials& credentials, const std::string& challenge,
                             const std::string& redirectUri, const std::string& state) {
    std::string url = credentials.origin + "/oauth/authorize?response_type=code&" +
                      field("client_id", credentials.clientId) + "&" +
                      field("redirect_uri", redirectUri.empty() ? OAUTH_REDIRECT : redirectUri.c_str()) + "&" +
                      field("scope", OAUTH_SCOPE) + "&" + field("code_challenge", challenge) +
                      "&code_challenge_method=S256";
    if (!state.empty()) url += "&" + field("state", state);
    return url;
}

bool isNewerId(const std::string& id, const std::string& other) {
    return newerId(id, other);
}

ApiResult execute(Http& http, const Job& job) {
    ApiResult result;
    result.operation = job.operation;
    result.credentials = job.credentials;
    result.accountId = job.accountId;
    result.query = job.query;
    result.pinnedOnly = job.pinnedOnly;
    std::string origin;
    if (!serverOrigin(job.credentials.origin, origin) || origin != job.credentials.origin) {
        result.error = tr("Invalid HTTPS server origin");
        return result;
    }
    if (needsToken(job.operation) && job.credentials.token.empty()) {
        result.error = tr("Sign in first");
        return result;
    }

    if (job.operation == Operation::Home) {
        Job home = job;
        if (home.resume && !resolvePosition(http, home, result)) return result;
        if (!(home.anchor.empty() && home.minId.empty())) {
            executeHomeWindow(http, home, result);
            return result;
        }
    }

    std::string path, body, contentType;
    const char* method = "GET";
    std::string token;
    switch (job.operation) {
        case Operation::Register:
            method = "POST";
            path = "/api/v1/apps";
            // Several redirect URIs are separated by a newline: both ways to sign in stay possible
            body = field("client_name", CLIENT_NAME) + "&" +
                   field("redirect_uris", job.redirectUri.empty() ? std::string(OAUTH_REDIRECT)
                                                                  : job.redirectUri + "\n" + OAUTH_REDIRECT) +
                   "&" + field("scopes", OAUTH_SCOPE);
            break;
        case Operation::Exchange:
            if (job.code.empty() || job.verifier.empty() || job.credentials.clientId.empty()) {
                result.error = tr("Enter the authorization code");
                return result;
            }
            method = "POST";
            path = "/oauth/token";
            body = "grant_type=authorization_code&" + field("client_id", job.credentials.clientId) + "&" +
                   field("client_secret", job.credentials.clientSecret) + "&" +
                   field("redirect_uri", job.redirectUri.empty() ? OAUTH_REDIRECT : job.redirectUri.c_str()) +
                   "&" + field("code", job.code) + "&" + field("code_verifier", job.verifier) + "&" +
                   field("scope", OAUTH_SCOPE);
            break;
        case Operation::Verify:
            path = "/api/v1/accounts/verify_credentials";
            token = job.credentials.token;
            break;
        case Operation::Public:
        case Operation::Home:
            path = job.operation == Operation::Public ? "/api/v1/timelines/public?limit=" :
                                                        "/api/v1/timelines/home?limit=";
            path += std::to_string(TIMELINE_PAGE);
            if (!job.cursor.empty()) {
                if (!validStatusId(job.cursor)) {
                    result.error = tr("Invalid timeline position");
                    return result;
                }
                path += "&" + field("max_id", job.cursor);
            }
            // The public timeline also works without an account, where the server allows it
            token = job.credentials.token;
            break;
        case Operation::Post:
            if (job.text.empty() && job.mediaIds.empty()) {
                result.error = tr("Write something first");
                return result;
            }
            if (!std::all_of(job.mediaIds.begin(), job.mediaIds.end(), validStatusId)) {
                result.error = tr("Invalid photo");
                return result;
            }
            if (!job.statusId.empty() && !validStatusId(job.statusId)) {
                result.error = tr("Invalid post");
                return result;
            }
            method = "POST";
            path = "/api/v1/statuses";
            token = job.credentials.token;
            body = field("status", job.text);
            if (!job.spoiler.empty()) body += "&" + field("spoiler_text", job.spoiler);
            if (!job.statusId.empty()) body += "&" + field("in_reply_to_id", job.statusId);
            if (!job.visibility.empty()) {
                if (visibilityRank(job.visibility) < 0) {
                    result.error = tr("Invalid visibility");
                    return result;
                }
                body += "&" + field("visibility", job.visibility);
            }
            for (const auto& id : job.mediaIds) body += "&" + field("media_ids[]", id);
            if (!job.mediaIds.empty() && !job.spoiler.empty()) body += "&sensitive=true";
            break;
        case Operation::Upload: {
            method = "POST";
            path = "/api/v2/media";
            token = job.credentials.token;
            contentType = std::string("multipart/form-data; boundary=") + BOUNDARY;
            if (!job.description.empty()) {
                body = std::string("--") + BOUNDARY +
                       "\r\nContent-Disposition: form-data; name=\"description\"\r\n\r\n" + job.description + "\r\n";
            }
            if (const char* error = appendPhoto(job.filePath, body)) {
                result.error = error;
                return result;
            }
            break;
        }
        case Operation::Favourite:
        case Operation::Boost:
            if (!validStatusId(job.statusId)) {
                result.error = tr("Invalid post");
                return result;
            }
            method = "POST";
            path = "/api/v1/statuses/" + job.statusId;
            path += job.operation == Operation::Favourite ? (job.undo ? "/unfavourite" : "/favourite") :
                                                          (job.undo ? "/unreblog" : "/reblog");
            token = job.credentials.token;
            break;
        case Operation::Search:
            if (job.query.find_first_not_of(" \t") == std::string::npos || job.query.size() > MAX_SEARCH_QUERY) {
                result.error = tr("Enter what to search for, up to 256 characters");
                return result;
            }
            path = "/api/v2/search?" + field("q", job.query) + "&limit=10&resolve=true";
            token = job.credentials.token;
            break;
        case Operation::Profile:
            if (!validStatusId(job.accountId)) {
                result.error = tr("Invalid account");
                return result;
            }
            path = "/api/v1/accounts/" + job.accountId;
            token = job.credentials.token;
            break;
        case Operation::ProfileStatuses:
            if (!validStatusId(job.accountId)) {
                result.error = tr("Invalid account");
                return result;
            }
            path = "/api/v1/accounts/" + job.accountId + "/statuses?limit=" + std::to_string(TIMELINE_PAGE);
            if (job.pinnedOnly) {
                path += "&pinned=true";
            } else if (!job.cursor.empty()) {
                if (!validStatusId(job.cursor)) {
                    result.error = tr("Invalid timeline position");
                    return result;
                }
                path += "&" + field("max_id", job.cursor);
            }
            token = job.credentials.token;
            break;
        case Operation::Relationship:
            if (!validStatusId(job.accountId)) {
                result.error = tr("Invalid account");
                return result;
            }
            path = "/api/v1/accounts/relationships?" + field("id[]", job.accountId);
            token = job.credentials.token;
            break;
        case Operation::Follow:
        case Operation::Unfollow:
        case Operation::Mute:
        case Operation::Unmute:
        case Operation::Block:
        case Operation::Unblock:
            if (!validStatusId(job.accountId)) {
                result.error = tr("Invalid account");
                return result;
            }
            method = "POST";
            path = "/api/v1/accounts/" + job.accountId + "/" + accountAction(job.operation);
            token = job.credentials.token;
            break;
        case Operation::Vote:
            // The poll's id is in statusId
            if (!validStatusId(job.statusId)) {
                result.error = tr("Invalid poll");
                return result;
            }
            if (job.choices.empty()) {
                result.error = tr("Choose an option first");
                return result;
            }
            method = "POST";
            path = "/api/v1/polls/" + job.statusId + "/votes";
            for (size_t i = 0; i < job.choices.size(); i++) {
                body += (i == 0 ? "" : "&") + field("choices[]", std::to_string(job.choices[i]));
            }
            token = job.credentials.token;
            break;
        case Operation::Pin:
        case Operation::Unpin:
            if (!validStatusId(job.statusId)) {
                result.error = tr("Invalid post");
                return result;
            }
            method = "POST";
            path = "/api/v1/statuses/" + job.statusId + (job.operation == Operation::Pin ? "/pin" : "/unpin");
            token = job.credentials.token;
            break;
        case Operation::Revoke:
            method = "POST";
            path = "/oauth/revoke";
            body = field("client_id", job.credentials.clientId) + "&" +
                   field("client_secret", job.credentials.clientSecret) + "&" + field("token", job.credentials.token);
            break;
    }

    HttpResult response = http.request(origin, path, method, token, body, job.idempotencyKey, contentType);
    result.httpStatus = response.status;
    result.uncertain = response.uncertain;
    if (!response.error.empty()) {
        result.error = response.error;
        // Only a request without a token can be refused because the server wants a signed-in user
        if (job.operation == Operation::Public && token.empty() && (response.status == 401 || response.status == 422)) {
            result.error = tr("This server only shows its public timeline to signed-in users");
        }
        // A token from before a feature was added can't use it: the user signs in again to grant the scope
        if (response.status == 403 && needsNewScope(job.operation)) {
            result.error = format(tr("%s. Sign out and sign in again to allow this"), result.error.c_str());
        }
        return result;
    }
    switch (job.operation) {
        case Operation::Register:
            if (!jsonObjectString(response.body, "client_id", result.credentials.clientId) ||
                !jsonObjectString(response.body, "client_secret", result.credentials.clientSecret)) {
                result.error = tr("Invalid app registration response");
            }
            break;
        case Operation::Exchange:
            if (!jsonObjectString(response.body, "access_token", result.credentials.token)) {
                result.error = tr("Invalid token response");
            }
            break;
        case Operation::Verify:
            if (!parseAccount(response.body, result.account)) result.error = tr("Invalid account response");
            break;
        case Operation::Public:
        case Operation::Home:
        case Operation::ProfileStatuses:
            parseTimeline(response.body, result.statuses, result.error, result.received, result.nextCursor);
            break;
        case Operation::Search:
            parseSearch(response.body, result.search, result.error);
            break;
        case Operation::Profile:
            if (!parseProfile(response.body, result.profile)) result.error = tr("Invalid account response");
            break;
        case Operation::Relationship:
            if (!parseRelationships(response.body, result.relationships) || result.relationships.empty()) {
                result.error = tr("Invalid relationship response");
            }
            break;
        case Operation::Follow:
        case Operation::Unfollow:
        case Operation::Mute:
        case Operation::Unmute:
        case Operation::Block:
        case Operation::Unblock:
            if (!parseRelationship(response.body, result.relationship)) result.error = tr("Invalid relationship response");
            break;
        case Operation::Vote:
            if (!parsePoll(response.body, result.poll)) result.error = tr("Invalid poll response");
            break;
        case Operation::Pin:
        case Operation::Unpin:
            if (!parseStatus(response.body, result.status)) result.error = tr("Invalid post response");
            break;
        case Operation::Post: {
            std::string id;
            if (!jsonObjectString(response.body, "id", id)) {
                result.error = tr("The server's answer to the post was invalid");
                result.uncertain = true;
            }
            break;
        }
        case Operation::Upload:
            finishUpload(http, job, response, result);
            break;
        case Operation::Favourite:
        case Operation::Boost:
        case Operation::Revoke:
            break;
    }
    return result;
}

std::string replyVisibility(const std::string& accountDefault, const std::string& source) {
    const int sourceRank = visibilityRank(source);
    // A post of unknown visibility gets the most private reply that still reaches its mentions
    if (sourceRank < 0) return "direct";
    const int defaultRank = visibilityRank(accountDefault);
    return defaultRank > sourceRank ? accountDefault : source;
}

std::string replyPrefix(const Status& status, const std::string& ownAcct) {
    std::vector<std::string> accounts;
    auto add = [&](const std::string& acct) {
        if (acct.empty() || acct == ownAcct) return;
        if (std::find(accounts.begin(), accounts.end(), acct) == accounts.end()) accounts.push_back(acct);
    };
    add(status.account);
    for (const auto& mention : status.mentions) add(mention);
    std::string prefix;
    for (const auto& acct : accounts) prefix += "@" + acct + " ";
    return prefix;
}

bool canBoost(const Status& status) {
    return status.visibility == "public" || status.visibility == "unlisted";
}

}
