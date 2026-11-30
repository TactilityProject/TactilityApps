#include "Downloads.h"
#include "ReplaceFile.h"
#include "Url.h"

#include <cctype>
#include <cstdio>
#include <sys/stat.h>

namespace web {

namespace {

constexpr size_t MAX_NAME_LENGTH = 80;

std::string lowered(std::string text) {
    for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

std::string decodePercent(const std::string& text) {
    auto digit = [](char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::string out;
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] == '%' && i + 2 < text.size() && digit(text[i + 1]) >= 0 && digit(text[i + 2]) >= 0) {
            out += static_cast<char>(digit(text[i + 1]) * 16 + digit(text[i + 2]));
            i += 2;
        } else {
            out += text[i];
        }
    }
    return out;
}

/** The value of a header parameter such as filename="a.txt" */
std::string parameter(const std::string& header, const char* name) {
    const std::string lower = lowered(header);
    const std::string key = std::string(name) + "=";
    size_t at = lower.find(key);
    while (at != std::string::npos && at > 0 && lower[at - 1] != ' ' && lower[at - 1] != ';') at = lower.find(key, at + 1);
    if (at == std::string::npos) return "";
    size_t start = at + key.size();
    if (start < header.size() && header[start] == '"') {
        const size_t end = header.find('"', start + 1);
        return header.substr(start + 1, end == std::string::npos ? std::string::npos : end - start - 1);
    }
    return header.substr(start, header.find(';', start) == std::string::npos ? std::string::npos : header.find(';', start) - start);
}

std::string safeName(const std::string& text) {
    // Only the last part: a server can't pick the folder
    const size_t slash = text.find_last_of("/\\");
    std::string name;
    for (const char c : slash == std::string::npos ? text : text.substr(slash + 1)) {
        const auto byte = static_cast<unsigned char>(c);
        const bool forbidden = byte < ' ' || byte == 127 || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|';
        name += forbidden ? '_' : c;
    }
    while (!name.empty() && (name.front() == '.' || name.front() == ' ')) name.erase(0, 1);
    while (!name.empty() && (name.back() == '.' || name.back() == ' ')) name.pop_back();
    if (name.size() > MAX_NAME_LENGTH) {
        // Keeps the extension, and whole UTF-8 characters
        const size_t dot = name.rfind('.');
        const std::string extension = dot != std::string::npos && name.size() - dot <= 10 ? name.substr(dot) : "";
        size_t length = MAX_NAME_LENGTH - extension.size();
        while (length > 0 && (static_cast<unsigned char>(name[length]) & 0xC0) == 0x80) length--;
        name = name.substr(0, length) + extension;
    }
    // Cutting can leave a dot at the end, which FAT drops
    while (!name.empty() && (name.back() == '.' || name.back() == ' ')) name.pop_back();
    return name;
}

bool exists(const std::string& path) {
    struct stat info {};
    return stat(path.c_str(), &info) == 0;
}

}

bool isAttachment(const std::string& contentDisposition) {
    return lowered(contentDisposition.substr(0, 10)) == "attachment";
}

std::string downloadName(const std::string& url, const std::string& contentDisposition, const std::string& contentType) {
    std::string name;
    // filename*=UTF-8''name.ext
    const std::string extended = parameter(contentDisposition, "filename*");
    const size_t quotes = extended.find("''");
    if (quotes != std::string::npos) name = safeName(decodePercent(extended.substr(quotes + 2)));
    if (name.empty()) name = safeName(parameter(contentDisposition, "filename"));
    if (name.empty()) {
        const std::string clean = url.substr(0, url.find_first_of("?#"));
        const size_t host = clean.find("://");
        const size_t slash = clean.rfind('/');
        if (host != std::string::npos && slash > host + 2) name = safeName(decodePercent(clean.substr(slash + 1)));
    }
    if (name.empty()) name = "download";

    if (name.find('.') == std::string::npos) {
        const std::string type = lowered(contentType.substr(0, contentType.find(';')));
        if (type == "image/png") name += ".png";
        else if (type == "image/jpeg") name += ".jpg";
        else if (type == "image/gif") name += ".gif";
        else if (type == "image/webp") name += ".webp";
        else if (type == "image/svg+xml") name += ".svg";
        else if (type == "application/pdf") name += ".pdf";
        else if (type == "application/zip") name += ".zip";
        else if (type == "text/plain") name += ".txt";
        else if (type == "text/html") name += ".html";
    }
    return name;
}

