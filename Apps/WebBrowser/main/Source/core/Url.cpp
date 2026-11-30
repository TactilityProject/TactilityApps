#include "Url.h"

#include <cctype>
#include <vector>

namespace web {

namespace {

constexpr size_t MAX_URL_LENGTH = 2000;

std::string lowered(std::string text) {
    for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

std::string trimmed(const std::string& text) {
    size_t start = 0;
    size_t end = text.size();
    while (start < end && static_cast<unsigned char>(text[start]) <= ' ') start++;
    while (end > start && static_cast<unsigned char>(text[end - 1]) <= ' ') end--;
    return text.substr(start, end - start);
}

/** Percent-encodes what can't be sent in a request line */
std::string encodeUnsafe(const std::string& text) {
    static constexpr char HEX[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        // Line breaks and tabs inside a link are ignored, as browsers do
        if (c == '\r' || c == '\n' || c == '\t') continue;
        if (byte <= ' ' || byte >= 127 || c == '"' || c == '<' || c == '>') {
            out += '%';
            out += HEX[byte >> 4];
            out += HEX[byte & 15];
        } else {
            out += c;
        }
    }
    return out;
}

/** The length of "scheme:" at the start, or 0 */
size_t schemeLength(const std::string& url) {
    if (url.empty() || !std::isalpha(static_cast<unsigned char>(url[0]))) return 0;
    for (size_t i = 1; i < url.size(); i++) {
        const char c = url[i];
        if (c == ':') return i + 1;
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '+' && c != '-' && c != '.') return 0;
    }
    return 0;
}

/** Removes "." and ".." segments. The path starts with '/'. */
std::string normalizePath(const std::string& path) {
    std::vector<std::string> segments;
    size_t start = 1;
    bool trailingSlash = false;
    while (start <= path.size()) {
        size_t end = path.find('/', start);
        const bool last = end == std::string::npos;
        if (last) end = path.size();
        const std::string segment = path.substr(start, end - start);
        if (segment == "." || segment == "..") {
            if (segment == ".." && !segments.empty()) segments.pop_back();
            if (last) trailingSlash = true;
        } else {
            segments.push_back(segment);
        }
        if (last) break;
        start = end + 1;
    }
    std::string out;
    for (const auto& segment : segments) out += "/" + segment;
    if (trailingSlash || out.empty()) out += "/";
    return out;
}

/** Splits an absolute web URL into "scheme://authority" and the rest, which starts with '/' */
bool splitUrl(const std::string& url, std::string& origin, std::string& rest) {
    const size_t authority = url.find("://");
    if (authority == std::string::npos) return false;
    size_t end = url.find_first_of("/?#", authority + 3);
    if (end == std::string::npos) end = url.size();
    if (end == authority + 3) return false;
    origin = url.substr(0, end);
    rest = url.substr(end);
    if (rest.empty() || rest[0] != '/') rest.insert(0, "/");
    return true;
}

/** Lower-cases the scheme and host and normalizes the path */
std::string canonical(const std::string& url) {
    std::string origin;
    std::string rest;
    if (!splitUrl(url, origin, rest)) return "";
    const size_t suffix = rest.find_first_of("?#");
    const std::string path = rest.substr(0, suffix);
    const std::string tail = suffix == std::string::npos ? "" : rest.substr(suffix);
    const std::string out = lowered(origin) + normalizePath(path) + tail;
    return out.size() > MAX_URL_LENGTH ? "" : out;
}

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/** @param rest what follows "file://", an absolute path */
std::string canonicalFile(const std::string& rest) {
    // Only local files: no host
    if (rest.empty() || rest[0] != '/') return "";
    const size_t suffix = rest.find_first_of("?#");
    const std::string tail = suffix == std::string::npos ? "" : rest.substr(suffix);
    const std::string out = "file://" + normalizePath(rest.substr(0, suffix)) + tail;
    return out.size() > MAX_URL_LENGTH ? "" : out;
}

}

bool isFileUrl(const std::string& url) {
    return lowered(url.substr(0, 7)) == "file://";
}

std::string fileUrl(const std::string& path) {
    std::string escaped;
    for (const char c : path) {
        if (c == '%') escaped += "%25";
        else if (c == '#') escaped += "%23";
        else if (c == '?') escaped += "%3F";
        else escaped += c;
    }
    return canonicalFile(encodeUnsafe(escaped));
}

std::string filePath(const std::string& url) {
    if (!isFileUrl(url)) return "";
    const std::string encoded = url.substr(7, url.find_first_of("?#") == std::string::npos ? std::string::npos : url.find_first_of("?#") - 7);
    std::string path;
    for (size_t i = 0; i < encoded.size(); i++) {
        if (encoded[i] == '%' && i + 2 < encoded.size() && hexDigit(encoded[i + 1]) >= 0 && hexDigit(encoded[i + 2]) >= 0) {
            const char decoded = static_cast<char>(hexDigit(encoded[i + 1]) * 16 + hexDigit(encoded[i + 2]));
            // Would end the path early
            if (decoded == '\0') return "";
            path += decoded;
            i += 2;
        } else {
            path += encoded[i];
        }
    }
    // Decoded dots must not climb up
    if (path.find("/../") != std::string::npos) return "";
    return path;
}

bool isSameOrigin(const std::string& first, const std::string& second) {
    std::string firstOrigin;
    std::string secondOrigin;
    std::string rest;
    return isWebUrl(first) && isWebUrl(second) && splitUrl(first, firstOrigin, rest) && splitUrl(second, secondOrigin, rest) &&
        lowered(firstOrigin) == lowered(secondOrigin);
}

bool isWebUrl(const std::string& url) {
    const std::string start = lowered(url.substr(0, 8));
    return start.compare(0, 7, "http://") == 0 || start.compare(0, 8, "https://") == 0;
}

std::string withoutFragment(const std::string& url) {
    return url.substr(0, url.find('#'));
}

std::string fragmentOf(const std::string& url) {
    const size_t hash = url.find('#');
    return hash == std::string::npos ? "" : url.substr(hash + 1);
}

std::string resolveUrl(const std::string& base, const std::string& reference) {
    const std::string link = encodeUnsafe(trimmed(reference));
    if (link.empty() || link.size() > MAX_URL_LENGTH) return "";
    if (schemeLength(link) > 0) {
        if (isFileUrl(link)) return isFileUrl(base) ? canonicalFile(link.substr(7)) : "";
        return isWebUrl(link) ? canonical(link) : "";
    }
    if (isFileUrl(base)) {
        if (link.compare(0, 2, "//") == 0) return "";
        const std::string full = base.substr(7);
        const std::string path = full.substr(0, full.find_first_of("?#"));
        if (link[0] == '/') return canonicalFile(link);
        if (link[0] == '#') return canonicalFile(withoutFragment(full) + link);
        if (link[0] == '?') return canonicalFile(path + link);
        return canonicalFile(path.substr(0, path.rfind('/') + 1) + link);
    }
    std::string origin;
    std::string rest;
    if (!splitUrl(base, origin, rest)) return "";
    if (link.compare(0, 2, "//") == 0) {
        return canonical(origin.substr(0, origin.find("//")) + link);
    }
    if (link[0] == '/') return canonical(origin + link);
    if (link[0] == '#') return canonical(origin + withoutFragment(rest) + link);
    const std::string path = rest.substr(0, rest.find_first_of("?#"));
    if (link[0] == '?') return canonical(origin + path + link);
    return canonical(origin + path.substr(0, path.rfind('/') + 1) + link);
}

std::string urlFromInput(const std::string& input) {
    const std::string text = trimmed(input);
    if (text.empty()) return "";
    if (isWebUrl(text)) return canonical(encodeUnsafe(text));
    if (isFileUrl(text)) return canonicalFile(encodeUnsafe(text).substr(7));

    const std::string host = text.substr(0, text.find_first_of("/?#"));
    const bool address = text.find(' ') == std::string::npos &&
        (host.find('.') != std::string::npos || host.compare(0, 9, "localhost") == 0);
    if (address) return canonical("https://" + encodeUnsafe(text));

    std::string query;
    static constexpr char HEX[] = "0123456789ABCDEF";
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (std::isalnum(byte) && byte < 128) {
            query += c;
        } else if (c == ' ') {
            query += '+';
        } else {
            query += '%';
            query += HEX[byte >> 4];
            query += HEX[byte & 15];
        }
    }
    return "https://lite.duckduckgo.com/lite/?q=" + query;
}

}
