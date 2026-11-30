#include "Store.h"

#include <cstdio>
#include <cstdlib>
#include <sys/stat.h>

namespace rss {

namespace {

std::string escaped(const std::string& text) {
    std::string out;
    for (const char c : text) {
        if (c == '\\') out += "\\\\";
        else if (c == '\t') out += "\\t";
        else if (c == '\n') out += "\\n";
        else if (c != '\r') out += c;
    }
    return out;
}

/** @return false at the end of the file */
bool readRecord(FILE* file, std::vector<std::string>& fields) {
    fields.assign(1, "");
    bool any = false;
    int c;
    while ((c = fgetc(file)) != EOF) {
        any = true;
        if (c == '\n') return true;
        if (c == '\t') {
            fields.emplace_back();
        } else if (c == '\\') {
            const int next = fgetc(file);
            if (next == EOF) break;
            fields.back() += next == 't' ? '\t' : next == 'n' ? '\n' : static_cast<char>(next);
        } else {
            fields.back() += static_cast<char>(c);
        }
    }
    return any;
}

/** Where the old file is while its replacement is put in place */
constexpr const char* OLD_SUFFIX = ".old";

/** Opens for reading, after restoring the old file when a replacement was interrupted */
FILE* openStored(const std::string& path) {
    struct stat info {};
    if (stat(path.c_str(), &info) != 0) rename((path + OLD_SUFFIX).c_str(), path.c_str());
    return fopen(path.c_str(), "rb");
}

/** Writes through a temporary file, so that a failure keeps the old one */
template <typename Write>
bool replaceFile(const std::string& path, Write write) {
    const auto temporary = path + ".part";
    FILE* file = fopen(temporary.c_str(), "wb");
    if (file == nullptr) return false;
    write(file);
    const bool ok = ferror(file) == 0;
    if (fclose(file) != 0 || !ok) {
        ::remove(temporary.c_str());
        return false;
    }
    // FAT can't rename onto an existing file, so the old one moves aside until the new one is in place
    const auto old = path + OLD_SUFFIX;
    struct stat info {};
    const bool existed = stat(path.c_str(), &info) == 0;
    if (existed) {
        ::remove(old.c_str());
        if (rename(path.c_str(), old.c_str()) != 0) return false;
    }
    if (rename(temporary.c_str(), path.c_str()) != 0) {
        if (existed) rename(old.c_str(), path.c_str());
        return false;
    }
    if (existed) ::remove(old.c_str());
    return true;
}

}

std::string Store::itemsPath(uint32_t id) const {
    return directory + "/items" + std::to_string(id) + ".tsv";
}

void Store::load(const std::string& path) {
    directory = path;
    sources.clear();
    // Without a directory nothing is stored: the paths would otherwise be in the root of the file system
    if (directory.empty()) return;
    std::vector<std::string> fields;
    FILE* file = openStored(directory + "/feeds.tsv");
    if (file == nullptr) return;
    while (sources.size() < MAX_FEEDS && readRecord(file, fields)) {
        if (fields.size() < 4) continue;
        Source source;
        source.id = strtoul(fields[0].c_str(), nullptr, 10);
        source.enabled = fields[1] == "1";
        source.name = fields[2];
        source.url = fields[3];
        sources.push_back(source);
    }
    fclose(file);

    for (auto& source : sources) {
        file = openStored(itemsPath(source.id));
        if (file == nullptr) continue;
        while (source.items.size() < MAX_ITEMS && readRecord(file, fields)) {
            if (fields.size() < 7) continue;
            Item item;
            item.read = fields[0] == "1";
            long long date = 0;
            sscanf(fields[1].c_str(), "%lld", &date);
            item.date = date;
            item.key = fields[2];
            item.title = fields[3];
            item.author = fields[4];
            item.link = fields[5];
            item.body = fields[6];
            source.items.push_back(item);
        }
        fclose(file);
    }
}

bool Store::saveSources() const {
    if (directory.empty()) return false;
    return replaceFile(directory + "/feeds.tsv", [this](FILE* file) {
        for (const auto& source : sources) {
            fprintf(file, "%u\t%d\t%s\t%s\n", static_cast<unsigned>(source.id), source.enabled ? 1 : 0,
                escaped(source.name).c_str(), escaped(source.url).c_str());
        }
    });
}

bool Store::saveItems(const Source& source) const {
    if (directory.empty()) return false;
    return replaceFile(itemsPath(source.id), [&source](FILE* file) {
        for (const auto& item : source.items) {
            fprintf(file, "%d\t%lld\t%s\t%s\t%s\t%s\t%s\n", item.read ? 1 : 0, static_cast<long long>(item.date),
                escaped(item.key).c_str(), escaped(item.title).c_str(), escaped(item.author).c_str(),
                escaped(item.link).c_str(), escaped(item.body).c_str());
        }
    });
}

Source* Store::find(uint32_t id) {
    for (auto& source : sources) {
        if (source.id == id) return &source;
    }
    return nullptr;
}

Source& Store::add(const std::string& name, const std::string& url) {
    Source source;
    source.id = 1;
    for (const auto& other : sources) {
        if (other.id >= source.id) source.id = other.id + 1;
    }
    source.name = name;
    source.url = url;
    sources.push_back(source);
    return sources.back();
}

void Store::remove(uint32_t id) {
    for (size_t i = 0; i < sources.size(); i++) {
        if (sources[i].id == id) {
            if (!directory.empty()) {
                ::remove(itemsPath(id).c_str());
                // A leftover copy would otherwise come back for a new feed with this id
                ::remove((itemsPath(id) + OLD_SUFFIX).c_str());
            }
            sources.erase(sources.begin() + i);
            return;
        }
    }
}

void Store::update(Source& source, std::vector<Item> items) {
    for (auto& item : items) {
        for (const auto& old : source.items) {
            if (old.key == item.key) {
                item.read = old.read;
                break;
            }
        }
    }
    source.items = std::move(items);
}

}
