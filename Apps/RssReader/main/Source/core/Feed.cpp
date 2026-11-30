#include "Feed.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rss {

namespace {

constexpr size_t MAX_TAG = 1024;
/** Markup takes room that the text doesn't */
constexpr size_t MAX_CAPTURE = MAX_BODY * 3;

std::string lowered(std::string text) {
    for (auto& c : text) {
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    }
    return text;
}

std::string trimmed(const std::string& text) {
    const auto start = text.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    return text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
}

std::string attribute(const std::string& tag, const char* name) {
    const size_t length = strlen(name);
    for (size_t at = tag.find(name); at != std::string::npos; at = tag.find(name, at + 1)) {
        if (at == 0 || !strchr(" \t\r\n", tag[at - 1])) continue;
        size_t i = at + length;
        while (i < tag.size() && strchr(" \t\r\n", tag[i])) i++;
        if (i >= tag.size() || tag[i] != '=') continue;
        i++;
        while (i < tag.size() && strchr(" \t\r\n", tag[i])) i++;
        if (i >= tag.size() || (tag[i] != '"' && tag[i] != '\'')) continue;
        const auto end = tag.find(tag[i], i + 1);
        if (end == std::string::npos) return "";
        return decodeEntities(tag.substr(i + 1, end - i - 1));
    }
    return "";
}

/** The fonts of the device may lack typographic punctuation, so that is written as ASCII */
void appendCodepoint(std::string& out, uint32_t code) {
    switch (code) {
        case 0x00A0: out += ' '; return;
        case 0x2018: case 0x2019: case 0x201A: case 0x2032: out += '\''; return;
        case 0x201C: case 0x201D: case 0x201E: case 0x2033: out += '"'; return;
        case 0x2010: case 0x2011: case 0x2012: case 0x2013: out += '-'; return;
        case 0x2014: case 0x2015: out += "--"; return;
        case 0x2026: out += "..."; return;
        case 0x00AD: case 0x200B: case 0xFEFF: return;
        default: break;
    }
    if (code == 0 || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) return;
    if (code < 0x80) {
        out += static_cast<char>(code);
    } else if (code < 0x800) {
        out += static_cast<char>(0xC0 | (code >> 6));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        out += static_cast<char>(0xE0 | (code >> 12));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (code >> 18));
        out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
}

/** Valid UTF-8 with simplified punctuation. Latin-1 and Windows-1252 input is converted. */
std::string clean(const std::string& in, bool latin) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size();) {
        const auto lead = static_cast<uint8_t>(in[i]);
        if (lead < 0x80) {
            out += in[i++];
            continue;
        }
        if (latin) {
            uint32_t code = lead;
            if (lead == 0x91 || lead == 0x92) code = '\'';
            else if (lead == 0x93 || lead == 0x94) code = '"';
            else if (lead == 0x96 || lead == 0x97) code = '-';
            else if (lead == 0x85) code = 0x2026;
            appendCodepoint(out, code);
            i++;
            continue;
        }
        const int count = (lead & 0xE0) == 0xC0 ? 1 : (lead & 0xF0) == 0xE0 ? 2 : (lead & 0xF8) == 0xF0 ? 3 : 0;
        uint32_t code = lead & (0x3F >> count);
        int read = 0;
        while (read < count && i + 1 + read < in.size() && (in[i + 1 + read] & 0xC0) == 0x80) {
            code = (code << 6) | (in[i + 1 + read] & 0x3F);
            read++;
        }
        if (count > 0 && read == count) appendCodepoint(out, code);
        i += 1 + read;
    }
    return out;
}

bool isText(const std::string& type) {
    return type.empty() || type == "text";
}

/** Entities decoded and white space collapsed, keeping anything that looks like a tag */
std::string plainLine(const std::string& text) {
    std::string out;
    bool space = false;
    for (const char c : decodeEntities(text)) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            space = !out.empty();
        } else {
            if (space) out += ' ';
            space = false;
            out += c;
        }
    }
    return out;
}

std::string singleLine(const std::string& text) {
    auto result = htmlToText(text);
    std::replace(result.begin(), result.end(), '\n', ' ');
    return result;
}

}

