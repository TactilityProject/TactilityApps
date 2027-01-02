// SPDX-License-Identifier: GPL-3.0-or-later
#include "../main/Source/Text.h"

#include <cassert>

int main() {
    std::string origin;
    assert(mastodon::serverOrigin("https://social.example:8443/", origin));
    assert(origin == "https://social.example:8443");
    for (const char* invalid : {
             "http://social.example", "https://user@social.example", "https://social.example/path",
             "https://social.example?x=y", "https://social.example:0", "https://social.example:65536",
             "https://social.example\r\nAuthorization: x", "https://-bad.example", "https://a..b"}) {
        assert(!mastodon::serverOrigin(invalid, origin));
        assert(origin.empty());
    }
    assert(mastodon::formEncode("a b+c&\xc3\xa9") == "a%20b%2Bc%26%C3%A9");
    assert(mastodon::htmlToText("<p>Hello &amp; <a href=\"x\">world</a></p><p>&#x1f642;<br>next</p>") ==
           "Hello & world\n\xf0\x9f\x99\x82\nnext");
    assert(mastodon::htmlToText("a &unknown; b &#0;") == "a &unknown; b \xef\xbf\xbd");
    assert(mastodon::htmlToText("<a title=\"a > b\">link</a>") == "link");
    assert(mastodon::htmlToText("<script>x</script><p>unclosed <b") == "x\nunclosed <b");

    std::string value;
    assert(mastodon::queryParam("code=a%2Bb+c&state=xyz", "code", value) && value == "a+b c");
    assert(mastodon::queryParam("code=a&state=xyz", "state", value) && value == "xyz");
    assert(mastodon::queryParam("error=access_denied&error_description=The+user+denied", "error_description", value) &&
           value == "The user denied");
    assert(mastodon::queryParam("codes=1&code=", "code", value) && value.empty());
    value = "kept";
    assert(!mastodon::queryParam("state=a&state=b", "state", value));
    assert(!mastodon::queryParam("other=1", "code", value));
    assert(!mastodon::queryParam("code=%2", "code", value));
    assert(!mastodon::queryParam("code=%zz", "code", value));
    assert(!mastodon::queryParam("code=a%00b", "code", value));
    assert(!mastodon::queryParam("", "code", value) && value == "kept");

    using mastodon::RedirectOutcome;
    assert(mastodon::parseRedirect("code=abc&state=s1", "s1", value) == RedirectOutcome::Code && value == "abc");
    assert(mastodon::parseRedirect("state=s1&code=abc", "s1", value) == RedirectOutcome::Code);
    assert(mastodon::parseRedirect("code=abc&state=s2", "s1", value) == RedirectOutcome::WrongState);
    assert(mastodon::parseRedirect("code=abc", "s1", value) == RedirectOutcome::WrongState);
    assert(mastodon::parseRedirect("code=abc&state=", "", value) == RedirectOutcome::WrongState);
    assert(mastodon::parseRedirect("code=abc&state=s1&state=s1", "s1", value) == RedirectOutcome::WrongState);
    assert(mastodon::parseRedirect("error=access_denied&error_description=The+user%0Adenied&state=s1", "s1", value) ==
           RedirectOutcome::Error && value == "The user denied");
    assert(mastodon::parseRedirect("error=access_denied&state=s1", "s1", value) == RedirectOutcome::Error &&
           value == "access_denied");
    assert(mastodon::parseRedirect("state=s1", "s1", value) == RedirectOutcome::Incomplete);
    assert(mastodon::parseRedirect("code=&state=s1", "s1", value) == RedirectOutcome::Incomplete);

    assert(mastodon::host("https://social.example:8443") == "social.example:8443");
    assert(mastodon::httpStatusMessage(429, "") == "Rate limited: try again later (HTTP 429)");
    assert(mastodon::httpStatusMessage(422, "Text can't\nbe blank") ==
           "The server rejected the request (HTTP 422): Text can't be blank");
    assert(mastodon::httpStatusMessage(502, "") == "Server error (HTTP 502)");
    assert(mastodon::httpStatusMessage(302, "") == "Unexpected server response (HTTP 302)");
}
