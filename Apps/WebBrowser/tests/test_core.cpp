#include "Bookmarks.h"
#include "Charset.h"
#include "Document.h"
#include "Downloads.h"
#include "Forms.h"
#include "HtmlParser.h"
#include "HttpCache.h"
#include "Image.h"
#include "Layout.h"
#include "LexborMemory.h"
#include "Url.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

using namespace web;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)
#define CHECK_EQ(a, b) do { const std::string left = (a), right = (b); if (left != right) { \
    std::printf("%s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, left.c_str(), right.c_str()); failures++; } } while (0)

static std::string dump(const Document& d) {
    std::string out;
    for (const auto& block : d.getBlocks()) {
        if (block.gap) out += "~";
        if (block.kind == BlockKind::Rule) out += "---";
        if (block.kind == BlockKind::Heading) out += "#";
        if (block.indent) out += ">" + std::to_string(block.indent);
        for (int i = 0; i < block.runCount; i++) {
            const Run& run = d.getRuns()[block.firstRun + i];
            const std::string text(d.getText() + run.offset, run.length);
            if (run.link != NO_LINK) out += "{" + text + "}";
            else if (run.style) out += "*" + text + "*";
            else out += text;
        }
        out += "|";
    }
    return out;
}

static bool asciiOnly(uint32_t cp, void*) { return cp < 128; }

static Document parse(const std::string& html, size_t chunk = 1 << 20, size_t budget = 1 << 20, bool filter = false) {
    Document document(budget);
    HtmlParser parser;
    if (filter) parser.setGlyphFilter(asciiOnly, nullptr);
    parser.begin(&document, "https://example.com/dir/page.html", "", false);
    for (size_t i = 0; i < html.size(); i += chunk) parser.feed(html.data() + i, std::min(chunk, html.size() - i));
    parser.finish();
    return document;
}

struct FixedMeasurer final : Measurer {
    int32_t width(uint32_t, FontRole) const override { return 10; }
    int32_t lineHeight(FontRole) const override { return 20; }
};

static void testUrls() {
    const std::string base = "https://Example.com/a/b/c.html?x=1#top";
    CHECK_EQ(resolveUrl(base, "d.html"), "https://example.com/a/b/d.html");
    CHECK_EQ(resolveUrl(base, "../d"), "https://example.com/a/d");
    CHECK_EQ(resolveUrl(base, "../../../d"), "https://example.com/d");
    CHECK_EQ(resolveUrl(base, "/d?q=a b"), "https://example.com/d?q=a%20b");
    CHECK_EQ(resolveUrl(base, "//other.org/x"), "https://other.org/x");
    CHECK_EQ(resolveUrl(base, "?y=2"), "https://example.com/a/b/c.html?y=2");
    CHECK_EQ(resolveUrl(base, "#s"), "https://example.com/a/b/c.html?x=1#s");
    CHECK_EQ(resolveUrl(base, "HTTP://X.org"), "http://x.org/");
    CHECK_EQ(resolveUrl(base, "mailto:a@b.c"), "");
    CHECK_EQ(resolveUrl(base, "javascript:void(0)"), "");
    CHECK(isSameOrigin("https://a.org/x", "https://a.org/y?z"));
    CHECK(!isSameOrigin("https://a.org/", "http://a.org/"));
    CHECK(!isSameOrigin("https://a.org/", "https://a.org.evil.net/"));
    CHECK(!isSameOrigin("https://a.org/", "https://a.org:8443/"));
    CHECK(!isSameOrigin("file:///a", "file:///a"));
    CHECK_EQ(urlFromInput("example.com"), "https://example.com/");
    CHECK_EQ(urlFromInput(" localhost:8080/a "), "https://localhost:8080/a");
    CHECK_EQ(urlFromInput("hello world"), "https://lite.duckduckgo.com/lite/?q=hello+world");
    CHECK_EQ(urlFromInput("a&b"), "https://lite.duckduckgo.com/lite/?q=a%26b");
}

static void testFileUrls() {
    const std::string base = "file:///data/app/assets/start.html";
    CHECK_EQ(resolveUrl(base, "#tests"), "file:///data/app/assets/start.html#tests");
    CHECK_EQ(resolveUrl(base, "other.html"), "file:///data/app/assets/other.html");
    CHECK_EQ(resolveUrl(base, "/sdcard/a.txt"), "file:///sdcard/a.txt");
    CHECK_EQ(resolveUrl(base, "https://x.org"), "https://x.org/");
    CHECK_EQ(resolveUrl(base, "//x.org/a"), "");
    // A web page can't reach files
    CHECK_EQ(resolveUrl("https://x.org/", "file:///etc/passwd"), "");
    CHECK_EQ(urlFromInput("file:///sdcard/my page.html"), "file:///sdcard/my%20page.html");
    CHECK_EQ(urlFromInput("file://host/x"), "");
    CHECK_EQ(fileUrl("/sd card/a#1.html"), "file:///sd%20card/a%231.html");
    CHECK_EQ(filePath("file:///sd%20card/a%231.html#top"), "/sd card/a#1.html");
    CHECK_EQ(filePath("file:///a/%2e%2e/b"), "");
}

static void testParser() {
    const std::string html =
        "<!DOCTYPE html><html><head><title> My &amp; Page </title><style>p{a:'<b>'}</style>"
        "<script>if (a < b) document.write('</p>');</script></head><body><!-- <p>no</p> -->"
        "<h1>Title</h1><p>Hello   <a href='x.html'>the <b>world</b></a>!\n Bye.</p>"
        "<ul><li>one<li>two<ol><li>in</ol></ul><hr><pre>\n a\n  b</pre>"
        "<div>x<br>y<br><br>z</div><svg><text>hidden</text></svg>1 < 2 &unknown; &#65;&#x42;<img src=a alt='pic'>";
    const std::string expected =
        "~#Title|~Hello {the }{world}! Bye.|~>1* one|>1* two|>21. in|~---|~ a\n  b|~x|y|~z|1 < 2 &unknown; AB[pic]|";
    for (size_t chunk : { size_t(1), size_t(3), size_t(7), size_t(10000) }) {
        const Document d = parse(html, chunk);
        CHECK_EQ(dump(d), expected);
        CHECK_EQ(d.getTitle(), "My & Page");
        CHECK(d.getLinkCount() == 1 && d.getLink(0) == "https://example.com/dir/x.html");
    }
    CHECK_EQ(dump(parse("a<b>b</b> <i> c </i>d")), "a*b* *c* d|");
    CHECK_EQ(dump(parse("\xE2\x80\x9Cq\xE2\x80\x9D \xC3\xA9 &mdash;", 1, 1 << 20, true)), "\"q\" e --|");
    CHECK_EQ(dump(parse("<meta charset=iso-8859-1>caf\xE9")), "caf\xC3\xA9|");
    CHECK_EQ(dump(parse("<base href='https://b.org/'><a href=y>y</a>")), "{y}|");
    CHECK_EQ(parse("<base href='https://b.org/'><a href=y>y</a>").getLink(0), "https://b.org/y");

    const Document anchors = parse("<p>a</p><h2 id=s>b</h2>");
    CHECK(anchors.findAnchor("s") == 1);

    std::string large;
    for (int i = 0; i < 5000; i++) large += "<p>paragraph <a href=/x>link</a></p>";
    const Document limited = parse(large, 512, 4096);
    CHECK(limited.isTruncated());
    CHECK(limited.getSize() < 4096 + 1024);

    // The DOM budget stops a large page, and everything that Lexbor used is freed
    {
        Document document(1 << 20);
        {
            HtmlParser parser;
            parser.begin(&document, "https://x.org/", "", false, 256 * 1024);
            parser.feed(large.data(), large.size());
            CHECK(parser.isFull());
            parser.finish();
        }
        CHECK(!document.getBlocks().empty() && document.getBlocks().size() < 5000);
        CHECK(lexborMemoryUsed() == 0);
    }
    std::string deep;
    for (int i = 0; i < 5000; i++) deep += "<div>";
    CHECK_EQ(dump(parse(deep + "x")), "x|");

    // Junk must not crash
    std::srand(1);
    static const char alphabet[] = "<>/=\"'&;#!- abpx\n\xC3\xA9\xFF";
    for (int round = 0; round < 3000; round++) {
        std::string junk;
        for (int i = 0; i < 200; i++) junk += alphabet[std::rand() % (sizeof(alphabet) - 1)];
        if (round % 2) junk = "<pre><a href=" + junk;
        const Document d = parse(junk, 1 + std::rand() % 17, 1 << 20, round % 3 == 0);
        Layout layout;
        FixedMeasurer measurer;
        layout.reset(55, &measurer);
        layout.update(d);
        layout.linkAt(d, 20, 5);
    }
}

/** The URL, followed by the body for POST */
static std::string submit(const Document& d, uint16_t form = 0) {
    FormRequest request;
    const SubmitError error = formRequest(d, form, formButton(d, form), request);
    if (error != SubmitError::None) return "error " + std::to_string(static_cast<int>(error));
    return request.post ? "POST " + request.url + " " + request.body : request.url;
}

static void testForms() {
    Document d = parse("<form action='/s?old=1#x'><input type=hidden name=h value='a&amp;b'>"
        "<input name=q placeholder=Search value='x y'><input type=checkbox name=c> One <input type=checkbox name=d value=2 checked>"
        "<input type=radio name=r value=a checked><input type=radio name=r value=b>"
        "<select name=s><option value=1>First<optgroup label=g><option selected>  Second   one </optgroup></select>"
        "<textarea name=t>line\n\xC3\xA9</textarea><input name=no disabled><input type=file name=f>"
        "<button name=go value=1>Go <b>now</b></button><input type=submit name=other></form><input name=outside>");
    CHECK(d.getForms().size() == 1 && d.getFields().size() == 10);
    CHECK_EQ(dump(d), "~{field}|{[_]} One {[_]} {(_)} {(_)}|{field}|{field}|{[ Go now ]} {[ Submit ]}|");
    CHECK_EQ(submit(d), "https://example.com/s?h=a%26b&q=x+y&d=2&r=a&s=Second+one&t=line%0D%0A%C3%A9&go=1#x");
    d.setValue(1, "z+1");
    d.toggle(2);
    d.toggle(3);
    d.toggle(5);
    d.select(6, 0);
    d.select(6, 9);
    CHECK_EQ(submit(d), "https://example.com/s?h=a%26b&q=z%2B1&c=on&r=b&s=1&t=line%0D%0A%C3%A9&go=1#x");
    CHECK(d.fieldOfLink(d.getFields()[1].link) == 1 && d.fieldOfLink(NO_LINK) == NO_FIELD);
    CHECK(d.getLink(d.getFields()[1].link).empty());

    // No action: the page itself
    CHECK_EQ(submit(parse("<form><input name=q></form>")), "https://example.com/dir/page.html?q=");
    CHECK_EQ(submit(parse("<form method=POST action='/p?k=1#f'><input name=q value='a b'><input name=r value=2></form>")),
        "POST https://example.com/p?k=1#f q=a+b&r=2");
    CHECK_EQ(submit(parse("<form method=put action=/p><input name=q></form>")), "https://example.com/p?q=");
    CHECK_EQ(submit(parse("<form method=post enctype='multipart/form-data'><input name=q></form>")), "error 1");
    CHECK_EQ(submit(parse("<form method=dialog><input name=q></form>")), "error 1");
    CHECK_EQ(submit(parse("<form method=post><input type=password name=p></form>")), "error 2");
    CHECK_EQ(submit(parse("<form><input name=u><input type=password name=p></form>")), "error 2");
    CHECK_EQ(submit(parse("<form action='javascript:go()'><input name=q></form>")), "error 3");
    CHECK_EQ(submit(parse("<form action='file:///etc/passwd'><input name=q></form>")), "error 3");
    // Forms in tables are closed before their fields
    CHECK_EQ(submit(parse("<table><form action=/t><tr><td><input name=q value=1></td></tr></form></table>")),
        "https://example.com/t?q=1");
    // Text around a field
    CHECK_EQ(dump(parse("<form>a <input name=q> b</form>")), "~a|{field}|b|");

    const Document layoutOf = parse("<form><input name=q><input type=submit></form>");
    FixedMeasurer measurer;
    Layout layout;
    layout.reset(500, &measurer);
    layout.update(layoutOf);
    CHECK(layout.getLines().size() == 2 && layout.getLines()[0].imageWidth == 180);
    CHECK(layout.linkAt(layoutOf, 5, 5) == layoutOf.getFields()[0].link);

    // Junk must not crash
    std::srand(5);
    static const char* const parts[] = { "<form>", "</form>", "<table>", "<tr>", "<input ", "type=radio ", "name=a ", ">", "<select>",
        "<option>", "</select>", "<textarea>", "<button>", "x ", "<a href=/y>", "</a>", "checked ", "value=\xC3\xA9 " };
    for (int round = 0; round < 2000; round++) {
        std::string junk;
        for (int i = 0; i < 40; i++) junk += parts[std::rand() % (sizeof(parts) / sizeof(parts[0]))];
        const Document result = parse(junk, 1 + std::rand() % 40, round % 2 ? 1 << 20 : 700);
        layout.reset(55, &measurer);
        layout.update(result);
        for (uint16_t form = 0; form < result.getForms().size(); form++) submit(result, form);
    }
}

static void testLayout() {
    const Document d = parse("<p>aaa bbb ccc <a href=/l>ddddddddddddd</a></p>");
    FixedMeasurer measurer;
    Layout layout;
    layout.reset(80, &measurer);
    layout.update(d);
    std::string out;
    for (const auto& line : layout.getLines()) out += std::string(d.getText() + line.start, line.length) + "/";
    CHECK_EQ(out, "aaa bbb/ccc/dddddddd/ddddd/");
    CHECK(layout.getHeight() == 80);
    CHECK(layout.linkAt(d, 5, 45) == 0);
    CHECK(layout.linkAt(d, 5, 5) == NO_LINK);
    CHECK(layout.lineOfLink(d, 0) == 2);
    CHECK(layout.lineAt(45) == 2);
}

static std::string readFile(const std::string& path) {
    std::ifstream stream(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(stream), {});
}

static void testImages() {
    struct Sample { const char* name; ImageType type; uint32_t width, height; bool alpha; };
    const Sample samples[] = {
        { "small.png", ImageType::Png, 64, 64, false },
        { "photo.jpg", ImageType::Jpeg, 160, 100, false },
        { "transparent.png", ImageType::Png, 120, 80, true },
        { "wide.png", ImageType::Png, 1200, 300, false },
        { "small.gif", ImageType::Unknown, 0, 0, false },
    };
    for (const auto& sample : samples) {
        const std::string data = readFile(std::string("../assets/images/") + sample.name);
        const auto* bytes = reinterpret_cast<const uint8_t*>(data.data());
        const ImageInfo info = readImageInfo(bytes, data.size());
        CHECK(info.type == sample.type);
        if (info.type == ImageType::Unknown) {
            CHECK(decodeMemory(info) == 0);
            continue;
        }
        CHECK(info.width == sample.width && info.height == sample.height && info.alpha == sample.alpha);
        CHECK(decodeMemory(info) >= static_cast<uint64_t>(sample.width) * sample.height * 6);
        uint32_t width = 0;
        uint32_t height = 0;
        fitImage(info.width, info.height, 0, 0, 300, width, height);
        CHECK(width <= 300 && width > 0 && height > 0);
        Bitmap bitmap;
        CHECK(decodeImage(bytes, data.size(), width, height, bitmap));
        freeImageMemory(bitmap.pixels);
        // Truncated and damaged files must not crash
        std::srand(7);
        for (int round = 0; round < 200; round++) {
            std::string damaged = data.substr(0, 1 + std::rand() % data.size());
            for (int i = 0; i < 4; i++) damaged[std::rand() % damaged.size()] = static_cast<char>(std::rand());
            const auto* junk = reinterpret_cast<const uint8_t*>(damaged.data());
            const ImageInfo found = readImageInfo(junk, damaged.size());
            if (decodeMemory(found) > 0 && decodeMemory(found) < (64 << 20) && decodeImage(junk, damaged.size(), 20, 20, bitmap)) {
                freeImageMemory(bitmap.pixels);
            }
        }
    }
    uint32_t width = 0;
    uint32_t height = 0;
    fitImage(1000, 500, 0, 100, 0, width, height);
    CHECK(width == 200 && height == 100);
    fitImage(100, 50, 400, 0, 80, width, height);
    CHECK(width == 80 && height == 40);
    fitImage(100, 50, 0, 0, 500, width, height, 200);
    CHECK(width == 200 && height == 100);
    fitImage(400, 200, 0, 0, 100, width, height, 75);
    CHECK(width == 100 && height == 50);

    Document document(1 << 20);
    HtmlParser parser;
    parser.begin(&document, "https://x.org/a/", "", false);
    parser.enableImages();
    const std::string html = "a <a href=/l><img src=p.png width=40 alt=pic></a> b<img src=dot.gif width=1><img src=logo.SVG?v=2><img src=q.jpg>";
    parser.feed(html.data(), html.size());
    parser.finish();
    CHECK_EQ(dump(document), "a|{[pic]}|b|*[image]*|");
    CHECK(document.getImages().size() == 2);
    CHECK_EQ(toStd(document.getImages()[0].url), "https://x.org/a/p.png");
    CHECK(document.getImages()[0].width == 40);
}

static void testReviewed() {
    uint32_t width = 0;
    uint32_t height = 0;
    fitImage(10, 1000, 0, 20, 0, width, height);
    CHECK(width == 1 && height == 20);

    CHECK(cachePolicy("x-max-age=3600, max-age=0", "", "").lifetime == 0);
    CHECK(!cachePolicy("", "", "", "Accept-Encoding, Accept").store);
    CHECK(cachePolicy("", "", "", "Accept-Encoding").store);
    CHECK(downloadName("https://x/" + std::string(79, 'a') + "." + std::string(11, 'b'), "", "").back() == 'a');

    // The character set is declared after the first chunk, and a surrogate isn't UTF-8
    TextDecoder decoder;
    std::string out;
    decoder.begin("");
    decoder.feed("<", 1, out);
    const std::string rest = "meta charset=iso-8859-1>\xC3\xA9";
    decoder.feed(rest.data(), rest.size(), out);
    decoder.finish(out);
    CHECK_EQ(out, "<meta charset=iso-8859-1>\xC3\x83\xC2\xA9");
    out.clear();
    decoder.begin("utf-8");
    decoder.feed("\xED\xA0\x80", 3, out);
    CHECK(out != "\xED\xA0\x80");

    // Only a meta element declares the encoding, however the page is cut into chunks
    auto decode = [](const std::string& page, size_t chunk) {
        TextDecoder text;
        std::string result;
        text.begin("");
        for (size_t i = 0; i < page.size(); i += chunk) text.feed(page.data() + i, std::min(chunk, page.size() - i), result);
        text.finish(result);
        return result;
    };
    const std::string words = "<!-- <meta charset=latin1> --><script>'<meta charset=latin1>'</script><p>charset=windows-1252 caf\xC3\xA9";
    CHECK_EQ(decode(words, 3), words);
    const std::string declared = std::string(1010, ' ') + "<meta http-equiv=\"Content-Type\" content=\"text/html; charset=iso-8859-1\">\xE9";
    CHECK(decode(declared, 1024) == decode(declared, 1 << 20));
    CHECK_EQ(decode(declared, 7).substr(declared.size() - 1), "\xC3\xA9");
    CHECK_EQ(decode("caf\xE9", 2), "caf\xC3\xA9");

    Bookmarks longest;
    longest.load("/tmp/webbrowser-long-test");
    CHECK(!longest.add("https://x/" + std::string(4096, 'a'), "n"));
    remove("/tmp/webbrowser-long-test");

    // An anchor inside a paragraph points to that paragraph
    Document document(1 << 20);
    document.beginBlock(BlockKind::Text, 0, false);
    document.append("before", 6, 0, NO_LINK);
    document.addAnchor("inline");
    document.append("after", 5, 0, NO_LINK);
    document.beginBlock(BlockKind::Text, 0, false);
    document.addAnchor("next");
    document.append("x", 1, 0, NO_LINK);
    document.endBlock();
    CHECK(document.findAnchor("inline") == 0 && document.findAnchor("next") == 1);

    Document small(sizeof(Run) + 1);
    small.append("a", 1, 0, NO_LINK);
    small.endBlock();
    CHECK(small.getSize() <= sizeof(Run) + 1 && small.isTruncated());
}

static void testBookmarks() {
    const std::string path = "/tmp/webbrowser-bookmarks-test";
    remove(path.c_str());
    Bookmarks bookmarks;
    bookmarks.load(path);
    CHECK(bookmarks.getAll().empty());
    CHECK(bookmarks.add("https://a/", "A\tname\nhere"));
    CHECK(bookmarks.add("https://b/", ""));
    CHECK(bookmarks.add("https://a/", "A again"));
    CHECK(!bookmarks.add("", "x"));
    CHECK(bookmarks.rename(1, "Bee"));
    Bookmarks reloaded;
    reloaded.load(path);
    CHECK(reloaded.getAll().size() == 2);
    CHECK_EQ(reloaded.getAll()[0].name, "A again");
    CHECK_EQ(reloaded.getAll()[1].name, "Bee");
    CHECK_EQ(reloaded.getAll()[1].url, "https://b/");
    CHECK(reloaded.remove(0) && !reloaded.remove(5));
    bookmarks.load(path);
    CHECK(bookmarks.getAll().size() == 1);
    remove(path.c_str());
}

static void testDownloads() {
    CHECK_EQ(downloadName("https://x.org/a/file%20one.zip?x=1", "", ""), "file one.zip");
    CHECK_EQ(downloadName("https://x.org/", "", "application/pdf"), "download.pdf");
    CHECK_EQ(downloadName("https://x.org/get", "attachment; filename=\"../../etc/pa:ss\"", "text/plain; charset=x"), "pa_ss.txt");
    CHECK_EQ(downloadName("https://x.org/get", "attachment; filename*=UTF-8''r%C3%A9.bin", ""), "r\xC3\xA9.bin");
    CHECK_EQ(downloadName("https://x.org/..%2F..%2Fboot", "", ""), "boot");
    CHECK(downloadName("https://x.org/" + std::string(300, 'a') + ".tar", "", "").size() == 80);
    CHECK(isAttachment("Attachment; filename=a") && !isAttachment("inline"));

    const std::string list = "/tmp/webbrowser-downloads-test";
    remove(list.c_str());
    CHECK_EQ(freePath(list), list);
    Downloads downloads;
    downloads.load(list);
    for (int i = 0; i < 14; i++) {
        const uint32_t id = downloads.add("https://x/" + std::to_string(i), "/sd/f" + std::to_string(i));
        downloads.setState(id, DownloadState::Done, 100 + i);
    }
    CHECK(downloads.getAll().size() == Downloads::MAX_HISTORY);
    CHECK_EQ(downloads.getAll().front().getName(), "f4");
    const uint32_t waiting = downloads.add("https://x/w", "/sd/w");
    CHECK(downloads.nextWaiting() != nullptr && downloads.nextWaiting()->id == waiting);
    CHECK(downloads.getAll().size() == 11);
    CHECK_EQ(freePath(list), "/tmp/webbrowser-downloads-test-1");

    Downloads reloaded;
    reloaded.load(list);
    // What didn't finish is cancelled, and counts towards the history
    CHECK(reloaded.getAll().size() == 10 && reloaded.nextWaiting() == nullptr);
    CHECK(reloaded.getAll().back().state == DownloadState::Cancelled);
    CHECK(reloaded.getAll().front().bytes == 105);
    reloaded.clearFinished();
    CHECK(reloaded.getAll().empty());

    // A pending download holds its name, and a finished one takes its file over from older entries
    const uint32_t first = reloaded.add("https://x/1", "/sd/same");
    CHECK(reloaded.isPending("/sd/same"));
    CHECK_EQ(reloaded.freeTarget("/sd/same"), "/sd/same-1");
    reloaded.setState(first, DownloadState::Done, 1);
    const uint32_t second = reloaded.add("https://x/2", "/sd/same");
    reloaded.setState(second, DownloadState::Failed);
    CHECK(reloaded.getAll().size() == 2);
    reloaded.setState(reloaded.add("https://x/3", "/sd/same"), DownloadState::Done, 3);
    CHECK(reloaded.getAll().size() == 2 && reloaded.find(first) == nullptr);
    remove(list.c_str());
}

static void testCache() {
    CHECK(parseHttpDate("Sun, 06 Nov 1994 08:49:37 GMT") == 784111777);
    CHECK(!cachePolicy("private, no-store", "", "").store);
    CHECK(cachePolicy("max-age=60", "", "").lifetime == 60);
    CHECK(cachePolicy("no-cache", "", "").lifetime == 0);
    CHECK(cachePolicy("", "Sun, 06 Nov 1994 09:49:37 GMT", "Sun, 06 Nov 1994 08:49:37 GMT").lifetime == 3600);
    CHECK(cachePolicy("", "0", "").lifetime == 0);

    system("rm -rf /tmp/webbrowser-cache-test");
    CacheEntry entry;
    std::string body;
    {
        HttpCache redirected;
        redirected.open("/tmp/webbrowser-cache-test", 4000);
        redirected.beginStore("https://x/r");
        redirected.write("a", 1);
        redirected.commitStore({ "https://x/r", "https://x/t", "text/html", "", "", 0, 0, std::string() });
        // An empty fragment is kept, unlike none
        CHECK(redirected.lookup("https://x/r", entry, body) && entry.fragment && entry.fragment->empty());
        redirected.clear();
    }
    {
        HttpCache cache;
        cache.open("/tmp/webbrowser-cache-test", 4000);
        for (int i = 0; i < 8; i++) {
            const std::string url = "https://x/" + std::to_string(i);
            cache.beginStore(url);
            const std::string data(900, 'a' + i);
            cache.write(data.data(), data.size());
            cache.commitStore({ url, url, "text/html", "\"t\"", "", 2000000000, 0 });
            // Keeps the first one in use
            CHECK(cache.lookup("https://x/0", entry, body));
        }
        CHECK(cache.getTotalSize() <= 4000);
        CHECK(!cache.lookup("https://x/1", entry, body));
        cache.beginStore("https://x/big");
        const std::string big(2000, 'b');
        cache.write(big.data(), big.size());
        cache.commitStore({ "https://x/big", "", "", "", "", 0, 0 });
        CHECK(!cache.lookup("https://x/big", entry, body));
    }
    HttpCache reopened;
    reopened.open("/tmp/webbrowser-cache-test", 4000);
    CHECK(reopened.lookup("https://x/7", entry, body));
    CHECK(entry.etag == "\"t\"" && entry.size == 900 && isFresh(entry, 1800000000) && !isFresh(entry, 100));
    std::ifstream stream(body);
    CHECK(stream.get() == 'a' + 7);
    reopened.clear();
    CHECK(reopened.getTotalSize() == 0 && !reopened.lookup("https://x/7", entry, body));
    system("rm -rf /tmp/webbrowser-cache-test");
}

int main() {
    testUrls();
    testFileUrls();
    testParser();
    testForms();
    testReviewed();
    testLayout();
    testImages();
    testBookmarks();
    testDownloads();
    testCache();
    std::printf(failures == 0 ? "All tests passed\n" : "%d failures\n", failures);
    return failures == 0 ? 0 : 1;
}
