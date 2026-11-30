#include "Charset.h"

#include <cctype>

namespace web {

namespace {

// Windows-1252 from 0x80 to 0x9F, which Latin-1 leaves to control codes
constexpr uint16_t WINDOWS_1252[33] = {
    0x20AC, 0x81, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0x8D, 0x17D, 0x8F,
    0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0x9D, 0x17E, 0x178, 0
};

// Base letters of U+00C0 to U+00FF
constexpr char LATIN_BASE[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";

struct Fallback {
    uint16_t codepoint;
    char text[5];
};

// Ends with a zero entry: see the ELF loader's handling of pointers past the end of a table
constexpr Fallback FALLBACKS[] = {
    { 0xA0, " " }, { 0xA9, "(c)" }, { 0xAB, "<<" }, { 0xAE, "(R)" }, { 0xB7, "*" }, { 0xBB, ">>" },
    { 0x2010, "-" }, { 0x2011, "-" }, { 0x2012, "-" }, { 0x2013, "-" }, { 0x2014, "--" }, { 0x2015, "--" },
    { 0x2018, "'" }, { 0x2019, "'" }, { 0x201A, "," }, { 0x201C, "\"" }, { 0x201D, "\"" }, { 0x201E, "\"" },
    { 0x2022, "*" }, { 0x2026, "..." }, { 0x2032, "'" }, { 0x2033, "\"" }, { 0x2039, "<" }, { 0x203A, ">" },
    { 0x20AC, "EUR" }, { 0x2122, "(TM)" }, { 0x2190, "<-" }, { 0x2192, "->" }, { 0x2212, "-" },
    { 0, "" }
};

}

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

uint32_t nextUtf8(const char* text, size_t length, size_t& position) {
    const auto first = static_cast<unsigned char>(text[position++]);
    if (first < 0x80) return first;
    int extra = first >= 0xF0 ? 3 : first >= 0xE0 ? 2 : 1;
    uint32_t cp = first & (0x3F >> extra);
    while (extra-- > 0 && position < length && (static_cast<unsigned char>(text[position]) & 0xC0) == 0x80) {
        cp = (cp << 6) | (static_cast<unsigned char>(text[position++]) & 0x3F);
    }
    return cp;
}

const char* asciiFallback(uint32_t cp) {
    for (size_t i = 0; FALLBACKS[i].codepoint != 0; i++) {
        if (FALLBACKS[i].codepoint == cp) return FALLBACKS[i].text;
    }
    if (cp >= 0x2000 && cp <= 0x200A) return " ";
    if (cp >= 0xC0 && cp <= 0xFF) {
        static char letter[2] = {};
        letter[0] = LATIN_BASE[cp - 0xC0];
        return letter;
    }
    return "?";
}

void TextDecoder::select(const std::string& charset) {
    std::string name;
    for (const char c : charset) name += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    latin = name.find("8859-1") != std::string::npos || name.find("1252") != std::string::npos || name.find("latin1") != std::string::npos;
    detected = true;
}

void TextDecoder::begin(const std::string& charset) {
    detected = false;
    latin = false;
    pendingLength = 0;
    prefix.clear();
    if (!charset.empty()) select(charset);
}

namespace {

/** How far into a page its encoding is looked for */
constexpr size_t SNIFF_BYTES = 4096;

bool isBlank(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
}

/** The charset that the attributes of a meta element declare, or "". @a tag is in lower case. */
std::string charsetOfMeta(const std::string& tag) {
    std::string direct;
    std::string content;
    bool isContentType = false;
    size_t i = 0;
    while (i < tag.size()) {
        while (i < tag.size() && (isBlank(tag[i]) || tag[i] == '/')) i++;
        const size_t start = i;
        while (i < tag.size() && !isBlank(tag[i]) && tag[i] != '=' && tag[i] != '/') i++;
        const std::string name = tag.substr(start, i - start);
        while (i < tag.size() && isBlank(tag[i])) i++;
        std::string value;
        if (i < tag.size() && tag[i] == '=') {
            i++;
            while (i < tag.size() && isBlank(tag[i])) i++;
            if (i < tag.size() && (tag[i] == '"' || tag[i] == '\'')) {
                const size_t end = tag.find(tag[i], i + 1);
                value = tag.substr(i + 1, end == std::string::npos ? end : end - i - 1);
                i = end == std::string::npos ? tag.size() : end + 1;
            } else {
                const size_t from = i;
                while (i < tag.size() && !isBlank(tag[i])) i++;
                value = tag.substr(from, i - from);
            }
        }
        if (name == "charset") direct = value;
        else if (name == "http-equiv") isContentType = value == "content-type";
        else if (name == "content") content = value;
        // A name that is empty, e.g. a stray '=', must not stop the loop from advancing
        if (i == start) i++;
    }
    if (!direct.empty() || !isContentType) return direct;
    size_t at = content.find("charset=");
    if (at == std::string::npos) return "";
    at += 8;
    while (at < content.size() && (content[at] == '"' || content[at] == '\'')) at++;
    size_t end = at;
    while (end < content.size() && !isBlank(content[end]) && content[end] != ';' && content[end] != '"' && content[end] != '\'') end++;
    return content.substr(at, end - at);
}

/**
 * Looks for a meta element that declares the encoding, skipping comments and the text of scripts and the like.
 * @return true when found, filling @a name. Only complete elements count.
 */
bool findCharset(const std::string& text, std::string& name) {
    std::string head(text, 0, SNIFF_BYTES);
    for (auto& c : head) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    size_t at = head.find('<');
    while (at != std::string::npos) {
        if (head.compare(at, 4, "<!--") == 0) {
            const size_t end = head.find("-->", at + 4);
            if (end == std::string::npos) break;
            at = head.find('<', end + 3);
            continue;
        }
        // The end of the tag, which quoted values may contain
        size_t end = at + 1;
        char quote = 0;
        while (end < head.size() && (quote != 0 || head[end] != '>')) {
            if (quote != 0) {
                if (head[end] == quote) quote = 0;
            } else if ((head[end] == '"' || head[end] == '\'') && head[end - 1] == '=') {
                quote = head[end];
            }
            end++;
        }
        if (end >= head.size()) break;
        size_t stop = at + 1;
        while (stop < end && !isBlank(head[stop]) && head[stop] != '/') stop++;
        const std::string element = head.substr(at + 1, stop - at - 1);
        if (element == "meta") {
            name = charsetOfMeta(head.substr(stop, end - stop));
            if (!name.empty()) return true;
        } else if (element == "script" || element == "style" || element == "title" || element == "textarea") {
            end = head.find("</" + element, end);
            if (end == std::string::npos) break;
        }
        at = head.find('<', end);
    }
    return false;
}

}

void TextDecoder::feed(const char* data, size_t length, std::string& out) {
    if (detected) {
        decode(data, length, out);
        return;
    }
    // The declaration may be split over the first chunks
    prefix.append(data, length);
    std::string name;
    if (findCharset(prefix, name) || prefix.size() >= SNIFF_BYTES) {
        select(name);
        drain(out);
    }
}

void TextDecoder::finish(std::string& out) {
    if (!detected) {
        std::string name;
        findCharset(prefix, name);
        select(name);
    }
    drain(out);
    // A sequence that the end cut off: those bytes weren't UTF-8
    for (size_t i = 0; i < pendingLength; i++) single(pending[i], out);
    pendingLength = 0;
}

/** Decodes what was held back, which may end halfway through a character */
void TextDecoder::drain(std::string& out) {
    if (prefix.empty()) return;
    decode(prefix.data(), prefix.size(), out);
    prefix.clear();
}

/** A byte of Windows-1252 */
void TextDecoder::single(unsigned char byte, std::string& out) {
    appendUtf8(out, byte >= 0x80 && byte < 0xA0 ? WINDOWS_1252[byte - 0x80] : byte);
}

void TextDecoder::decode(const char* data, size_t length, std::string& out) {
    if (latin) {
        for (size_t i = 0; i < length; i++) single(static_cast<unsigned char>(data[i]), out);
        return;
    }

    size_t i = 0;
    while (i < length || pendingLength > 0) {
        if (pendingLength == 0) {
            const auto byte = static_cast<unsigned char>(data[i++]);
            if (byte < 0x80) {
                out += static_cast<char>(byte);
            } else if (byte >= 0xC2 && byte <= 0xF4) {
                pending[pendingLength++] = byte;
            } else {
                // Not UTF-8: pages often claim it and contain Windows-1252
                single(byte, out);
            }
            continue;
        }
        const size_t needed = pending[0] >= 0xF0 ? 4 : pending[0] >= 0xE0 ? 3 : 2;
        if (pendingLength < needed) {
            if (i >= length) return; // the rest comes with the next chunk
            // The second byte is limited further: no overlong forms, surrogates or values past U+10FFFF
            unsigned char lowest = 0x80;
            unsigned char highest = 0xBF;
            if (pendingLength == 1) {
                if (pending[0] == 0xE0) lowest = 0xA0;
                else if (pending[0] == 0xED) highest = 0x9F;
                else if (pending[0] == 0xF0) lowest = 0x90;
                else if (pending[0] == 0xF4) highest = 0x8F;
            }
            const auto next = static_cast<unsigned char>(data[i]);
            if (next < lowest || next > highest) {
                for (size_t k = 0; k < pendingLength; k++) single(pending[k], out);
                pendingLength = 0;
                continue;
            }
            pending[pendingLength++] = static_cast<unsigned char>(data[i++]);
        }
        if (pendingLength == needed) {
            out.append(reinterpret_cast<const char*>(pending), needed);
            pendingLength = 0;
        }
    }
}

}
