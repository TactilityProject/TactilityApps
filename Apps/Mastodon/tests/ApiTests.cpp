// SPDX-License-Identifier: GPL-3.0-or-later
// Host test of the requests and of how failures are reported, with a mock of the HTTP client
#include "../main/Source/Api.h"

#include <cassert>
#include <cstdlib>
#include <deque>
#include <unistd.h>

namespace {

#define SCOPE_ENCODED \
    "read%3Aaccounts%20read%3Astatuses%20read%3Asearch%20read%3Afollows%20write%3Astatuses%20write%3Afavourites" \
    "%20write%3Afollows%20write%3Amutes%20write%3Ablocks%20write%3Aaccounts%20write%3Amedia"

struct Recorded {
    std::string origin, path, method, token, body, idempotencyKey, contentType;
};

int waits = 0;

std::deque<mastodon::HttpResult> responses;
std::vector<Recorded> requests;

mastodon::HttpResult ok(const std::string& body) {
    mastodon::HttpResult result;
    result.status = 200;
    result.body = body;
    return result;
}

mastodon::HttpResult failed(int status, const std::string& error, bool uncertain) {
    mastodon::HttpResult result;
    result.status = status;
    result.error = error;
    result.uncertain = uncertain;
    return result;
}

mastodon::Credentials signedIn() {
    return {"https://social.example", "client", "secret", "token"};
}

}

namespace mastodon {

Http::Http() : client(nullptr) {}
Http::~Http() = default;
void Http::cancel() {}
bool Http::wait(uint32_t) {
    waits++;
    return true;
}

HttpResult Http::request(const std::string& origin, const std::string& path, const char* method,
                         const std::string& token, const std::string& body, const std::string& idempotencyKey,
                         const std::string& contentType) {
    requests.push_back({origin, path, method, token, body, idempotencyKey, contentType});
    assert(!responses.empty());
    HttpResult result = responses.front();
    responses.pop_front();
    return result;
}

}

using namespace mastodon;

