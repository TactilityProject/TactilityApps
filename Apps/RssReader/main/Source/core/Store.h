#pragma once

#include "Feed.h"

#include <string>
#include <vector>

namespace rss {

constexpr size_t MAX_FEEDS = 16;

struct Source {
    uint32_t id = 0;
    std::string name;
    std::string url;
    bool enabled = true;
    std::vector<Item> items;
};

/** The feed sources and their cached items, as tab separated files in one directory. Not thread safe. */
class Store {
public:
    std::vector<Source> sources;

    /** @param[in] path an existing directory */
    void load(const std::string& path);
    bool saveSources() const;
    bool saveItems(const Source& source) const;

    Source* find(uint32_t id);
    Source& add(const std::string& name, const std::string& url);
    void remove(uint32_t id);
    /** Replaces the items, and keeps what was read */
    static void update(Source& source, std::vector<Item> items);

private:
    std::string directory;

    std::string itemsPath(uint32_t id) const;
};

}
