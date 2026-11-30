#pragma once

#include <string>
#include <vector>

namespace web {

struct Bookmark {
    std::string url;
    std::string name;
};

/**
 * Bookmarks in a text file, a line each: the URL and the name, separated by a tab. Further fields are ignored,
 * so that later versions can add some.
 */
class Bookmarks {
public:
    /** Reads the file. Without a path, bookmarks only last as long as this object. */
    void load(const std::string& path);

    const std::vector<Bookmark>& getAll() const { return items; }

    /** Adds a bookmark, or renames the one with the same URL. @return false when it couldn't be saved */
    bool add(const std::string& url, const std::string& name);
    bool rename(size_t index, const std::string& name);
    bool remove(size_t index);

private:
    std::string path;
    std::vector<Bookmark> items;

    bool save() const;
};

}
