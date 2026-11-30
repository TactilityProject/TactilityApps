#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rss {

constexpr size_t MAX_ITEMS = 20;
constexpr size_t MAX_BODY = 3000;

struct Item {
    /** Identifies the item across refreshes */
    std::string key;
    std::string title;
    std::string author;
    std::string link;
    /** Plain text, paragraphs separated by '\n' */
    std::string body;
    /** Unix time, 0 when unknown */
    int64_t date = 0;
    bool read = false;
};

/**
 * Parses RSS 2.0, RSS 1.0 (RDF) and Atom as it arrives, so that the document isn't kept in memory.
 * It is lenient: it doesn't check that the XML is well-formed.
 */
class Parser {
public:
    void feed(const char* data, size_t size);
    /** True when more data doesn't change the result */
    bool isFull() const { return items.size() >= MAX_ITEMS; }
    /** True when the document is RSS or Atom */
    bool isFeed() const { return recognized; }

    std::string title;
    std::vector<Item> items;

private:
    enum class State { Text, Tag, Comment, Cdata };
    enum class Field { None, FeedTitle, Title, Link, Key, Date, Updated, Body, Summary, Author };

    State state = State::Text;
    std::string tag;
    char quote = 0;
    std::string text;
    Field field = Field::None;
    std::string fieldName;
    /** The "type" attribute of an Atom text field */
    std::string fieldType;
    bool atom = false;
    /** The namespace prefix of an Atom document, with its colon */
    std::string prefix;
    int fieldDepth = 0;
    bool inItem = false;
    bool inAuthor = false;
    int skipDepth = 0;
    bool recognized = false;
    bool rootSeen = false;
    bool latin = false;
    Item item;
    std::string summary;
    int64_t updated = 0;

    void append(char c);
    void handleTag();
    void startElement(const std::string& name, bool selfClosing);
    void endElement(const std::string& name);
    void capture(Field newField, const std::string& name);
    void store();
    void finishItem();
};

std::string decodeEntities(const std::string& text);
/** Markup to plain text: block elements become line breaks, white space is collapsed */
std::string htmlToText(const std::string& html);
/** RFC 822 or ISO 8601 to Unix time, 0 when it can't be read */
int64_t parseDate(const std::string& text);
/** "5m", "3h", "2d", or "" when either time is unknown */
std::string age(int64_t date, int64_t now);
/** Trims, and adds "https://" when there is no scheme. "" when nothing usable is left. */
std::string normalizeUrl(const std::string& url);
/** True when the input, after normalizeUrl(), names a host that can exist */
bool isValidUrl(const std::string& input);
std::string resolveUrl(const std::string& base, const std::string& location);

}
