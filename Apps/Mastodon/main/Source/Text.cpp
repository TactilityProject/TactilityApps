// SPDX-License-Identifier: GPL-3.0-or-later
#include "Text.h"

#include <AppLocalisation.h>
#include <cstdarg>
#include <cstdio>
#include <cctype>
#include <cstdint>

namespace mastodon {
namespace {

bool asciiAlnum(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

void appendCodepoint(std::string& out, uint32_t cp) {
    if (cp == 0 || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) cp = 0xfffd;
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xc0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xe0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    } else {
        out.push_back(static_cast<char>(0xf0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    }
}

bool entity(const std::string& name, std::string& out) {
    if (name == "amp") out += '&';
    else if (name == "lt") out += '<';
    else if (name == "gt") out += '>';
    else if (name == "quot") out += '"';
    else if (name == "apos" || name == "#39") out += '\'';
    else if (name == "nbsp") out += ' ';
    else if (name.size() > 1 && name[0] == '#') {
        size_t pos = 1;
        const bool hex = pos < name.size() && (name[pos] == 'x' || name[pos] == 'X');
        if (hex) ++pos;
        if (pos == name.size()) return false;
        uint32_t value = 0;
        for (; pos < name.size(); ++pos) {
            const char c = name[pos];
            unsigned digit;
            if (c >= '0' && c <= '9') digit = c - '0';
            else if (hex && c >= 'a' && c <= 'f') digit = c - 'a' + 10;
            else if (hex && c >= 'A' && c <= 'F') digit = c - 'A' + 10;
            else return false;
            const unsigned base = hex ? 16 : 10;
            if (digit >= base || value > (0x10ffffU - digit) / base) return false;
            value = value * base + digit;
        }
        appendCodepoint(out, value);
    } else return false;
    return true;
}

void newline(std::string& out) {
    if (!out.empty() && out.back() != '\n') out += '\n';
}

}

bool serverOrigin(const std::string& input, std::string& origin) {
    origin.clear();
    constexpr char scheme[] = "https://";
    if (input.compare(0, sizeof(scheme) - 1, scheme) != 0) return false;
    std::string authority = input.substr(sizeof(scheme) - 1);
    if (!authority.empty() && authority.back() == '/') authority.pop_back();
    if (authority.empty() || authority.size() > 253) return false;

    const size_t colon = authority.find(':');
    const std::string host = authority.substr(0, colon);
    if (host.empty() || host.front() == '.' || host.back() == '.') return false;
    size_t labelLength = 0;
    for (size_t i = 0; i < host.size(); ++i) {
        const unsigned char c = host[i];
        if (c == '.') {
            if (labelLength == 0 || host[i - 1] == '-') return false;
            labelLength = 0;
        } else {
            if ((!asciiAlnum(c) && c != '-') || (labelLength == 0 && c == '-')) return false;
            if (++labelLength > 63) return false;
        }
    }
    if (host.back() == '-') return false;
    if (colon != std::string::npos) {
        const std::string port = authority.substr(colon + 1);
        if (port.empty() || port.size() > 5) return false;
        unsigned value = 0;
        for (const unsigned char c : port) {
            if (c < '0' || c > '9') return false;
            value = value * 10 + c - '0';
        }
        if (value == 0 || value > 65535) return false;
    }
    origin = std::string(scheme) + authority;
    return true;
}

std::string host(const std::string& origin) {
    const auto start = origin.find("://");
    return start == std::string::npos ? origin : origin.substr(start + 3);
}

std::string formEncode(const std::string& input) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (const unsigned char c : input) {
        if (asciiAlnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += static_cast<char>(c);
        else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

bool queryParam(const std::string& query, const char* name, std::string& out) {
    const std::string key = name;
    bool found = false;
    std::string value;
    size_t start = 0;
    while (start <= query.size()) {
        size_t end = query.find('&', start);
        if (end == std::string::npos) end = query.size();
        const std::string pair = query.substr(start, end - start);
        const size_t equals = pair.find('=');
        if (pair.substr(0, equals) == key) {
            if (found) return false;
            found = true;
            const std::string encoded = equals == std::string::npos ? std::string() : pair.substr(equals + 1);
            for (size_t i = 0; i < encoded.size(); ++i) {
                const char c = encoded[i];
                if (c == '+') {
                    value += ' ';
                } else if (c == '%') {
                    auto digit = [](char h) -> int {
                        if (h >= '0' && h <= '9') return h - '0';
                        if (h >= 'a' && h <= 'f') return h - 'a' + 10;
                        if (h >= 'A' && h <= 'F') return h - 'A' + 10;
                        return -1;
                    };
                    if (i + 2 >= encoded.size()) return false;
                    const int high = digit(encoded[i + 1]);
                    const int low = digit(encoded[i + 2]);
                    if (high < 0 || low < 0 || (high == 0 && low == 0)) return false;
                    value += static_cast<char>(high * 16 + low);
                    i += 2;
                } else {
                    value += c;
                }
            }
        }
        start = end + 1;
    }
    if (!found) return false;
    out = std::move(value);
    return true;
}

RedirectOutcome parseRedirect(const std::string& query, const std::string& expectedState, std::string& value) {
    std::string state;
    if (expectedState.empty() || !queryParam(query, "state", state) || state != expectedState) {
        return RedirectOutcome::WrongState;
    }
    std::string code;
    if (queryParam(query, "code", code) && !code.empty()) {
        value = std::move(code);
        return RedirectOutcome::Code;
    }
    std::string error, description;
    if (queryParam(query, "error", error) && !error.empty()) {
        queryParam(query, "error_description", description);
        // Shown in a label on the device: short, and on one line
        value = (description.empty() ? error : description).substr(0, 160);
        for (char& c : value) {
            if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        }
        return RedirectOutcome::Error;
    }
    return RedirectOutcome::Incomplete;
}

std::string format(const char* text, ...) {
    va_list arguments;
    va_start(arguments, text);
    va_list again;
    va_copy(again, arguments);
    const int length = vsnprintf(nullptr, 0, text, arguments);
    va_end(arguments);
    std::string out(length > 0 ? static_cast<size_t>(length) : 0, '\0');
    if (!out.empty()) vsnprintf(out.data(), out.size() + 1, text, again);
    va_end(again);
    return out;
}

std::string httpStatusMessage(int status, const std::string& serverMessage) {
    std::string message;
    if (status == 401) message = tr("Not authorized: sign in again");
    else if (status == 403) message = tr("Not allowed by the server");
    else if (status == 404) message = tr("Not found on this server");
    else if (status == 410) message = tr("No longer available");
    else if (status == 422) message = tr("The server rejected the request");
    else if (status == 429) message = tr("Rate limited: try again later");
    else if (status >= 500) message = tr("Server error");
    else message = tr("Unexpected server response");
    message += " (HTTP " + std::to_string(status) + ")";
    if (!serverMessage.empty()) {
        // Shown in a label: keep it short and on one line
        std::string detail = serverMessage.substr(0, 160);
        for (char& c : detail) {
            if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        }
        message += ": " + detail;
    }
    return message;
}

std::string htmlToText(const std::string& html) {
    std::string out;
    for (size_t i = 0; i < html.size();) {
        if (html[i] == '<') {
            size_t end = i + 1;
            char quote = 0;
            for (; end < html.size(); ++end) {
                const char c = html[end];
                if (quote != 0 && c == quote) quote = 0;
                else if (quote == 0 && (c == '"' || c == '\'')) quote = c;
                else if (quote == 0 && c == '>') break;
            }
            if (end == html.size()) {
                out += html.substr(i);
                break;
            }
            size_t start = i + 1;
            if (start < end && html[start] == '/') ++start;
            size_t finish = start;
            while (finish < end && std::isalpha(static_cast<unsigned char>(html[finish]))) ++finish;
            std::string tag = html.substr(start, finish - start);
            for (char& c : tag) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (tag == "br" || tag == "p" || tag == "div" || tag == "li") newline(out);
            i = end + 1;
        } else if (html[i] == '&') {
            const size_t end = html.find(';', i + 1);
            if (end != std::string::npos && end - i <= 16 && entity(html.substr(i + 1, end - i - 1), out)) {
                i = end + 1;
            } else {
                out += html[i++];
            }
        } else {
            out += html[i++];
        }
    }
    while (!out.empty() && out.back() == '\n') out.pop_back();
    return out;
}

}
