#pragma once

#include "Memory.h"

#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace web {

struct CacheEntry {
    std::string url;
    /** Where redirects ended */
    std::string finalUrl;
    std::string contentType;
    std::string etag;
    std::string lastModified;
    /** Seconds since 1970 */
    int64_t expiresAt = 0;
    uint32_t size = 0;
    /** The fragment that a redirect asked for, if it did */
    std::optional<std::string> fragment = std::nullopt;
};

struct CachePolicy {
    bool store = true;
    /** How long the response stays fresh, in seconds */
    int64_t lifetime = 0;
};

/**
 * @param cacheControl, expires, date, vary the response headers, "" when absent
 */
CachePolicy cachePolicy(const std::string& cacheControl, const std::string& expires, const std::string& date,
    const std::string& vary = "");

/** Parses an HTTP date such as "Sun, 06 Nov 1994 08:49:37 GMT" into seconds since 1970, or returns -1 */
int64_t parseHttpDate(const std::string& text);

/** False when the clock isn't set, or the entry expired */
bool isFresh(const CacheEntry& entry, int64_t now);

/**
 * Responses on storage: a file with the headers and a file with the body per URL, and an index that records the order
 * of use. The least recently used responses are removed to stay below the size limit.
 * Without a directory, nothing is cached.
 */
class HttpCache {
public:
    ~HttpCache();

    void open(const std::string& directory, size_t maxBytes);

    /** @return true when there is a response for the URL */
    bool lookup(const std::string& url, CacheEntry& entry, std::string& bodyPath);

    /** Starts to store the body of a response. Errors only mean that it won't be cached. */
    void beginStore(const std::string& url);
    void write(const void* data, size_t size);
    /** Keeps the response that was written. @a entry.url is the one given to beginStore(). */
    void commitStore(CacheEntry entry);
    void abortStore();

    /** Replaces the headers of a cached response, after the server said it didn't change */
    void refresh(const CacheEntry& entry);

    void remove(const std::string& url);
    void clear();

    size_t getTotalSize() const;

private:
    struct Item {
        String key;
        uint32_t size;
    };

    std::string directory;
    size_t maxBytes = 0;
    /** The least recently used first */
    Vector<Item> items;
    bool dirty = false;
    FILE* file = nullptr;
    std::string storeKey;
    size_t stored = 0;

    std::string path(const std::string& key, const char* extension) const;
    bool writeMeta(const std::string& key, const CacheEntry& entry);
    void touch(const std::string& key, uint32_t size);
    void erase(const std::string& key);
    void saveIndex();
    void removeUnlisted();
};

}