int main() {
    Http http;

    // Registration: no token, form-encoded scopes
    Job job;
    job.operation = Operation::Register;
    job.credentials.origin = "https://social.example";
    responses.push_back(ok(R"({"id":"1","client_id":"cid","client_secret":"csecret","name":"x"})"));
    ApiResult result = execute(http, job);
    assert(result.error.empty());
    assert(result.credentials.clientId == "cid" && result.credentials.clientSecret == "csecret");
    assert(requests.back().path == "/api/v1/apps" && requests.back().method == "POST" && requests.back().token.empty());
    assert(requests.back().body == "client_name=Tactility%20Mastodon&redirect_uris=urn%3Aietf%3Awg%3Aoauth%3A2.0%3Aoob"
                                   "&scopes=" SCOPE_ENCODED);

    // A registration without a secret is refused
    responses.push_back(ok(R"({"client_id":"cid"})"));
    assert(!execute(http, job).error.empty());

    // The authorization URL carries the PKCE challenge
    std::string url = authorizationUrl(result.credentials, "CHALLENGE", "", "");
    assert(url == "https://social.example/oauth/authorize?response_type=code&client_id=cid&redirect_uri="
                  "urn%3Aietf%3Awg%3Aoauth%3A2.0%3Aoob&scope=" SCOPE_ENCODED
                  "&code_challenge=CHALLENGE&code_challenge_method=S256");
    // With the local callback, and the state that ties the redirect to this sign-in
    url = authorizationUrl(result.credentials, "CHALLENGE", "http://192.168.1.23:4321/callback", "abc123");
    assert(url == "https://social.example/oauth/authorize?response_type=code&client_id=cid&redirect_uri="
                  "http%3A%2F%2F192.168.1.23%3A4321%2Fcallback&scope=" SCOPE_ENCODED
                  "&code_challenge=CHALLENGE&code_challenge_method=S256"
                  "&state=abc123");

    // Registration with the local callback keeps the typed code possible too
    job.redirectUri = "http://192.168.1.23:4321/callback";
    responses.push_back(ok(R"({"client_id":"cid","client_secret":"csecret"})"));
    assert(execute(http, job).error.empty());
    assert(requests.back().body.find("&redirect_uris=http%3A%2F%2F192.168.1.23%3A4321%2Fcallback%0A"
                                     "urn%3Aietf%3Awg%3Aoauth%3A2.0%3Aoob&") != std::string::npos);
    // A server that refuses it says so with its status
    responses.push_back(failed(422, "The server rejected the request (HTTP 422)", false));
    assert(execute(http, job).httpStatus == 422);

    // Token exchange sends the verifier, and the code is form-encoded
    job = {};
    job.operation = Operation::Exchange;
    job.credentials = {"https://social.example", "cid", "csecret", ""};
    job.code = "a+b&c";
    job.verifier = "verifier";
    responses.push_back(ok(R"({"access_token":"tok","token_type":"Bearer"})"));
    result = execute(http, job);
    assert(result.error.empty() && result.credentials.token == "tok");
    assert(requests.back().body.find("&redirect_uri=urn%3Aietf%3Awg%3Aoauth%3A2.0%3Aoob&code=a%2Bb%26c"
                                     "&code_verifier=verifier") != std::string::npos);
    // After the local callback, the exchange names the same redirect URI
    job.redirectUri = "http://192.168.1.23:4321/callback";
    responses.push_back(ok(R"({"access_token":"tok"})"));
    assert(execute(http, job).error.empty());
    assert(requests.back().body.find("&redirect_uri=http%3A%2F%2F192.168.1.23%3A4321%2Fcallback&code=")
           != std::string::npos);
    job.redirectUri.clear();
    job.code.clear();
    const size_t before = requests.size();
    assert(!execute(http, job).error.empty() && requests.size() == before);

    // Requests that need an account aren't sent without one
    for (const Operation operation : {Operation::Verify, Operation::Home, Operation::Post, Operation::Favourite,
                                      Operation::Boost, Operation::Revoke}) {
        job = {};
        job.operation = operation;
        job.credentials.origin = "https://social.example";
        job.text = "x";
        job.statusId = "1";
        assert(execute(http, job).error == "Sign in first");
    }
    assert(requests.size() == before);

    // Only an exact HTTPS origin is used
    job = {};
    job.operation = Operation::Public;
    job.credentials.origin = "https://social.example/";
    assert(execute(http, job).error == "Invalid HTTPS server origin");
    job.credentials.origin = "http://social.example";
    assert(execute(http, job).error == "Invalid HTTPS server origin");
    assert(requests.size() == before);

    // Verify reads the account and its default visibility
    job = {};
    job.operation = Operation::Verify;
    job.credentials = signedIn();
    responses.push_back(ok(R"({"id":"9","acct":"me","source":{"privacy":"unlisted","note":""}})"));
    result = execute(http, job);
    assert(result.error.empty() && result.account.acct == "me" && result.account.privacy == "unlisted");
    assert(requests.back().token == "token" && requests.back().method == std::string("GET"));

    // Pagination uses max_id, and a cursor that isn't an id isn't sent
    job = {};
    job.operation = Operation::Home;
    job.credentials = signedIn();
    job.cursor = "109876543210";
    responses.push_back(ok("[]"));
    result = execute(http, job);
    assert(result.error.empty() && result.statuses.empty());
    assert(requests.back().path == "/api/v1/timelines/home?limit=20&max_id=109876543210");
    job.cursor = "1&limit=999";
    assert(!execute(http, job).error.empty());

    // Resuming at a saved post asks for the posts right above it, then for the page that starts with it
    const auto post = [](const std::string& id) {
        return R"({"id":")" + id + R"(","account":{"acct":"a"}})";
    };
    size_t sent = requests.size();
    job = {};
    job.operation = Operation::Home;
    job.credentials = signedIn();
    job.anchor = "100";
    responses.push_back(ok("[" + post("103") + "," + post("102") + "," + post("101") + "]"));
    responses.push_back(ok("[" + post("100") + "," + post("99") + "]"));
    sent = requests.size();
    result = execute(http, job);
    assert(result.error.empty() && requests.size() == sent + 2);
    assert(requests[sent].path == "/api/v1/timelines/home?limit=20&min_id=100");
    assert(requests[sent + 1].path == "/api/v1/timelines/home?limit=20&max_id=101");
    assert(result.statuses.size() == 5 && result.statuses.front().id == "103" && result.statuses[3].id == "100");
    assert(result.newPosts && !result.newerAvailable && result.newerCursor == "103");
    assert(result.received == 2 && result.nextCursor == "99");

    // Nothing above the saved post: the newest page
    responses.push_back(ok("[]"));
    responses.push_back(ok("[" + post("100") + "]"));
    sent = requests.size();
    result = execute(http, job);
    assert(result.error.empty() && requests.size() == sent + 2);
    assert(requests.back().path == "/api/v1/timelines/home?limit=20");
    assert(!result.newPosts && !result.newerAvailable && result.statuses.size() == 1);
    assert(!result.unseen);

    // The newest page can hold posts that arrived after the request above the saved one
    job.seen = "100";
    responses.push_back(ok("[]"));
    responses.push_back(ok("[" + post("101") + "," + post("100") + "]"));
    assert(execute(http, job).unseen);
    responses.push_back(ok("[]"));
    responses.push_back(ok("[" + post("100") + "]"));
    assert(!execute(http, job).unseen);
    job.seen.clear();

    // A full page above the saved post means there can be more above it
    std::string full = "[" + post("220");
    for (int id = 219; id > 200; id--) full += "," + post(std::to_string(id));
    responses.push_back(ok(full + "]"));
    responses.push_back(ok("[" + post("100") + "]"));
    result = execute(http, job);
    assert(result.newPosts && result.newerAvailable && result.newerCursor == "220");

    // Posts are new when they are newer than the newest one that was seen, also above the loaded pages
    assert(isNewerId("100", "99") && !isNewerId("99", "100") && !isNewerId("99", "99"));
    job.seen = "220";
    responses.push_back(ok(full + "]"));
    responses.push_back(ok("[" + post("100") + "]"));
    responses.push_back(ok("[" + post("220") + "]"));
    result = execute(http, job);
    assert(result.error.empty() && !result.unseen);
    assert(requests.back().path == "/api/v1/timelines/home?limit=20");
    responses.push_back(ok(full + "]"));
    responses.push_back(ok("[" + post("100") + "]"));
    responses.push_back(ok("[" + post("300") + "]"));
    assert(execute(http, job).unseen);
    job.seen = "103";
    responses.push_back(ok("[" + post("103") + "," + post("102") + "," + post("101") + "]"));
    responses.push_back(ok("[" + post("100") + "]"));
    assert(!execute(http, job).unseen);
    job.seen = "102";
    responses.push_back(ok("[" + post("103") + "," + post("102") + "," + post("101") + "]"));
    responses.push_back(ok("[" + post("100") + "]"));
    assert(execute(http, job).unseen);
    // A failed look at the newest post keeps the loaded pages
    job.seen = "220";
    responses.push_back(ok(full + "]"));
    responses.push_back(ok("[" + post("100") + "]"));
    responses.push_back(failed(500, "HTTP 500", false));
    result = execute(http, job);
    assert(result.error.empty() && result.statuses.size() == 21 && !result.unseen);
    job.seen.clear();

    responses.push_back(failed(500, "HTTP 500", false));
    result = execute(http, job);
    assert(result.error == "HTTP 500" && result.statuses.empty());
    responses.push_back(ok("[" + post("101") + "]"));
    responses.push_back(failed(500, "HTTP 500", false));
    result = execute(http, job);
    assert(result.error == "HTTP 500" && result.statuses.empty());

    // A saved position that isn't an id isn't sent
    job.anchor = "1&limit=999";
    sent = requests.size();
    assert(!execute(http, job).error.empty() && requests.size() == sent);

    // Loading newer posts
    job = {};
    job.operation = Operation::Home;
    job.credentials = signedIn();
    job.minId = "220";
    responses.push_back(ok("[" + post("222") + "," + post("221") + "]"));
    result = execute(http, job);
    assert(requests.back().path == "/api/v1/timelines/home?limit=20&min_id=220");
    assert(result.statuses.size() == 2 && result.newerCursor == "222" && !result.newerAvailable);

    // Resuming reads the home marker, which other apps move. A changed marker replaces the saved position.
    const auto marker = [](const std::string& id, int version) {
        return ok(R"({"home":{"last_read_id":")" + id + R"(","version":)" + std::to_string(version) +
                  R"(,"updated_at":"2026-01-01T00:00:00.000Z"}})");
    };
    const auto window = [&](const std::string& above, const std::string& at) {
        responses.push_back(ok("[" + post(above) + "]"));
        responses.push_back(ok("[" + post(at) + "]"));
    };
    job = {};
    job.operation = Operation::Home;
    job.credentials = signedIn();
    job.resume = true;
    job.anchor = "100";
    job.seen = "120";
    job.markerVersion = "4";
    responses.push_back(marker("150", 5));
    window("151", "150");
    sent = requests.size();
    result = execute(http, job);
    assert(result.error.empty() && requests.size() == sent + 3);
    assert(requests[sent].path == "/api/v1/markers?timeline[]=home" && requests[sent].method == "GET");
    assert(requests[sent].token == "token");
    assert(requests[sent + 1].path == "/api/v1/timelines/home?limit=20&min_id=150");
    assert(result.anchor == "150" && result.seen == "150" && result.markerVersion == "5" && result.unseen);

    // Also when it moved back
    responses.push_back(marker("80", 6));
    window("81", "80");
    result = execute(http, job);
    assert(result.anchor == "80" && result.seen == "120" && result.markerVersion == "6" && !result.unseen);

    // An unchanged marker leaves the saved position
    responses.push_back(marker("150", 4));
    window("101", "100");
    result = execute(http, job);
    assert(result.anchor == "100" && result.seen == "120" && result.markerVersion == "4");

    // A position from before markers were read is only replaced by a newer one
    job.markerVersion.clear();
    responses.push_back(marker("90", 9));
    window("101", "100");
    result = execute(http, job);
    assert(result.anchor == "100" && result.markerVersion == "9");

    // Without a saved position, the marker is the position
    job.anchor.clear();
    job.seen.clear();
    responses.push_back(marker("90", 9));
    window("91", "90");
    result = execute(http, job);
    assert(result.error.empty() && result.anchor == "90" && result.seen == "90");

    // Without either, the newest page
    responses.push_back(ok("{}"));
    responses.push_back(ok("[" + post("300") + "]"));
    result = execute(http, job);
    assert(result.error.empty() && result.anchor.empty() && result.markerVersion.empty());
    assert(requests.back().path == "/api/v1/timelines/home?limit=20" && result.statuses.size() == 1);

    // A server that refuses or garbles the marker doesn't stop the timeline
    job.anchor = "100";
    job.seen = "120";
    job.markerVersion = "4";
    for (const auto& answer : {failed(404, "HTTP 404", false), ok("[1"), ok(R"({"home":{"last_read_id":"1&x=2","version":7}})"),
                               ok(R"({"home":{"last_read_id":"150"}})")}) {
        responses.push_back(answer);
        window("101", "100");
        result = execute(http, job);
        assert(result.error.empty() && result.anchor == "100" && result.markerVersion == "4");
    }

    // No answer at all fails at once, without waiting for further timeouts
    responses.push_back(failed(0, "Server timed out", false));
    sent = requests.size();
    result = execute(http, job);
    assert(result.error == "Server timed out" && requests.size() == sent + 1);
    assert(responses.empty());

    // Uploading a photo: a multipart body with the description and the file
    char uploadPath[] = "/tmp/mastodon-api-test-XXXXXX";
    const int descriptor = mkstemp(uploadPath);
    assert(descriptor >= 0);
    close(descriptor);
    const auto fileWith = [&](const std::string& bytes) {
        const std::string name = uploadPath;
        FILE* file = fopen(name.c_str(), "wb");
        assert(file != nullptr && fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size());
        fclose(file);
        return name;
    };
    const auto answer = [](int status, const std::string& body) {
        HttpResult response = ok(body);
        response.status = status;
        return response;
    };
    const std::string jpeg = std::string("\xFF\xD8\xFF\xE0", 4) + std::string("a\0b", 3);
    job = {};
    job.operation = Operation::Upload;
    job.credentials = signedIn();
    job.filePath = fileWith(jpeg);
    job.description = "An orange sky";
    responses.push_back(answer(200, R"({"id":"555","url":"https://files.example/a.jpg"})"));
    sent = requests.size();
    result = execute(http, job);
    assert(result.error.empty() && result.mediaId == "555" && requests.size() == sent + 1);
    assert(requests.back().path == "/api/v2/media" && requests.back().method == "POST" && requests.back().token == "token");
    const std::string prefix = "multipart/form-data; boundary=";
    assert(requests.back().contentType.compare(0, prefix.size(), prefix) == 0);
    const std::string boundary = "--" + requests.back().contentType.substr(prefix.size());
    assert(requests.back().body ==
           boundary + "\r\nContent-Disposition: form-data; name=\"description\"\r\n\r\nAn orange sky\r\n" +
           boundary + "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"photo.jpg\"\r\n"
           "Content-Type: image/jpeg\r\n\r\n" + jpeg + "\r\n" + boundary + "--\r\n");

    // The type comes from the content, and no description sends no description
    job.description.clear();
    job.filePath = fileWith(std::string("\x89PNG\r\n\x1a\n", 8) + "rest");
    responses.push_back(answer(200, R"({"id":"556"})"));
    assert(execute(http, job).mediaId == "556");
    assert(requests.back().body.find("description") == std::string::npos);
    assert(requests.back().body.find("filename=\"photo.png\"\r\nContent-Type: image/png") != std::string::npos);

    // 202: the server is still processing it, and is asked until it is done
    responses.push_back(answer(202, R"({"id":"557","url":null})"));
    responses.push_back(answer(206, R"({"id":"557","url":null})"));
    responses.push_back(answer(200, R"({"id":"557","url":"https://files.example/b.png"})"));
    sent = requests.size();
    waits = 0;
    result = execute(http, job);
    assert(result.error.empty() && result.mediaId == "557" && requests.size() == sent + 3 && waits == 2);
    assert(requests.back().path == "/api/v1/media/557" && requests.back().method == "GET");
    assert(requests.back().contentType.empty() && requests.back().body.empty());

    // Processing that fails, or never ends, is an error
    responses.push_back(answer(202, R"({"id":"558"})"));
    responses.push_back(failed(422, "HTTP 422", false));
    result = execute(http, job);
    assert(result.error == "HTTP 422" && result.mediaId.empty());
    responses.push_back(answer(202, R"({"id":"559"})"));
    for (int i = 0; i < 20; i++) responses.push_back(answer(206, "{}"));
    result = execute(http, job);
    assert(!result.error.empty() && result.mediaId.empty() && responses.empty());

    // An id that can't be used in a path, and a token from before photos could be uploaded
    responses.push_back(answer(200, R"({"id":"../1"})"));
    assert(!execute(http, job).error.empty());
    responses.push_back(failed(403, "HTTP 403", false));
    assert(execute(http, job).error == "HTTP 403. Sign out and sign in again to allow this");

    // Nothing is sent for a file that isn't a picture, is too large or is gone
    sent = requests.size();
    job.filePath = fileWith("hello");
    assert(execute(http, job).error == "Only JPEG and PNG photos can be attached");
    job.filePath = fileWith(std::string("\xFF\xD8", 2) + std::string(4 * 1024 * 1024, 'x'));
    assert(execute(http, job).error == "This photo is larger than 4 MB");
    remove(job.filePath.c_str());
    assert(execute(http, job).error == "This photo could not be read");
    assert(requests.size() == sent);

    // A post with photos, which needs no text
    job = {};
    job.operation = Operation::Post;
    job.credentials = signedIn();
    job.mediaIds = {"555", "556"};
    responses.push_back(ok(R"({"id":"1"})"));
    assert(execute(http, job).error.empty());
    assert(requests.back().body == "status=&media_ids[]=555&media_ids[]=556");
    job.spoiler = "food";
    job.text = "lunch";
    responses.push_back(ok(R"({"id":"1"})"));
    assert(execute(http, job).error.empty());
    assert(requests.back().body == "status=lunch&spoiler_text=food&media_ids[]=555&media_ids[]=556&sensitive=true");
    job.mediaIds = {"5&x=1"};
    sent = requests.size();
    assert(!execute(http, job).error.empty() && requests.size() == sent);

    // A 401 on the public timeline asks for a sign-in only when no token was sent
    job = {};
    job.operation = Operation::Public;
    job.credentials = {"https://social.example", "", "", ""};
    responses.push_back(failed(401, "HTTP 401", false));
    assert(execute(http, job).error == "This server only shows its public timeline to signed-in users");
    job.credentials.token = "token";
    responses.push_back(failed(401, "HTTP 401", false));
    assert(execute(http, job).error == "HTTP 401");

    // The public timeline works without an account, and explains when the server requires one
    job = {};
    job.operation = Operation::Public;
    job.credentials.origin = "https://social.example";
    responses.push_back(failed(401, "Not authorized: sign in again (HTTP 401)", false));
    result = execute(http, job);
    assert(result.error == "This server only shows its public timeline to signed-in users");
    assert(requests.back().token.empty() && requests.back().path == "/api/v1/timelines/public?limit=20");

    // A timeline that isn't a list is an error
    responses.push_back(ok(R"({"error":"x"})"));
    assert(!execute(http, job).error.empty());

    // Posting: the idempotency key and the reply's visibility are sent
    job = {};
    job.operation = Operation::Post;
    job.credentials = signedIn();
    job.text = "@alice hi & bye";
    job.spoiler = "cw";
    job.statusId = "123";
    job.visibility = "private";
    job.idempotencyKey = "key";
    responses.push_back(ok(R"({"id":"456","content":"x"})"));
    result = execute(http, job);
    assert(result.error.empty() && !result.uncertain);
    assert(requests.back().body ==
           "status=%40alice%20hi%20%26%20bye&spoiler_text=cw&in_reply_to_id=123&visibility=private");
    assert(requests.back().idempotencyKey == "key");

    // A new post uses the account's default visibility
    job.statusId.clear();
    job.visibility.clear();
    job.spoiler.clear();
    responses.push_back(ok(R"({"id":"457"})"));
    execute(http, job);
    assert(requests.back().body == "status=%40alice%20hi%20%26%20bye");

    // A post whose answer is lost or invalid may have been published
    responses.push_back(failed(0, "Server timed out", true));
    result = execute(http, job);
    assert(!result.error.empty() && result.uncertain);
    responses.push_back(ok("<html>"));
    result = execute(http, job);
    assert(!result.error.empty() && result.uncertain);
    // A refused post was not published
    responses.push_back(failed(422, "The server rejected the request (HTTP 422)", false));
    result = execute(http, job);
    assert(!result.error.empty() && !result.uncertain && result.httpStatus == 422);
    job.visibility = "everyone";
    assert(execute(http, job).error == "Invalid visibility");
    job.visibility.clear();
    job.text.clear();
    assert(!execute(http, job).error.empty());

    // Interactions
    job = {};
    job.operation = Operation::Favourite;
    job.credentials = signedIn();
    job.statusId = "77";
    responses.push_back(ok("{}"));
    assert(execute(http, job).error.empty() && requests.back().path == "/api/v1/statuses/77/favourite");
    job.undo = true;
    responses.push_back(ok("{}"));
    execute(http, job);
    assert(requests.back().path == "/api/v1/statuses/77/unfavourite");
    job.operation = Operation::Boost;
    responses.push_back(ok("{}"));
    execute(http, job);
    assert(requests.back().path == "/api/v1/statuses/77/unreblog");
    job.statusId = "../../apps";
    assert(execute(http, job).error == "Invalid post");

    // Revocation sends the token in the body, not as a header
    job = {};
    job.operation = Operation::Revoke;
    job.credentials = signedIn();
    responses.push_back(failed(503, "Server error (HTTP 503)", true));
    result = execute(http, job);
    assert(result.error == "Server error (HTTP 503)");
    assert(requests.back().path == "/oauth/revoke" && requests.back().token.empty());
    assert(requests.back().body == "client_id=client&client_secret=secret&token=token");

    // Replies never widen the audience of the post they reply to
    assert(replyVisibility("public", "public") == "public");
    assert(replyVisibility("public", "private") == "private");
    assert(replyVisibility("private", "public") == "private");
    assert(replyVisibility("unlisted", "direct") == "direct");
    assert(replyVisibility("", "unlisted") == "unlisted");
    assert(replyVisibility("public", "unknown") == "direct");

    Status status;
    status.account = "alice@remote.example";
    status.mentions = {"me", "bob", "alice@remote.example", "carol@x.example"};
    assert(replyPrefix(status, "me") == "@alice@remote.example @bob @carol@x.example ");
    status.account = "me";
    status.mentions = {};
    assert(replyPrefix(status, "me").empty());

    status.visibility = "public";
    assert(canBoost(status));
    status.visibility = "private";
    assert(!canBoost(status));

    // Search: the query is form-encoded, and an empty one isn't sent
    job = {};
    job.operation = Operation::Search;
    job.credentials = signedIn();
    job.query = "a&b c";
    responses.push_back(ok(R"({"accounts":[],"statuses":[]})"));
    result = execute(http, job);
    assert(result.error.empty() && requests.back().method == "GET" && requests.back().token == "token");
    assert(requests.back().path == "/api/v2/search?q=a%26b%20c&limit=10&resolve=true");
    job.query = "  ";
    const size_t beforeSearch = requests.size();
    assert(!execute(http, job).error.empty() && requests.size() == beforeSearch);

    // A token from before the search scope was added: the message says how to get the scope
    job.query = "x";
    responses.push_back(failed(403, "Not allowed by the server (HTTP 403)", false));
    assert(execute(http, job).error == "Not allowed by the server (HTTP 403). Sign out and sign in again to allow this");
    // Profile statuses: pinned posts, or a page of older posts
    job = {};
    job.operation = Operation::ProfileStatuses;
    job.credentials.origin = "https://social.example";
    job.accountId = "109";
    job.pinnedOnly = true;
    responses.push_back(ok("[]"));
    result = execute(http, job);
    assert(result.error.empty() && result.statuses.empty());
    assert(requests.back().path == "/api/v1/accounts/109/statuses?limit=20&pinned=true" && requests.back().token.empty());
    job.pinnedOnly = false;
    job.cursor = "500";
    responses.push_back(ok("[]"));
    assert(execute(http, job).error.empty());
    assert(requests.back().path == "/api/v1/accounts/109/statuses?limit=20&max_id=500");
    // Profile: no token needed, and a malformed id isn't sent
    job = {};
    job.operation = Operation::Profile;
    job.credentials.origin = "https://social.example";
    job.accountId = "109";
    responses.push_back(ok(R"({"id":"109","acct":"carol","display_name":"Carol","note":"","followers_count":1})"));
    result = execute(http, job);
    assert(result.error.empty() && result.profile.acct == "carol" && result.accountId == "109");
    assert(requests.back().path == "/api/v1/accounts/109" && requests.back().token.empty());
    job.accountId = "../1";
    const size_t beforeProfile = requests.size();
    assert(!execute(http, job).error.empty() && requests.size() == beforeProfile);

    // Relationships: a lookup is an array, a change answers with the new relationship
    job = {};
    job.operation = Operation::Relationship;
    job.credentials = signedIn();
    job.accountId = "109";
    responses.push_back(ok(R"([{"id":"109","following":true,"muting":false,"blocking":false,"followed_by":false}])"));
    result = execute(http, job);
    assert(result.error.empty() && result.relationships.size() == 1 && result.relationships[0].following);
    assert(requests.back().method == "GET" && requests.back().path == "/api/v1/accounts/relationships?id[]=109");
    responses.push_back(ok("[]"));
    assert(!execute(http, job).error.empty());

    job = {};
    job.operation = Operation::Block;
    job.credentials = signedIn();
    job.accountId = "109";
    responses.push_back(ok(R"({"id":"109","blocking":true,"following":false})"));
    result = execute(http, job);
    assert(result.error.empty() && result.relationship.blocking && !result.relationship.following);
    assert(requests.back().method == "POST" && requests.back().path == "/api/v1/accounts/109/block");
    assert(requests.back().token == "token");
    job.operation = Operation::Unfollow;
    responses.push_back(ok(R"({"id":"109","following":false})"));
    assert(execute(http, job).error.empty() && requests.back().path == "/api/v1/accounts/109/unfollow");
    job.credentials = {"https://social.example", "client", "secret", ""};
    assert(execute(http, job).error == "Sign in first");

    // Votes: the chosen options are sent, and an empty choice isn't
    job = {};
    job.operation = Operation::Vote;
    job.credentials = signedIn();
    job.statusId = "p1";
    job.choices = {0, 2};
    responses.push_back(ok(R"({"id":"p1","voted":true,"votes_count":2,"options":[],"own_votes":[0,2]})"));
    result = execute(http, job);
    assert(result.error.empty() && result.poll.voted && result.poll.ownVotes.size() == 2);
    assert(requests.back().method == "POST" && requests.back().path == "/api/v1/polls/p1/votes");
    assert(requests.back().body == "choices[]=0&choices[]=2");
    job.choices.clear();
    const size_t beforeVote = requests.size();
    assert(!execute(http, job).error.empty() && requests.size() == beforeVote);

    // Pinning a post answers with the post
    job = {};
    job.operation = Operation::Pin;
    job.credentials = signedIn();
    job.statusId = "5";
    responses.push_back(ok(R"({"id":"5","pinned":true,"account":{"id":"109","acct":"me"},"content":"x"})"));
    result = execute(http, job);
    assert(result.error.empty() && result.status.pinned);
    assert(requests.back().method == "POST" && requests.back().path == "/api/v1/statuses/5/pin");
    responses.push_back(failed(403, "Not allowed by the server (HTTP 403)", false));
    assert(execute(http, job).error.find("Sign out and sign in again") != std::string::npos);
    assert(responses.empty());
}
