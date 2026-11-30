#include "HttpCache.h"
#include "ReplaceFile.h"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <vector>
#include <sys/stat.h>

namespace web {

namespace {

// Before 2024 the clock was never set
constexpr int64_t CLOCK_SET_AFTER = 1704067200;
constexpr int64_t DEFAULT_LIFETIME = 300;
constexpr int64_t MAX_LIFETIME = 30 * 86400;
// A single response may use this part of the cache
constexpr size_t MAX_ENTRY_DIVISOR = 4;
constexpr size_t MAX_ITEMS = 500;

std::string keyOf(const std::string& url) {
    uint64_t hash = 0xCBF29CE484222325ULL;
    for (const char c : url) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 0x100000001B3ULL;
    }
    char text[17];
    static constexpr char HEX[] = "0123456789abcdef";
    for (int i = 0; i < 16; i++) text[i] = HEX[(hash >> (60 - 4 * i)) & 15];
    text[16] = '\0';
    return text;
}

bool readLine(FILE* file, std::string& line) {
    line.clear();
    int c;
    while ((c = fgetc(file)) != EOF && c != '\n') {
        if (line.size() < 4096) line += static_cast<char>(c);
    }
    return c != EOF || !line.empty();
}

int64_t toNumber(const std::string& text) {
    int64_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9' || value > 100000000000LL) break;
        value = value * 10 + (c - '0');
    }
    return value;
}

}