std::string freePath(const std::string& path, const std::function<bool(const std::string&)>& taken) {
    auto used = [&taken](const std::string& candidate) { return exists(candidate) || (taken && taken(candidate)); };
    if (!used(path)) return path;
    const size_t slash = path.rfind('/');
    size_t dot = path.rfind('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash + 2)) dot = path.size();
    for (int i = 1; i < 1000; i++) {
        const std::string candidate = path.substr(0, dot) + "-" + std::to_string(i) + path.substr(dot);
        if (!used(candidate)) return candidate;
    }
    return path;
}

void Downloads::load(const std::string& file) {
    path = file;
    items.clear();
    if (!path.empty()) recoverFile(path);
    FILE* stream = path.empty() ? nullptr : fopen(path.c_str(), "r");
    if (stream == nullptr) return;
    std::string line;
    int c = 0;
    while (c != EOF) {
        c = fgetc(stream);
        if (c != '\n' && c != EOF) {
            if (line.size() < 4096) line += static_cast<char>(c);
            continue;
        }
        // "state \t bytes \t path \t url"
        const size_t first = line.find('\t');
        const size_t second = first == std::string::npos ? first : line.find('\t', first + 1);
        const size_t third = second == std::string::npos ? second : line.find('\t', second + 1);
        if (third != std::string::npos && first == 1 && line[0] >= '0' && line[0] <= '4') {
            Download item;
            item.id = nextId++;
            item.state = static_cast<DownloadState>(line[0] - '0');
            if (!item.isFinished()) item.state = DownloadState::Cancelled;
            for (size_t i = first + 1; i < second && line[i] >= '0' && line[i] <= '9'; i++) {
                item.bytes = item.bytes * 10 + (line[i] - '0');
            }
            item.path = line.substr(second + 1, third - second - 1);
            item.url = line.substr(third + 1);
            items.push_back(item);
        }
        line.clear();
    }
    fclose(stream);
    trim();
}

void Downloads::save() const {
    if (path.empty()) return;
    const std::string temporary = path + ".tmp";
    FILE* stream = fopen(temporary.c_str(), "w");
    if (stream == nullptr) return;
    for (const auto& item : items) {
        fprintf(stream, "%d\t%u\t%s\t%s\n", static_cast<int>(item.state), static_cast<unsigned>(item.bytes), item.path.c_str(), item.url.c_str());
    }
    const bool written = ferror(stream) == 0;
    if (fclose(stream) != 0 || !written || !replaceFile(temporary, path)) ::remove(temporary.c_str());
}

/** Drops the oldest finished downloads above the limit */
void Downloads::trim() {
    size_t finished = 0;
    for (const auto& item : items) finished += item.isFinished() ? 1 : 0;
    for (size_t i = 0; i < items.size() && finished > MAX_HISTORY;) {
        if (items[i].isFinished()) {
            items.erase(items.begin() + i);
            finished--;
        } else {
            i++;
        }
    }
}

const Download* Downloads::find(uint32_t id) const {
    for (const auto& item : items) {
        if (item.id == id) return &item;
    }
    return nullptr;
}

const Download* Downloads::nextWaiting() const {
    for (const auto& item : items) {
        if (item.state == DownloadState::Waiting) return &item;
    }
    return nullptr;
}

const Download* Downloads::getActive() const {
    for (const auto& item : items) {
        if (item.state == DownloadState::Active) return &item;
    }
    return nullptr;
}

bool Downloads::isPending(const std::string& target) const {
    for (const auto& item : items) {
        if (!item.isFinished() && item.path == target) return true;
    }
    return false;
}

std::string Downloads::freeTarget(const std::string& target) const {
    return freePath(target, [this](const std::string& candidate) { return isPending(candidate); });
}

uint32_t Downloads::add(const std::string& url, const std::string& target) {
    Download item;
    item.id = nextId++;
    item.url = url;
    item.path = target;
    items.push_back(item);
    save();
    return item.id;
}

void Downloads::setState(uint32_t id, DownloadState state, uint32_t bytes) {
    for (size_t i = 0; i < items.size(); i++) {
        if (items[i].id != id) continue;
        Download item = items[i];
        item.state = state;
        item.bytes = bytes;
        // The history is in the order of finishing
        items.erase(items.begin() + i);
        if (state == DownloadState::Done) {
            // The file is now this download's: an older entry must not be able to delete it
            for (size_t other = items.size(); other > 0; other--) {
                const Download& old = items[other - 1];
                if (old.state != DownloadState::Done || old.path != item.path) continue;
                items.erase(items.begin() + (other - 1));
                if (other - 1 < i) i--;
            }
        }
        if (item.isFinished()) items.push_back(item);
        else items.insert(items.begin() + i, item);
        trim();
        save();
        return;
    }
}

void Downloads::remove(uint32_t id) {
    for (size_t i = 0; i < items.size(); i++) {
        if (items[i].id == id) {
            items.erase(items.begin() + i);
            save();
            return;
        }
    }
}

void Downloads::clearFinished() {
    for (size_t i = 0; i < items.size();) {
        if (items[i].isFinished()) items.erase(items.begin() + i);
        else i++;
    }
    save();
}

}
