#include "Catalog.h"

namespace rss {

// Each was fetched and parsed on 2026-11-30. Leave out feeds that need compression, or that have a response
// header line near 2 KB, which the HTTP client of ESP32 can't take.
const KnownFeed KNOWN_FEEDS[] = {
    {"News", "Al Jazeera", "https://www.aljazeera.com/xml/rss/all.xml"},
    {"News", "BBC News", "https://feeds.bbci.co.uk/news/rss.xml"},
    {"News", "BBC World", "https://feeds.bbci.co.uk/news/world/rss.xml"},
    {"News", "Deutsche Welle", "https://rss.dw.com/rdf/rss-en-all"},
    {"News", "France 24", "https://www.france24.com/en/rss"},
    {"News", "The Guardian World", "https://www.theguardian.com/world/rss"},
    {"News", "NPR News", "https://feeds.npr.org/1001/rss.xml"},
    {"News", "NYT World", "https://rss.nytimes.com/services/xml/rss/nyt/World.xml"},
    {"News", "ProPublica", "https://www.propublica.org/feeds/propublica/main"},
    {"News", "The Atlantic", "https://www.theatlantic.com/feed/all/"},
    {"Technology", "404 Media", "https://www.404media.co/rss/"},
    {"Technology", "Ars Technica", "https://feeds.arstechnica.com/arstechnica/index"},
    {"Technology", "BBC Technology", "https://feeds.bbci.co.uk/news/technology/rss.xml"},
    {"Technology", "CNX Software", "https://www.cnx-software.com/feed/"},
    {"Technology", "Engadget", "https://www.engadget.com/rss.xml"},
    {"Technology", "Hackaday", "https://hackaday.com/blog/feed/"},
    {"Technology", "Hacker News", "https://news.ycombinator.com/rss"},
    {"Technology", "IEEE Spectrum", "https://spectrum.ieee.org/feeds/feed.rss"},
    {"Technology", "LWN.net", "https://lwn.net/headlines/rss"},
    {"Technology", "MIT Technology Review", "https://www.technologyreview.com/feed/"},
    {"Technology", "Phoronix", "https://www.phoronix.com/rss.php"},
    {"Technology", "TechCrunch", "https://techcrunch.com/feed/"},
    {"Technology", "The Verge", "https://www.theverge.com/rss/index.xml"},
    {"Technology", "WIRED", "https://www.wired.com/feed/rss"},
    {nullptr, nullptr, nullptr}
};

}