std::string decodeEntities(const std::string& text) {
    static constexpr struct { const char* name; uint32_t code; } NAMED[] = {
        {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", ' '},
        {"mdash", 0x2014}, {"ndash", 0x2013}, {"hellip", 0x2026}, {"lsquo", 0x2018}, {"rsquo", 0x2019},
        {"ldquo", 0x201C}, {"rdquo", 0x201D}, {"copy", 0xA9}, {"euro", 0x20AC}, {"eacute", 0xE9},
        {nullptr, 0}
    };
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] == '&') {
            const auto end = text.find(';', i + 1);
            if (end != std::string::npos && end - i <= 10) {
                const auto name = text.substr(i + 1, end - i - 1);
                if (name.size() > 1 && name[0] == '#') {
                    const bool hex = name[1] == 'x' || name[1] == 'X';
                    appendCodepoint(out, strtoul(name.c_str() + (hex ? 2 : 1), nullptr, hex ? 16 : 10));
                    i = end;
                    continue;
                }
                bool found = false;
                for (int n = 0; NAMED[n].name != nullptr && !found; n++) {
                    if (name == NAMED[n].name) {
                        appendCodepoint(out, NAMED[n].code);
                        found = true;
                    }
                }
                if (found) {
                    i = end;
                    continue;
                }
            }
        }
        out += text[i];
    }
    return out;
}

