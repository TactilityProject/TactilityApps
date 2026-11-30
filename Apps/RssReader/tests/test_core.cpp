#include "Catalog.h"
#include "Feed.h"
#include "Store.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace rss;

/** Fed in small chunks, as from a connection */
static Parser parse(const std::string& xml, size_t chunk = 7) {
    Parser parser;
    for (size_t i = 0; i < xml.size(); i += chunk) {
        parser.feed(xml.data() + i, std::min(chunk, xml.size() - i));
    }
    return parser;
}

#define CHECK(condition) do { if (!(condition)) { printf("FAILED line %d: %s\n", __LINE__, #condition); exit(1); } } while (0)

int main() {
    const auto rss2 = parse(
        "<?xml version=\"1.0\"?><rss version=\"2.0\"><channel><title>News &amp; more</title>"
        "<image><title>Logo</title></image><!-- <item> -->"
        "<item><title><![CDATA[A & B <3]]></title><link>https://x/1?a=1&amp;b=2</link>"
        "<guid>g1</guid><pubDate>Sat, 28 Nov 2026 10:00:00 +0100</pubDate><dc:creator>J. Doe</dc:creator>"
        "<description>Short</description><content:encoded><![CDATA[<p>One\n two</p><p>It&#8217;s</p><script>x()</script>]]></content:encoded></item>"
        "<item><title>Second</title><description>&lt;b&gt;Bold&lt;/b&gt; text</description></item>"
        "</channel></rss>");
    CHECK(rss2.isFeed());
    CHECK(rss2.title == "News & more");
    CHECK(rss2.items.size() == 2);
    CHECK(rss2.items[0].title == "A & B <3");
    CHECK(rss2.items[0].link == "https://x/1?a=1&b=2");
    CHECK(rss2.items[0].key == "g1");
    CHECK(rss2.items[0].author == "J. Doe");
    CHECK(rss2.items[0].body == "One two\nIt's");
    CHECK(rss2.items[0].date == parseDate("2026-11-28T09:00:00Z"));
    CHECK(rss2.items[1].body == "Bold text");
    CHECK(rss2.items[1].key == "Second");

    const auto atom = parse(
        "<feed xmlns=\"http://www.w3.org/2005/Atom\"><title>Atom</title><entry><title>T</title>"
        "<link rel=\"self\" href=\"https://x/self\"/><link href='https://x/page'/><id>i</id>"
        "<updated>2026-01-02T03:04:05.5+01:00</updated><author><name>Ann</name><uri>u</uri></author>"
        "<content type=\"xhtml\"><div><p>Hi</p><content>nested</content></div></content></entry></feed>");
    CHECK(atom.items.size() == 1);
    CHECK(atom.items[0].link == "https://x/page");
    CHECK(atom.items[0].author == "Ann");
    CHECK(atom.items[0].body == "Hi\nnested");
    CHECK(atom.items[0].date == 1767319445);

    const auto prefixed = parse(
        "<atom:feed xmlns:atom=\"http://www.w3.org/2005/Atom\"><atom:title>P</atom:title><atom:entry><atom:title>E</atom:title>"
        "<atom:author><atom:name>Bo</atom:name></atom:author><atom:summary>S</atom:summary></atom:entry></atom:feed>");
    CHECK(prefixed.isFeed() && prefixed.title == "P" && prefixed.items.size() == 1);
    CHECK(prefixed.items[0].title == "E" && prefixed.items[0].author == "Bo" && prefixed.items[0].body == "S");

    const auto literal = parse("<feed><title type=\"text\">Use &lt;vector&gt;</title><entry><title>a &lt;b&gt;</title></entry></feed>");
    CHECK(literal.title == "Use <vector>" && literal.items[0].title == "a <b>");
    const auto same = parse("<rss><channel><item><title>Daily</title><pubDate>Sat, 28 Nov 2026 10:00:00 GMT</pubDate></item>"
        "<item><title>Daily</title><pubDate>Sun, 29 Nov 2026 10:00:00 GMT</pubDate></item>"
        "<item><title>Daily</title></item><item><title>Daily</title></item></channel></rss>");
    CHECK(same.items[0].key != same.items[1].key && same.items[2].key != same.items[3].key);
    // The same link: an item that is added before another one doesn't take its key
    const std::string older = "<item><link>https://x/l</link><pubDate>Sat, 28 Nov 2026 10:00:00 GMT</pubDate></item>";
    const std::string newer = "<item><link>https://x/l</link><pubDate>Sun, 29 Nov 2026 10:00:00 GMT</pubDate></item>";
    CHECK(parse("<rss><channel>" + older + "</channel></rss>").items[0].key ==
        parse("<rss><channel>" + newer + older + "</channel></rss>").items[1].key);
    CHECK(parse("<feed><entry><summary>Use &lt;vector&gt;</summary></entry></feed>").items[0].body == "Use <vector>");
    CHECK(parseDate("Sat, 28 Nov 2026 10:00:00 EST") == parseDate("2026-11-28T15:00:00Z"));
    CHECK(resolveUrl("https://a.b/c/feed.xml?x=/y", "?page=2") == "https://a.b/c/feed.xml?page=2");
    Store homeless;
    homeless.load("");
    homeless.add("n", "https://x/");
    CHECK(!homeless.saveSources() && !homeless.saveItems(homeless.sources[0]));

    CHECK(!parse("<!DOCTYPE html><html><title>No</title></html>").isFeed());
    CHECK(!parse("plain text").isFeed());

    std::string many = "<rss><channel>";
    for (int i = 0; i < 50; i++) many += "<item><title>x</title></item>";
    CHECK(parse(many).items.size() == MAX_ITEMS);

    const auto latin = parse("<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?><rss><channel><title>Caf\xe9</title></channel></rss>");
    CHECK(latin.title == "Caf\xc3\xa9");

    CHECK(parseDate("Thu, 01 Jan 1970 00:00:10 GMT") == 10);
    CHECK(parseDate("garbage") == 0);
    CHECK(age(1767319445, 1767319445 + 7200) == "2h");
    CHECK(age(0, 1767319445).empty());
    CHECK(normalizeUrl("  lwn.net/rss ") == "https://lwn.net/rss");
    CHECK(normalizeUrl("https://").empty());
    CHECK(normalizeUrl("ftp://x").empty());
    CHECK(isValidUrl("lwn.net/rss"));
    CHECK(isValidUrl("http://192.168.1.2:8080/feed"));
    CHECK(isValidUrl("http://localhost:8000"));
    CHECK(!isValidUrl("https://"));
    CHECK(!isValidUrl("https://lwn"));
    CHECK(!isValidUrl("https://lwn."));
    CHECK(!isValidUrl("https://.net"));
    CHECK(!isValidUrl("two words.com"));
    CHECK(resolveUrl("https://a.b/c/d?e=/f", "g") == "https://a.b/c/g");
    CHECK(resolveUrl("https://a.b/c", "/g") == "https://a.b/g");
    CHECK(resolveUrl("https://a.b", "//h/i") == "https://h/i");

    int known = 0;
    for (; KNOWN_FEEDS[known].name != nullptr; known++) {
        CHECK(isValidUrl(KNOWN_FEEDS[known].url));
        CHECK(normalizeUrl(KNOWN_FEEDS[known].url) == KNOWN_FEEDS[known].url);
    }
    CHECK(known > 0);

    // Truncated and malformed input must not crash
    const std::string broken = "<rss><item><title>&#x110000;&;<![CDATA[]]]></title><description><p";
    for (size_t i = 0; i <= broken.size(); i++) parse(broken.substr(0, i), 1);

    char directory[] = "/tmp/rss-test-XXXXXX";
    CHECK(mkdtemp(directory) != nullptr);
    Store store;
    store.load(directory);
    auto& source = store.add("Name\twith tab", "https://x/feed");
    Store::update(source, rss2.items);
    source.items[0].read = true;
    CHECK(store.saveSources() && store.saveItems(source));
    Store loaded;
    loaded.load(directory);
    CHECK(loaded.sources.size() == 1);
    CHECK(loaded.sources[0].name == "Name\twith tab");
    CHECK(loaded.sources[0].items.size() == 2);
    CHECK(loaded.sources[0].items[0].read);
    CHECK(loaded.sources[0].items[0].body == "One two\nIt's");
    Store::update(loaded.sources[0], rss2.items);
    CHECK(loaded.sources[0].items[0].read && !loaded.sources[0].items[1].read);
    // A replacement that was interrupted leaves only the old copy
    const std::string feeds = std::string(directory) + "/feeds.tsv";
    CHECK(rename(feeds.c_str(), (feeds + ".old").c_str()) == 0);
    Store recovered;
    recovered.load(directory);
    CHECK(recovered.sources.size() == 1);
    loaded.remove(1);
    CHECK(loaded.saveSources());
    remove((std::string(directory) + "/feeds.tsv").c_str());
    remove(directory);

    puts("All tests passed");
    return 0;
}
