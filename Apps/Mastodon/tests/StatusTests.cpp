// SPDX-License-Identifier: GPL-3.0-or-later
#include "../main/Source/Status.h"

#include <cassert>

int main() {
    const std::string single =
        R"({"id":"1234567890123456789","content":"<p>Hello &amp; welcome</p>","spoiler_text":"CW","visibility":"private","account":{"acct":"alice@example.com","display_name":"Alice"},"mentions":[{"acct":"bob"}],"media_attachments":[{}],"poll":null,"favourited":true,"reblogged":false,"sensitive":true})";
    tt::std::vector<mastodon::Status> statuses;
    size_t received = 0;
    std::string nextCursor;
    std::string error;
    assert(mastodon::parseTimeline("[" + single + "]", statuses, error, received, nextCursor));
    assert(statuses.size() == 1);
    assert(statuses[0].id == "1234567890123456789" && statuses[0].cursorId == statuses[0].id);
    assert(statuses[0].content == "Hello & welcome");
    assert(statuses[0].spoiler == "CW" && statuses[0].visibility == "private");
    assert(statuses[0].favourited && statuses[0].sensitive && statuses[0].hasMedia && !statuses[0].hasPoll);
    assert(statuses[0].mentions.size() == 1 && statuses[0].mentions[0] == "bob");

    // A boost shows the boosted post, and pages on with the boost's own id
    assert(mastodon::parseTimeline(
        R"([{"id":"wrapper","account":{"acct":"booster","display_name":"Booster"},"reblog":)" + single + "}]", statuses, error, received, nextCursor));
    assert(statuses[0].boostedBy == "Booster" && statuses[0].account == "alice@example.com");
    assert(statuses[0].id == "1234567890123456789" && statuses[0].cursorId == "wrapper");

    // Failures leave the previous list
    assert(!mastodon::parseTimeline("[{\"id\":\"incomplete\"}]", statuses, error, received, nextCursor));
    assert(statuses[0].boostedBy == "Booster" && !error.empty());
    assert(!mastodon::parseTimeline("[", statuses, error, received, nextCursor));
    assert(!mastodon::parseTimeline("[{\"id\":\"" + std::string(257, 'a') +
                                    "\",\"account\":{\"acct\":\"alice\"}}]", statuses, error, received, nextCursor));
    // A boost of a boost isn't valid
    assert(!mastodon::parseTimeline(
        R"([{"id":"1","account":{"acct":"a"},"reblog":{"id":"2","account":{"acct":"b"},"reblog":)" + single + "}}]",
        statuses, error, received, nextCursor));
    // Too many statuses
    std::string many = "[";
    for (int i = 0; i < 41; i++) many += std::string(i ? "," : "") + R"({"id":"1","account":{"acct":"a"}})";
    assert(!mastodon::parseTimeline(many + "]", statuses, error, received, nextCursor));

    // Server-side filters: "hide" leaves the post out, "warn" hides it behind its title, "blur" is for media
    const std::string filtered = R"([
        {"id":"1","account":{"acct":"a"},"content":"x","filtered":[{"filter":{"id":"f","title":"Spoilers","filter_action":"warn"},"keyword_matches":["x"]}]},
        {"id":"2","account":{"acct":"a"},"content":"y","filtered":[{"filter":{"title":"Hidden","filter_action":"hide"}}]},
        {"id":"3","account":{"acct":"a"},"content":"z","filtered":[{"filter":{"title":"Blurred","filter_action":"blur"}}]},
        {"id":"4","account":{"acct":"a"},"content":"w","filtered":[{"filter":{"title":"New","filter_action":"future"}}]},
        {"id":"5","account":{"acct":"b"},"filtered":[{"filter":{"title":"Boost","filter_action":"warn"}}],
         "reblog":{"id":"6","account":{"acct":"c"},"content":"v"}}
    ])";
    assert(mastodon::parseTimeline(filtered, statuses, error, received, nextCursor));
    assert(statuses.size() == 4);
    assert(statuses[0].id == "1" && statuses[0].filtered && statuses[0].filterTitle == "Spoilers");
    assert(statuses[1].id == "3" && !statuses[1].filtered);
    assert(statuses[2].id == "4" && statuses[2].filtered && statuses[2].filterTitle == "New");
    assert(statuses[3].id == "6" && statuses[3].filtered && statuses[3].filterTitle == "Boost");
    // The page has five posts, and the cursor of the next page is the last one, hidden or not
    assert(received == 5 && nextCursor == "5");
    // A page of hidden posts is not empty: it has older posts behind it
    assert(mastodon::parseTimeline(R"([{"id":"9","account":{"acct":"a"},"filtered":[{"filter":{"title":"Hidden","filter_action":"hide"}}]}])",
                                   statuses, error, received, nextCursor));
    assert(statuses.empty() && received == 1 && nextCursor == "9");

    // A post that is too long is kept, but marked as truncated
    assert(mastodon::parseTimeline(R"([{"id":"1","account":{"acct":"a"},"content":")" + std::string(5000, 'x') + "\"}]",
                                   statuses, error, received, nextCursor));
    assert(statuses[0].truncated && statuses[0].content.size() == 4096);
    // A boost keeps the truncation of its wrapper's display name
    assert(mastodon::parseTimeline(R"([{"id":"w","account":{"acct":"b","display_name":")" + std::string(300, 'n') +
                                   R"("},"reblog":{"id":"1","account":{"acct":"a"},"content":"x"}}])",
                                   statuses, error, received, nextCursor));
    assert(statuses[0].id == "1" && statuses[0].truncated);
    // Content cut inside a tag doesn't show the start of that tag
    assert(mastodon::parseTimeline(R"([{"id":"1","account":{"acct":"a"},"content":")" + std::string(4090, 'x') +
                                   "<span class" + std::string(100, 'y') + "\"}]",
                                   statuses, error, received, nextCursor));
    assert(statuses[0].truncated && statuses[0].content == std::string(4090, 'x'));
    assert(mastodon::parseTimeline(R"([{"id":"1","account":{"acct":"a"},"poll":{"id":"p"}}])", statuses, error, received, nextCursor));
    assert(statuses[0].hasPoll);

    // Accounts
    mastodon::Account account;
    assert(mastodon::parseAccount(R"({"acct":"me","source":{"privacy":"private"}})", account));
    assert(account.acct == "me" && account.privacy == "private");
    assert(mastodon::parseAccount(R"({"acct":"other","source":{"privacy":null}})", account));
    assert(account.acct == "other" && account.privacy.empty());
    assert(!mastodon::parseAccount(R"({"source":{}})", account));
    assert(!mastodon::parseAccount("[]", account) && account.acct == "other");

    // Single strings of an object
    std::string value;
    assert(mastodon::jsonObjectString(R"({"a":1,"error":"Bad"})", "error", value) && value == "Bad");
    assert(!mastodon::jsonObjectString(R"({"error":"a","error":"b"})", "error", value));
    assert(!mastodon::jsonObjectString(R"({"error":""})", "error", value));
    assert(!mastodon::jsonObjectString(R"({"error":"a"} x)", "error", value));

    // Polls, and the pinned flag and account id of a status
    assert(mastodon::parseTimeline(R"([{"id":"1","account":{"id":"77","acct":"a"},"pinned":true,"poll":{"id":"p1",
        "expired":false,"multiple":true,"voted":null,"votes_count":5,
        "options":[{"title":"Yes","votes_count":3},{"title":"No","votes_count":2}],"own_votes":null}}])",
                                   statuses, error, received, nextCursor));
    assert(statuses[0].accountId == "77" && statuses[0].pinned && statuses[0].hasPoll);
    assert(statuses[0].poll.id == "p1" && statuses[0].poll.multiple && !statuses[0].poll.expired);
    assert(!statuses[0].poll.voted && statuses[0].poll.votes == 5 && statuses[0].poll.ownVotes.empty());
    assert(statuses[0].poll.options.size() == 2 && statuses[0].poll.options[1].title == "No");
    assert(statuses[0].poll.options[0].votes == 3 && !statuses[0].truncated);

    assert(mastodon::parseTimeline(R"([{"id":"1","account":{"acct":"a"},"poll":{"id":"p","expired":true,
        "multiple":false,"voted":true,"votes_count":1,"options":[{"title":"A","votes_count":1}],"own_votes":[0]}}])",
                                   statuses, error, received, nextCursor));
    assert(statuses[0].poll.expired && statuses[0].poll.voted && statuses[0].poll.ownVotes.size() == 1);
    assert(statuses[0].poll.ownVotes[0] == 0 && !statuses[0].pinned);

    // More options than the app shows are cut and marked as truncated
    std::string twelve = "[";
    for (int i = 0; i < 12; i++) twelve += std::string(i ? "," : "") + R"({"title":"o","votes_count":0})";
    assert(mastodon::parseTimeline(R"([{"id":"1","account":{"acct":"a"},"poll":{"id":"p","options":)" + twelve +
                                   "]}}]", statuses, error, received, nextCursor));
    assert(statuses[0].poll.options.size() == 8 && statuses[0].truncated);
    // A poll without an id is invalid, and a null poll is no poll
    assert(!mastodon::parseTimeline(R"([{"id":"1","account":{"acct":"a"},"poll":{"expired":false}}])",
                                    statuses, error, received, nextCursor));
    assert(mastodon::parseTimeline(R"([{"id":"1","account":{"acct":"a"},"poll":null}])", statuses, error, received,
                                   nextCursor));
    assert(!statuses[0].hasPoll);

    // Attachments: the preview picture, its size and the description. Only https addresses are kept.
    assert(mastodon::parseTimeline(R"([{"id":"1","account":{"acct":"a"},"media_attachments":[
        {"id":"m1","type":"image","url":"https://files.example/o.jpg","preview_url":"https://files.example/s.jpg",
         "description":"An orange sky","meta":{"original":{"width":4000,"height":3000},"small":{"width":640,"height":480,"size":"640x480","aspect":1.33},"focus":{"x":0.5,"y":-0.2}}},
        {"type":"video","url":"https://files.example/v.mp4","preview_url":"http://files.example/p.png","description":null,"meta":null},
        {"type":"image","url":"https://files.example/only.png","preview_url":null},
        {"type":"audio","url":"https://files.example/a.mp3","preview_url":null,"description":"A song"},
        {"type":"image","preview_url":"https://files.example/fifth.jpg"}]}])", statuses, error, received, nextCursor));
    assert(statuses[0].hasMedia && statuses[0].media.size() == 4);
    assert(statuses[0].media[0].type == "image" && statuses[0].media[0].previewUrl == "https://files.example/s.jpg");
    assert(statuses[0].media[0].description == "An orange sky");
    assert(statuses[0].media[0].width == 640 && statuses[0].media[0].height == 480);
    assert(statuses[0].media[1].type == "video" && statuses[0].media[1].previewUrl.empty());
    assert(statuses[0].media[2].previewUrl == "https://files.example/only.png");
    assert(statuses[0].media[3].previewUrl.empty() && statuses[0].media[3].description == "A song");
    assert(mastodon::parseTimeline(R"([{"id":"1","account":{"acct":"a"},"media_attachments":[]}])", statuses, error,
                                   received, nextCursor));
    assert(!statuses[0].hasMedia && statuses[0].media.empty());
    assert(!mastodon::parseTimeline(R"([{"id":"1","account":{"acct":"a"},"media_attachments":[7]}])", statuses, error,
                                    received, nextCursor));

    // A "blur" filter is about the media, also on the boost of a post
    assert(mastodon::parseTimeline(R"([{"id":"1","account":{"acct":"a"},"filtered":[{"filter":{"title":"x","filter_action":"blur"}}]},
        {"id":"2","account":{"acct":"b"},"filtered":[{"filter":{"title":"x","filter_action":"blur"}}],
         "reblog":{"id":"3","account":{"acct":"c"}}}])", statuses, error, received, nextCursor));
    assert(statuses[0].blurred && !statuses[0].filtered && statuses[1].blurred);

    // When media may be loaded
    mastodon::Status plain;
    assert(mastodon::mediaAllowed(plain, false, false));
    mastodon::Status sensitive;
    sensitive.sensitive = true;
    assert(!mastodon::mediaAllowed(sensitive, false, false) && mastodon::mediaAllowed(sensitive, false, true));
    mastodon::Status blurred;
    blurred.blurred = true;
    assert(!mastodon::mediaAllowed(blurred, false, false) && mastodon::mediaAllowed(blurred, false, true));
    mastodon::Status warned;
    warned.spoiler = "food";
    warned.sensitive = true;
    assert(!mastodon::mediaAllowed(warned, false, false) && !mastodon::mediaAllowed(warned, false, true));
    assert(mastodon::mediaAllowed(warned, true, false));
    warned.blurred = true;
    assert(!mastodon::mediaAllowed(warned, true, false) && mastodon::mediaAllowed(warned, true, true));
    mastodon::Status filteredPost;
    filteredPost.filtered = true;
    assert(!mastodon::mediaAllowed(filteredPost, false, true) && mastodon::mediaAllowed(filteredPost, true, false));

    // Profile pictures: of the author, for a boost of the original author
    assert(mastodon::parseTimeline(R"([{"id":"1","account":{"acct":"a","avatar_static":"https://files.example/a.png"}},
        {"id":"2","account":{"acct":"b","avatar_static":"https://files.example/b.png"},
         "reblog":{"id":"3","account":{"acct":"c","avatar_static":"https://files.example/c.png"}}},
        {"id":"4","account":{"acct":"d","avatar_static":"javascript:alert"}},
        {"id":"5","account":{"acct":"e","avatar_static":null}}])", statuses, error, received, nextCursor));
    assert(statuses[0].avatarUrl == "https://files.example/a.png" && statuses[1].avatarUrl == "https://files.example/c.png");
    assert(statuses[2].avatarUrl.empty() && statuses[3].avatarUrl.empty());
    mastodon::Profile pictured;
    assert(mastodon::parseProfile(R"({"id":"9","acct":"x","avatar_static":"https://files.example/x.jpg"})", pictured));
    assert(pictured.avatarUrl == "https://files.example/x.jpg");

    mastodon::Poll poll;
    assert(mastodon::parsePoll(R"({"id":"p","voted":true,"votes_count":2,"options":[{"title":"A","votes_count":2}],
        "own_votes":[0]})", poll));
    assert(poll.voted && poll.votes == 2 && poll.ownVotes.size() == 1 && poll.options.size() == 1);
    assert(!mastodon::parsePoll(R"({"votes_count":2})", poll) && poll.id == "p");

    // Accounts with their profile
    mastodon::Profile profile;
    assert(mastodon::parseProfile(R"({"id":"9","acct":"carol@example.com","display_name":"Carol",
        "note":"<p>Hi &amp; bye</p>","followers_count":12,"following_count":3,"statuses_count":40,"locked":true})",
                                  profile));
    assert(profile.id == "9" && profile.acct == "carol@example.com" && profile.displayName == "Carol");
    assert(profile.note == "Hi & bye" && profile.followers == 12 && profile.following == 3);
    assert(profile.statuses == 40 && profile.locked);
    assert(!mastodon::parseProfile(R"({"id":"9","display_name":"x"})", profile) && profile.id == "9");

    // Relationships: one object when changed, an array when looked up, null means no
    mastodon::Relationship relationship;
    assert(mastodon::parseRelationship(R"({"id":"9","following":true,"requested":false,"followed_by":true,
        "muting":false,"blocking":false,"blocked_by":null})", relationship));
    assert(relationship.following && relationship.followedBy && !relationship.blockedBy && !relationship.muting);
    tt::std::vector<mastodon::Relationship> relationships;
    assert(mastodon::parseRelationships(R"([{"following":false,"muting":true,"blocking":false}])", relationships));
    assert(relationships.size() == 1 && relationships[0].muting && !relationships[0].following);
    assert(!mastodon::parseRelationships("{}", relationships) && relationships.size() == 1);

    // Search: accounts and posts, and posts that a "hide" filter matched are left out
    mastodon::SearchResult search;
    assert(mastodon::parseSearch(R"({"accounts":[{"id":"9","acct":"carol","display_name":"Carol"}],
        "statuses":[{"id":"5","account":{"acct":"dan"},"content":"<p>hi</p>"},
                    {"id":"6","account":{"acct":"e"},"filtered":[{"filter":{"title":"x","filter_action":"hide"}}]}],
        "hashtags":[]})", search, error));
    assert(search.accounts.size() == 1 && search.accounts[0].acct == "carol");
    assert(search.statuses.size() == 1 && search.statuses[0].id == "5" && search.statuses[0].content == "hi");
    assert(!mastodon::parseSearch(R"({"accounts":[{"id":"9"}]})", search, error) && !error.empty());
    assert(search.accounts.size() == 1);
}