std::string htmlToText(const std::string& html) {
    std::string stripped;
    stripped.reserve(html.size());
    for (size_t i = 0; i < html.size(); i++) {
        const char c = html[i];
        const char next = i + 1 < html.size() ? html[i + 1] : 0;
        const bool opensTag = c == '<' && (next == '/' || next == '!' || ((next | 0x20) >= 'a' && (next | 0x20) <= 'z'));
        if (!opensTag) {
            stripped += (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
            continue;
        }
        const auto end = html.find('>', i);
        if (end == std::string::npos) break;
        size_t start = i + 1;
        if (html[start] == '/') start++;
        size_t stop = start;
        while (stop < end && !strchr(" \t\r\n/", html[stop])) stop++;
        const auto name = lowered(html.substr(start, stop - start));
        if (name == "script" || name == "style") {
            if (next != '/') {
                const auto close = html.find("</" + name, end);
                if (close == std::string::npos) break;
                const auto closeEnd = html.find('>', close);
                if (closeEnd == std::string::npos) break;
                i = closeEnd;
                continue;
            }
        } else if (name == "p" || name == "br" || name == "div" || name == "li" || name == "tr" ||
            name == "blockquote" || name == "pre" || (name.size() == 2 && name[0] == 'h')) {
            stripped += '\n';
        }
        i = end;
    }

    const auto decoded = decodeEntities(stripped);
    std::string out;
    out.reserve(decoded.size());
    bool space = false;
    bool line = false;
    for (const char c : decoded) {
        if (c == '\n') {
            line = true;
        } else if (c == ' ' || c == '\t' || c == '\r') {
            space = true;
        } else {
            if (!out.empty() && (line || space)) out += line ? '\n' : ' ';
            line = space = false;
            out += c;
        }
    }
    return out;
}

int64_t parseDate(const std::string& input) {
    const auto text = trimmed(input);
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0, used = 0;
    std::string zone;
    if (sscanf(text.c_str(), "%4d-%2d-%2d%n", &year, &month, &day, &used) == 3) {
        size_t i = used;
        if (i < text.size() && (text[i] == 'T' || text[i] == ' ')) {
            int length = 0;
            if (sscanf(text.c_str() + i + 1, "%2d:%2d%n", &hour, &minute, &length) == 2) i += 1 + length;
            if (sscanf(text.c_str() + i, ":%2d%n", &second, &length) == 1) i += length;
            while (i < text.size() && (text[i] == '.' || (text[i] >= '0' && text[i] <= '9'))) i++;
            zone = text.substr(i);
        }
    } else {
        // "Sat, 28 Nov 2026 10:00:00 +0100", where the weekday is optional
        const auto comma = text.find(',');
        const char* start = text.c_str() + (comma == std::string::npos ? 0 : comma + 1);
        char name[4] = {};
        if (sscanf(start, " %2d %3s %4d %2d:%2d%n", &day, name, &year, &hour, &minute, &used) != 5) return 0;
        static constexpr const char* MONTHS = "janfebmaraprmayjunjulaugsepoctnovdec";
        const auto wanted = lowered(name);
        const char* found = wanted.size() == 3 ? strstr(MONTHS, wanted.c_str()) : nullptr;
        if (found == nullptr) return 0;
        month = static_cast<int>(found - MONTHS) / 3 + 1;
        int length = 0;
        if (sscanf(start + used, ":%2d%n", &second, &length) == 1) used += length;
        zone = trimmed(start + used);
        if (year < 100) year += 2000;
    }
    if (year < 1970 || year > 9999 || month < 1 || month > 12 || day < 1 || day > 31) return 0;

    int offset = 0;
    if (!zone.empty() && (zone[0] == '+' || zone[0] == '-')) {
        int hours = 0, minutes = 0;
        if (sscanf(zone.c_str() + 1, "%2d:%2d", &hours, &minutes) != 2) sscanf(zone.c_str() + 1, "%2d%2d", &hours, &minutes);
        offset = (hours * 60 + minutes) * 60 * (zone[0] == '-' ? -1 : 1);
    } else {
        // The North American names of RFC 822. GMT, UT and Z are no offset.
        static constexpr struct { const char* name; int hours; } ZONES[] = {
            {"est", -5}, {"edt", -4}, {"cst", -6}, {"cdt", -5}, {"mst", -7}, {"mdt", -6}, {"pst", -8}, {"pdt", -7},
            {nullptr, 0}
        };
        const auto wanted = lowered(zone);
        for (int i = 0; ZONES[i].name != nullptr; i++) {
            if (wanted == ZONES[i].name) offset = ZONES[i].hours * 3600;
        }
    }

    // Days since 1970-01-01, with March as the first month of the year
    const int y = year - (month <= 2);
    const int era = y / 400;
    const int yearOfEra = y - era * 400;
    const int dayOfYear = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const int dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    const int64_t days = static_cast<int64_t>(era) * 146097 + dayOfEra - 719468;
    return days * 86400 + hour * 3600 + minute * 60 + second - offset;
}

std::string age(int64_t date, int64_t now) {
    // A clock that was never set is before 2025
    if (date <= 0 || now < 1735689600) return "";
    const int64_t seconds = now > date ? now - date : 0;
    char buffer[24];
    if (seconds < 3600) snprintf(buffer, sizeof(buffer), "%dm", static_cast<int>(seconds / 60));
    else if (seconds < 86400) snprintf(buffer, sizeof(buffer), "%dh", static_cast<int>(seconds / 3600));
    else snprintf(buffer, sizeof(buffer), "%dd", static_cast<int>(seconds / 86400));
    return buffer;
}

std::string normalizeUrl(const std::string& input) {
    auto url = trimmed(input);
    if (url.empty() || url.find_first_of(" \t\r\n") != std::string::npos) return "";
    const auto scheme = url.find("://");
    if (scheme == std::string::npos) {
        url = "https://" + url;
    } else {
        const auto name = lowered(url.substr(0, scheme));
        if (name != "http" && name != "https") return "";
        url = name + url.substr(scheme);
    }
    const auto host = url.find("://") + 3;
    if (host >= url.size() || url[host] == '/') return "";
    return url;
}

bool isValidUrl(const std::string& input) {
    const auto url = normalizeUrl(input);
    if (url.empty()) return false;
    const auto start = url.find("://") + 3;
    const auto end = url.find_first_of("/?#", start);
    const auto host = url.substr(start, end == std::string::npos ? end : end - start);
    const auto name = host.substr(0, host.find(':'));
    // A dot with something on both sides, so that a half typed address doesn't count
    const auto dot = name.find('.');
    return name == "localhost" || (dot != std::string::npos && dot > 0 && name.back() != '.');
}

std::string resolveUrl(const std::string& base, const std::string& location) {
    if (location.empty() || location.find("://") != std::string::npos) return location;
    const auto scheme = base.find("://");
    if (scheme == std::string::npos) return location;
    if (location.compare(0, 2, "//") == 0) return base.substr(0, scheme + 1) + location;
    // A query or a fragment keeps the path
    if (location[0] == '#') return base.substr(0, base.find('#')) + location;
    if (location[0] == '?') {
        const auto end = base.find_first_of("?#");
        const auto kept = base.substr(0, end);
        return (kept.find('/', scheme + 3) == std::string::npos ? kept + "/" : kept) + location;
    }
    const auto path = base.find('/', scheme + 3);
    const auto root = base.substr(0, path);
    if (location[0] == '/') return root + location;
    if (path == std::string::npos) return root + "/" + location;
    const auto query = base.find('?');
    const auto directory = base.substr(0, base.rfind('/', query) + 1);
    return directory + location;
}

void Parser::feed(const char* data, size_t size) {
    for (size_t i = 0; i < size && !isFull(); i++) {
        const char c = data[i];
        switch (state) {
            case State::Text:
                if (c == '<') {
                    state = State::Tag;
                    tag.clear();
                    quote = 0;
                } else {
                    append(c);
                }
                break;
            case State::Tag:
                if (quote != 0) {
                    if (c == quote) quote = 0;
                } else if (c == '>') {
                    handleTag();
                    state = State::Text;
                    break;
                } else if ((c == '"' || c == '\'') && !tag.empty() && tag[0] != '!') {
                    quote = c;
                }
                if (tag.size() < MAX_TAG) tag += c;
                if (tag == "!--") {
                    state = State::Comment;
                    tag.clear();
                } else if (tag == "![CDATA[") {
                    state = State::Cdata;
                    tag.clear();
                }
                break;
            case State::Comment:
                // "tag" holds the last two characters
                if (c == '>' && tag == "--") {
                    state = State::Text;
                } else {
                    tag += c;
                    if (tag.size() > 2) tag.erase(0, 1);
                }
                break;
            case State::Cdata:
                // "tag" holds what may be the start of "]]>"
                if (c == '>' && tag == "]]") {
                    state = State::Text;
                    break;
                }
                tag += c;
                if (tag.size() > 2) {
                    append(tag[0]);
                    tag.erase(0, 1);
                }
                break;
        }
    }
}

void Parser::append(char c) {
    if (field != Field::None && text.size() < MAX_CAPTURE) text += c;
}

void Parser::handleTag() {
    if (tag.empty() || tag[0] == '!') return;
    if (tag[0] == '?') {
        const auto encoding = lowered(attribute(tag, "encoding"));
        if (tag.compare(0, 4, "?xml") == 0 && (encoding.find("8859") != std::string::npos || encoding.find("1252") != std::string::npos)) latin = true;
        return;
    }
    const bool closing = tag[0] == '/';
    const bool selfClosing = tag.back() == '/';
    const size_t start = closing ? 1 : 0;
    size_t end = start;
    while (end < tag.size() && !strchr(" \t\r\n/", tag[end])) end++;
    auto name = lowered(tag.substr(start, end - start));
    // Atom elements may all have a namespace prefix, which the root shows
    if (!prefix.empty() && name.compare(0, prefix.size(), prefix) == 0) name.erase(0, prefix.size());

    if (field != Field::None) {
        // Markup inside a field, e.g. XHTML content of Atom
        if (name == fieldName) {
            if (closing && fieldDepth == 0) {
                store();
                return;
            }
            if (closing) fieldDepth--;
            else if (!selfClosing) fieldDepth++;
        }
        for (const char c : "<" + tag + ">") append(c);
        return;
    }

    if (closing) {
        endElement(name);
    } else {
        startElement(name, selfClosing);
    }
}

void Parser::capture(Field newField, const std::string& name) {
    field = newField;
    fieldType = lowered(attribute(tag, "type"));
    fieldName = name;
    fieldDepth = 0;
    text.clear();
}

void Parser::startElement(const std::string& name, bool selfClosing) {
    if (!rootSeen) {
        rootSeen = true;
        const auto colon = name.find(':');
        if (colon != std::string::npos && name.compare(colon + 1, std::string::npos, "feed") == 0) {
            prefix = name.substr(0, colon + 1);
            recognized = true;
            atom = true;
            return;
        }
        atom = name == "feed";
        recognized = atom || name == "rss" || name == "rdf:rdf";
        return;
    }
    if (!recognized) return;
    // The titles and links of these aren't those of the feed or the item
    if (name == "image" || name == "source" || name == "textinput") {
        if (!selfClosing) skipDepth++;
        return;
    }
    if (skipDepth > 0) return;

    if (name == "item" || name == "entry") {
        inItem = true;
        inAuthor = false;
        item = {};
        summary.clear();
        updated = 0;
        return;
    }
    if (inItem && name == "link") {
        const auto href = attribute(tag, "href");
        if (!href.empty()) {
            const auto rel = attribute(tag, "rel");
            if (rel.empty() || rel == "alternate") item.link = href;
            return;
        }
    }
    if (selfClosing) return;

    if (!inItem) {
        if (name == "title" && title.empty()) capture(Field::FeedTitle, name);
        return;
    }
    if (name == "author") {
        // Atom wraps a <name>, RSS has text
        inAuthor = true;
        capture(Field::Author, name);
    } else if (name == "dc:creator") capture(Field::Author, name);
    else if (name == "title") capture(Field::Title, name);
    else if (name == "link") capture(Field::Link, name);
    else if (name == "guid" || name == "id") capture(Field::Key, name);
    else if (name == "pubdate" || name == "published" || name == "dc:date") capture(Field::Date, name);
    else if (name == "updated") capture(Field::Updated, name);
    else if (name == "content:encoded" || name == "content") capture(Field::Body, name);
    else if (name == "description" || name == "summary") capture(Field::Summary, name);
}

void Parser::endElement(const std::string& name) {
    if (name == "image" || name == "source" || name == "textinput") {
        if (skipDepth > 0) skipDepth--;
    } else if (inItem && (name == "item" || name == "entry")) {
        finishItem();
    }
}

void Parser::store() {
    // Text that is escaped markup, or CDATA, is decoded once to get the markup or the characters
    const auto raw = clean(text, latin);
    const auto markup = raw.find('<') == std::string::npos ? decodeEntities(raw) : raw;
    switch (field) {
        // In Atom a title is text unless it says otherwise, so what looks like markup stays
        case Field::FeedTitle: title = atom && isText(fieldType) ? plainLine(raw) : singleLine(markup); break;
        case Field::Title: item.title = atom && isText(fieldType) ? plainLine(raw) : singleLine(markup); break;
        case Field::Link: item.link = trimmed(decodeEntities(raw)); break;
        case Field::Key: item.key = trimmed(decodeEntities(raw)); break;
        case Field::Date: item.date = parseDate(raw); break;
        case Field::Updated: updated = parseDate(raw); break;
        case Field::Body: item.body = atom && isText(fieldType) ? trimmed(decodeEntities(raw)) : htmlToText(markup); break;
        case Field::Summary: summary = atom && isText(fieldType) ? trimmed(decodeEntities(raw)) : htmlToText(markup); break;
        case Field::Author: {
            std::string value = raw;
            if (inAuthor) {
                const auto open = "<" + prefix + "name>";
                const auto start = value.find(open);
                if (start != std::string::npos) {
                    const auto end = value.find("</" + prefix + "name>", start);
                    value = value.substr(start + open.size(), end == std::string::npos ? end : end - start - open.size());
                }
                inAuthor = false;
            }
            item.author = singleLine(value);
            break;
        }
        case Field::None: break;
    }
    field = Field::None;
    text.clear();
}

void Parser::finishItem() {
    inItem = false;
    if (item.body.empty()) item.body = summary;
    if (item.body.size() > MAX_BODY) {
        size_t end = MAX_BODY;
        // Not in the middle of a character
        while (end > 0 && (item.body[end] & 0xC0) == 0x80) end--;
        item.body.resize(end);
        item.body += "...";
    }
    if (item.date == 0) item.date = updated;
    if (item.title.empty()) item.title = "(untitled)";
    if (item.key.empty()) {
        // Links and titles recur, e.g. "Daily summary". The key is made of what the item says itself, not of where
        // it is in the list, so that it stays the same when others are added.
        item.key = item.link.empty() ? item.title : item.link;
        if (item.date != 0) item.key += " " + std::to_string(item.date);
        else if (!item.link.empty()) item.key += " " + item.title;
    }
    // The read state is per key, so two items must not share one
    const std::string key = item.key;
    auto taken = [this](const std::string& wanted) {
        return std::any_of(items.begin(), items.end(), [&wanted](const Item& other) { return other.key == wanted; });
    };
    for (int n = 2; taken(item.key); n++) item.key = key + " #" + std::to_string(n);
    items.push_back(item);
    item = {};
    summary.clear();
}

}
