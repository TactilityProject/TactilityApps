#include "Bookmarks.h"

#include <cstdio>

namespace web {

namespace {

constexpr size_t MAX_BOOKMARKS = 200;
constexpr size_t MAX_NAME_LENGTH = 120;

/** Tabs and line breaks separate fields and bookmarks */
std::string oneLine(const std::string& text) {
    std::string out = text.substr(0, MAX_NAME_LENGTH);
    // Doesn't cut a UTF-8 character in half
    if (text.size() > out.size()) {
        while (!out.empty() && (static_cast<unsigned char>(text[out.size()]) & 0xC0) == 0x80) out.pop_back();
    }
    for (auto& c : out) {
        if (static_cast<unsigned char>(c) < ' ') c = ' ';
    }
    return out;
}

}

void Bookmarks::load(const std::string& newPath) {
    path = newPath;
    items.clear();
    FILE* file = path.empty() ? nullptr : fopen(path.c_str(), "r");
    // A save that was interrupted after removing the old file
    if (file == nullptr && !path.empty()) file = fopen((path + ".tmp").c_str(), "r");
    if (file == nullptr) return;

    std::string line;
    int c = 0;
    while (c != EOF && items.size() < MAX_BOOKMARKS) {
        c = fgetc(file);
        if (c != '\n' && c != EOF) {
            if (line.size() < 4096) line += static_cast<char>(c);
            continue;
        }
        const size_t tab = line.find('\t');
        if (tab != std::string::npos && tab > 0) {
            const size_t end = line.find('\t', tab + 1);
            items.push_back({ line.substr(0, tab), line.substr(tab + 1, end == std::string::npos ? end : end - tab - 1) });
        }
        line.clear();
    }
    fclose(file);
}

bool Bookmarks::save() const {
    if (path.empty()) return false;
    const std::string temporary = path + ".tmp";
    FILE* file = fopen(temporary.c_str(), "w");
    if (file == nullptr) return false;
    bool written = true;
    for (const auto& item : items) {
        written = written && fprintf(file, "%s\t%s\n", item.url.c_str(), item.name.c_str()) > 0;
    }
    if (fclose(file) != 0 || !written) {
        ::remove(temporary.c_str());
        return false;
    }
    // FAT can't rename onto an existing file
    ::remove(path.c_str());
    return ::rename(temporary.c_str(), path.c_str()) == 0;
}

bool Bookmarks::add(const std::string& url, const std::string& name) {
    if (url.empty() || url.find_first_of("\t\r\n") != std::string::npos) return false;
    const std::string label = oneLine(name.empty() ? url : name);
    for (auto& item : items) {
        if (item.url == url) {
            item.name = label;
            return save();
        }
    }
    if (items.size() >= MAX_BOOKMARKS) return false;
    items.push_back({ url, label });
    return save();
}

bool Bookmarks::rename(size_t index, const std::string& name) {
    if (index >= items.size() || name.empty()) return false;
    items[index].name = oneLine(name);
    return save();
}

bool Bookmarks::remove(size_t index) {
    if (index >= items.size()) return false;
    items.erase(items.begin() + static_cast<std::ptrdiff_t>(index));
    return save();
}

}
