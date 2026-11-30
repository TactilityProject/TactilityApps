#pragma once

namespace rss {

/** A feed that can be added without typing its address */
struct KnownFeed {
    const char* category;
    const char* name;
    const char* url;
};

/** Grouped by category, and ends with an entry that has no name */
extern const KnownFeed KNOWN_FEEDS[];

}