int64_t parseHttpDate(const std::string& text) {
    // "Sun, 06 Nov 1994 08:49:37 GMT"
    const size_t comma = text.find(", ");
    if (comma == std::string::npos || text.size() < comma + 22) return -1;
    const char* date = text.c_str() + comma + 2;
    static constexpr char MONTHS[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    int month = -1;
    for (int i = 0; i < 12; i++) {
        if (memcmp(date + 3, MONTHS + 3 * i, 3) == 0) month = i + 1;
    }
    if (month < 0) return -1;
    const int day = atoi(date);
    int year = atoi(date + 7);
    const int hour = atoi(date + 12);
    const int minute = atoi(date + 15);
    const int second = atoi(date + 18);
    if (day < 1 || day > 31 || year < 1970 || year > 9999) return -1;
    // Days since 1970, with years starting in March
    year -= month <= 2 ? 1 : 0;
    const int era = year / 400;
    const int yearOfEra = year - era * 400;
    const int dayOfYear = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const int dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    const int64_t days = static_cast<int64_t>(era) * 146097 + dayOfEra - 719468;
    return days * 86400 + hour * 3600 + minute * 60 + second;
}

namespace {

/** The comma separated parts of a header, in lower case and without spaces */
std::vector<std::string> directives(const std::string& header) {
    std::vector<std::string> parts(1);
    for (const char c : header) {
        if (c == ',') parts.emplace_back();
        else if (c != ' ' && c != '\t') parts.back() += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return parts;
}

}

CachePolicy cachePolicy(const std::string& cacheControl, const std::string& expires, const std::string& date, const std::string& vary) {
    CachePolicy policy;
    // Pictures and pages are asked for with different "Accept" headers, and only the address tells responses apart
    for (const auto& name : directives(vary)) {
        if (name == "accept" || name == "*") {
            policy.store = false;
            return policy;
        }
    }

    bool noCache = false;
    bool hasMaxAge = false;
    int64_t maxAge = 0;
    for (const auto& directive : directives(cacheControl)) {
        const size_t equals = directive.find('=');
        const std::string name = directive.substr(0, equals);
        if (name == "no-store") {
            policy.store = false;
            return policy;
        }
        if (name == "no-cache") noCache = true;
        if (name != "max-age" || equals == std::string::npos) continue;
        std::string value = directive.substr(equals + 1);
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
        // Anything but a number means stale
        hasMaxAge = true;
        maxAge = !value.empty() && value.find_first_not_of("0123456789") == std::string::npos ? toNumber(value) : 0;
    }
    if (noCache) return policy;

    if (hasMaxAge) {
        policy.lifetime = maxAge;
    } else if (!expires.empty()) {
        const int64_t end = parseHttpDate(expires);
        const int64_t now = parseHttpDate(date);
        policy.lifetime = (end >= 0 && now >= 0 && end > now) ? end - now : 0;
    } else {
        policy.lifetime = DEFAULT_LIFETIME;
    }
    if (policy.lifetime > MAX_LIFETIME) policy.lifetime = MAX_LIFETIME;
    return policy;
}

bool isFresh(const CacheEntry& entry, int64_t now) {
    return now > CLOCK_SET_AFTER && now < entry.expiresAt;
}

HttpCache::~HttpCache() {
    abortStore();
    if (dirty) saveIndex();
}

std::string HttpCache::path(const std::string& key, const char* extension) const {
    return directory + "/" + key + extension;
}

void HttpCache::open(const std::string& newDirectory, size_t newMaxBytes) {
    abortStore();
    items.clear();
    dirty = false;
    maxBytes = newMaxBytes;
    directory = newDirectory;
    if (directory.empty()) return;
    mkdir(directory.c_str(), 0777);

    recoverFile(path("index", ""));
    FILE* index = fopen(path("index", "").c_str(), "r");
    if (index == nullptr) {
        removeUnlisted();
        return;
    }
    std::string line;
    while (items.size() < MAX_ITEMS && readLine(index, line)) {
        if (line.size() > 17 && line[16] == ' ') {
            items.push_back({ toString(line.substr(0, 16)), static_cast<uint32_t>(toNumber(line.substr(17))) });
        }
    }
    fclose(index);
    removeUnlisted();
}

/** Removes responses that the index lacks, e.g. after the app stopped halfway through storing one */
void HttpCache::removeUnlisted() {
    DIR* folder = opendir(directory.c_str());
    if (folder == nullptr) return;
    std::vector<std::string> unlisted;
    while (const dirent* file = readdir(folder)) {
        const std::string name = file->d_name;
        const size_t dot = name.find('.');
        if (dot != 16) continue;
        const std::string extension = name.substr(dot);
        if (extension != ".body" && extension != ".meta" && extension != ".tmp") continue;
        bool listed = false;
        for (const auto& item : items) listed = listed || item.key == name.substr(0, dot).c_str();
        if (!listed || extension == ".tmp") unlisted.push_back(name);
    }
    closedir(folder);
    for (const auto& name : unlisted) ::remove((directory + "/" + name).c_str());
}

void HttpCache::saveIndex() {
    if (directory.empty()) return;
    const std::string temporary = path("index", ".tmp");
    FILE* index = fopen(temporary.c_str(), "w");
    if (index == nullptr) return;
    for (const auto& item : items) {
        fprintf(index, "%s %u\n", item.key.c_str(), static_cast<unsigned>(item.size));
    }
    const bool written = ferror(index) == 0;
    if (fclose(index) != 0 || !written || !replaceFile(temporary, path("index", ""))) {
        ::remove(temporary.c_str());
        return;
    }
    dirty = false;
}

size_t HttpCache::getTotalSize() const {
    size_t total = 0;
    for (const auto& item : items) total += item.size;
    return total;
}

void HttpCache::touch(const std::string& key, uint32_t size) {
    for (size_t i = 0; i < items.size(); i++) {
        if (items[i].key == key.c_str()) {
            items.erase(items.begin() + i);
            break;
        }
    }
    items.push_back({ toString(key), size });
    dirty = true;
}

void HttpCache::erase(const std::string& key) {
    ::remove(path(key, ".meta").c_str());
    ::remove(path(key, ".body").c_str());
    for (size_t i = 0; i < items.size(); i++) {
        if (items[i].key == key.c_str()) {
            items.erase(items.begin() + i);
            dirty = true;
            break;
        }
    }
}

bool HttpCache::lookup(const std::string& url, CacheEntry& entry, std::string& bodyPath) {
    if (directory.empty()) return false;
    const std::string key = keyOf(url);
    FILE* meta = fopen(path(key, ".meta").c_str(), "r");
    if (meta == nullptr) return false;
    entry = CacheEntry();
    std::string line;
    while (readLine(meta, line)) {
        const size_t separator = line.find(": ");
        if (separator == std::string::npos) continue;
        const std::string name = line.substr(0, separator);
        const std::string value = line.substr(separator + 2);
        if (name == "url") entry.url = value;
        else if (name == "final") entry.finalUrl = value;
        else if (name == "type") entry.contentType = value;
        else if (name == "etag") entry.etag = value;
        else if (name == "modified") entry.lastModified = value;
        else if (name == "expires") entry.expiresAt = toNumber(value);
        else if (name == "fragment") entry.fragment = value;
        else if (name == "size") entry.size = static_cast<uint32_t>(toNumber(value));
    }
    fclose(meta);

    bodyPath = path(key, ".body");
    struct stat info {};
    // The URL is compared because two may share a hash
    if (entry.url != url || stat(bodyPath.c_str(), &info) != 0 || static_cast<uint32_t>(info.st_size) != entry.size) {
        return false;
    }
    touch(key, entry.size);
    return true;
}

bool HttpCache::writeMeta(const std::string& key, const CacheEntry& entry) {
    FILE* meta = fopen(path(key, ".meta").c_str(), "w");
    if (meta == nullptr) return false;
    const bool written = fprintf(meta, "url: %s\nfinal: %s\ntype: %s\netag: %s\nmodified: %s\nexpires: %lld\nsize: %u\n",
        entry.url.c_str(), entry.finalUrl.c_str(), entry.contentType.c_str(), entry.etag.c_str(), entry.lastModified.c_str(),
        static_cast<long long>(entry.expiresAt), static_cast<unsigned>(entry.size)) > 0 &&
        (!entry.fragment || fprintf(meta, "fragment: %s\n", entry.fragment->c_str()) > 0);
    return fclose(meta) == 0 && written;
}

void HttpCache::beginStore(const std::string& url) {
    abortStore();
    if (directory.empty()) return;
    storeKey = keyOf(url);
    stored = 0;
    file = fopen(path(storeKey, ".tmp").c_str(), "wb");
}

void HttpCache::write(const void* data, size_t size) {
    if (file == nullptr) return;
    stored += size;
    // Too large, or the storage is full
    if (stored > maxBytes / MAX_ENTRY_DIVISOR || fwrite(data, 1, size, file) != size) {
        abortStore();
    }
}

void HttpCache::abortStore() {
    if (file == nullptr) return;
    fclose(file);
    file = nullptr;
    ::remove(path(storeKey, ".tmp").c_str());
}

void HttpCache::commitStore(CacheEntry entry) {
    if (file == nullptr) return;
    const bool closed = fclose(file) == 0;
    file = nullptr;
    const std::string temporary = path(storeKey, ".tmp");
    if (!closed) {
        ::remove(temporary.c_str());
        return;
    }
    // FAT can't rename onto an existing file
    erase(storeKey);
    entry.size = static_cast<uint32_t>(stored);
    if (rename(temporary.c_str(), path(storeKey, ".body").c_str()) != 0 || !writeMeta(storeKey, entry)) {
        ::remove(temporary.c_str());
        erase(storeKey);
        return;
    }
    touch(storeKey, entry.size);
    while (items.size() > 1 && (getTotalSize() > maxBytes || items.size() > MAX_ITEMS)) {
        erase(toStd(items.front().key));
    }
    saveIndex();
}

void HttpCache::refresh(const CacheEntry& entry) {
    if (directory.empty()) return;
    const std::string key = keyOf(entry.url);
    writeMeta(key, entry);
    touch(key, entry.size);
    saveIndex();
}

void HttpCache::remove(const std::string& url) {
    if (directory.empty()) return;
    erase(keyOf(url));
    saveIndex();
}

void HttpCache::clear() {
    abortStore();
    while (!items.empty()) erase(toStd(items.back().key));
    if (!directory.empty()) removeUnlisted();
    saveIndex();
}

}
