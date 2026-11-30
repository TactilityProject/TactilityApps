#include "Fetcher.h"
#include "Downloads.h"
#include "ReplaceFile.h"
#include "Url.h"

#include <AppLocalisation.h>

#include <lvgl/lvgl.h>
#include <tactility/log.h>
#include <tactility/memory.h>

#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace {

constexpr auto* TAG = "browser";
constexpr int MAX_REDIRECTS = 8;
constexpr size_t BUFFER_SIZE = 1024;
// The UI is updated after this much of a page
constexpr size_t UPDATE_BYTES = 8 * 1024;
constexpr size_t MAX_IMAGES = 100;
#ifdef ESP_PLATFORM
// External memory that pictures leave free
constexpr size_t IMAGE_RESERVE = 512 * 1024;
#else
constexpr uint64_t MAX_DECODE_BYTES = 256 * 1024 * 1024;
#endif
#ifdef ESP_PLATFORM
constexpr size_t STACK_SIZE = 16 * 1024;
#else
constexpr size_t STACK_SIZE = 64 * 1024;
#endif

/** True when there is memory for @a total bytes, of which @a largest in one piece */
bool imageMemoryFits(uint64_t total, uint64_t largest) {
#ifdef ESP_PLATFORM
    return total + IMAGE_RESERVE <= memory_external_free() && largest <= memory_external_largest_block();
#else
    (void)largest;
    return total <= MAX_DECODE_BYTES;
#endif
}

std::string header(HttpClient* client, const char* name) {
    const char* value = http_client_get_header(client, name);
    return value != nullptr ? value : "";
}

/** The translated @a text with @a value where it has "%s" */
std::string filled(const char* text, const std::string& value) {
    std::string result = text;
    const auto at = result.find("%s");
    if (at != std::string::npos) result.replace(at, 2, value);
    return result;
}

std::string lowered(std::string text) {
    for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

std::string mimeOf(const std::string& contentType) {
    std::string mime = lowered(contentType.substr(0, contentType.find(';')));
    while (!mime.empty() && mime.back() == ' ') mime.pop_back();
    return mime;
}

bool isHtml(const std::string& mime) {
    return mime.empty() || mime.find("html") != std::string::npos;
}

/** HTML and kinds of text */
bool isShowable(const std::string& contentType) {
    const std::string mime = mimeOf(contentType);
    if (mime.compare(0, 6, "image/") == 0) return false;
    return isHtml(mime) || mime.compare(0, 5, "text/") == 0 || mime.find("json") != std::string::npos || mime.find("xml") != std::string::npos;
}

}

/**
 * Collects the file of a picture. The header tells early whether decoding it will fit, so that downloading
 * one that won't, stops right away.
 */
class ImageDownload {
public:
    uint8_t* data = nullptr;
    size_t size = 0;
    web::ImageInfo info;

    explicit ImageDownload(size_t limit) : limit(limit) {}
    ~ImageDownload() { web::freeImageMemory(data); }
    ImageDownload(const ImageDownload&) = delete;
    ImageDownload& operator=(const ImageDownload&) = delete;

    void clear() {
        size = 0;
        info = {};
        rejected = false;
    }

    /** @return false when the picture can't be used */
    bool add(const char* chunk, size_t count) {
        if (rejected || size + count > limit) return reject();
        if (size + count > capacity) {
            size_t wanted = capacity == 0 ? 16 * 1024 : capacity * 2;
            while (wanted < size + count) wanted *= 2;
            // The old buffer is needed while copying
            if (!imageMemoryFits(wanted, wanted)) return reject();
            auto* larger = static_cast<uint8_t*>(web::allocImageMemory(wanted));
            if (larger == nullptr) return reject();
            if (size > 0) memcpy(larger, data, size);
            web::freeImageMemory(data);
            data = larger;
            capacity = wanted;
        }
        memcpy(data + size, chunk, count);
        size += count;
        if (info.type == web::ImageType::Unknown) {
            info = web::readImageInfo(data, size);
            if (info.type != web::ImageType::Unknown) {
                const uint64_t decode = web::decodeMemory(info);
                if (decode == 0 || !imageMemoryFits(decode, static_cast<uint64_t>(info.width) * info.height * 4)) return reject();
            } else if (size >= 64 * 1024 && data[0] != 0xFF) {
                // JPEG can have much before its size, others don't
                return reject();
            }
        }
        return true;
    }

private:
    size_t limit;
    size_t capacity = 0;
    bool rejected = false;

    bool reject() {
        rejected = true;
        return false;
    }
};

Fetcher::~Fetcher() {
    cancel();
    join();
}

void Fetcher::init(const Limits& newLimits, TaskEventGroup* group, uint32_t eventBit, const std::string& cacheDirectory,
    web::GlyphFilter filter, void* userData) {
    limits = newLimits;
    eventGroup = group;
    bit = eventBit;
    glyphFilter = filter;
    glyphUserData = userData;
    cache.open(cacheDirectory, limits.cacheBytes);
}

bool Fetcher::start(const std::string& newUrl, LoadMode newMode) {
    if (thread != nullptr) return false;
    url = newUrl;
    mode = newMode;
    job = Job::Page;
    posting = false;
    sentForm = false;
    postBody.clear();
    page = std::make_shared<Page>(limits.documentBytes);
    page->url = url;
    page->mode = mode;
    return startThread();
}

bool Fetcher::startPost(const std::string& newUrl, const std::string& body) {
    if (thread != nullptr) return false;
    url = newUrl;
    // Pictures of the answer load as usual
    mode = LoadMode::Normal;
    job = Job::Page;
    posting = true;
    sentForm = true;
    postBody = body;
    page = std::make_shared<Page>(limits.documentBytes);
    page->url = url;
    page->mode = mode;
    return startThread();
}

bool Fetcher::startImages(const std::shared_ptr<Page>& target, uint32_t maxWidth) {
    if (thread != nullptr || target == nullptr) return false;
    page = target;
    mode = page->mode;
    job = Job::Images;
    maxImageWidth = maxWidth;
    return startThread();
}

bool Fetcher::startDownload(const std::string& address, const std::string& target) {
    if (thread != nullptr) return false;
    url = address;
    downloadTarget = target;
    mode = LoadMode::History;
    job = Job::Download;
    downloadedBytes = 0;
    downloadSaved = false;
    return startThread();
}

bool Fetcher::startThread() {
    cancelled = false;
    done = false;
    progress = -1;
    thread = thread_alloc_full("browser_fetch", STACK_SIZE, threadMain, this, tskNO_AFFINITY);
    if (thread == nullptr || thread_start(thread) != ERROR_NONE) {
        if (thread != nullptr) thread_free(thread);
        thread = nullptr;
        return false;
    }
    return true;
}

void Fetcher::cancel() {
    cancelled = true;
    lvgl_lock();
    if (client != nullptr) http_client_cancel(client);
    lvgl_unlock();
}

void Fetcher::join() {
    if (thread == nullptr) return;
    thread_join(thread, portMAX_DELAY, pdMS_TO_TICKS(20));
    thread_free(thread);
    thread = nullptr;
}

int32_t Fetcher::threadMain(void* context) {
    auto* fetcher = static_cast<Fetcher*>(context);
    if (fetcher->job == Job::Images) fetcher->loadImages();
    else if (fetcher->job == Job::Download) fetcher->downloadSaved = fetcher->saveFile();
    else fetcher->run();
    lvgl_lock();
    http_client_free(fetcher->client);
    fetcher->client = nullptr;
    lvgl_unlock();
    fetcher->done = true;
    fetcher->signal();
    return 0;
}

void Fetcher::signal() {
    task_event_group_signal(eventGroup, bit);
}

/** A client per request, so that no headers of the previous one remain */
bool Fetcher::newClient() {
    lvgl_lock();
    http_client_free(client);
    client = http_client_alloc();
    if (client != nullptr && cancelled) http_client_cancel(client);
    lvgl_unlock();
    if (client == nullptr) return false;
    http_client_set_header(client, "User-Agent", "Tactility (text browser)");
    http_client_set_header(client, "Accept", "text/html,application/xhtml+xml,text/plain;q=0.9,*/*;q=0.1");
    http_client_set_header(client, "Accept-Encoding", "identity");
    return true;
}

bool Fetcher::beginParser(web::HtmlParser& parser, const std::string& pageUrl, const std::string& contentType) {
    const std::string type = lowered(contentType);
    const std::string mime = mimeOf(contentType);
    const bool html = isHtml(mime);
    if (!isShowable(contentType)) {
        showError(tr("Can't show this"), filled(tr("The content type %s is not supported."), mime));
        return false;
    }
    std::string charset;
    const size_t at = type.find("charset=");
    if (at != std::string::npos) charset = type.substr(at + 8);

    lvgl_lock();
    page->url = pageUrl;
    parser.setGlyphFilter(glyphFilter, glyphUserData);
    parser.setDefaultLabels(tr("Submit"), tr("image"));
    const bool begun = parser.begin(&page->document, pageUrl, charset, !html, limits.domBytes);
    if (limits.imageBytes > 0) parser.enableImages();
    lvgl_unlock();
    if (!begun) {
        showError(tr("Not enough memory"), tr("Showing web pages takes 1.5 MB of free PSRAM."));
        return false;
    }
    return true;
}

void Fetcher::parse(web::HtmlParser& parser, const char* data, size_t size) {
    // The LVGL lock guards the document, and the fonts that the glyph filter reads
    lvgl_lock();
    parser.feed(data, size);
    lvgl_unlock();
}

void Fetcher::finishPage(web::HtmlParser& parser, bool complete) {
    lvgl_lock();
    parser.finish();
    page->complete = complete;
    if (parser.isFull()) page->notice = tr("Page truncated");
    lvgl_unlock();
}

void Fetcher::showError(const std::string& title, const std::string& message) {
    lvgl_lock();
    // What was already received stays
    web::Document& document = page->document;
    if (document.getBlocks().empty()) {
        // Not through the HTML parser, which needs memory that there may not be
        document.setTitle(title);
        auto add = [&document](web::BlockKind kind, const std::string& text) {
            document.beginBlock(kind, 0, true);
            document.append(text.data(), text.size(), 0, web::NO_LINK);
            document.endBlock();
        };
        add(web::BlockKind::Heading, title);
        add(web::BlockKind::Text, message);
        add(web::BlockKind::Text, url);
    } else {
        page->notice = title;
    }
    page->complete = false;
    lvgl_unlock();
}

bool Fetcher::loadFromCache(const web::CacheEntry& entry, const std::string& bodyPath, const char* notice) {
    FILE* file = fopen(bodyPath.c_str(), "rb");
    if (file == nullptr) return false;
    if (entry.fragment) {
        lvgl_lock();
        // A redirect of this load takes priority
        if (!page->fragment) page->fragment = entry.fragment;
        lvgl_unlock();
    }
    web::HtmlParser parser;
    if (beginParser(parser, entry.finalUrl, entry.contentType)) {
        char buffer[BUFFER_SIZE];
        size_t count;
        size_t total = 0;
        size_t updated = 0;
        while (!cancelled && !parser.isFull() && (count = fread(buffer, 1, sizeof(buffer), file)) > 0) {
            parse(parser, buffer, count);
            total += count;
            if (total - updated >= UPDATE_BYTES) {
                updated = total;
                signal();
            }
        }
        finishPage(parser, !cancelled);
        if (notice != nullptr) {
            lvgl_lock();
            page->notice = notice;
            lvgl_unlock();
        }
    }
    fclose(file);
    return true;
}

void Fetcher::receive(const std::string& requestUrl, const std::string& finalUrl) {
    const int status = http_client_get_status_code(client);
    const std::string contentType = header(client, "content-type");
    const std::string encoding = lowered(header(client, "content-encoding"));
    if (!encoding.empty() && encoding != "identity") {
        showError(tr("Can't show this"), filled(tr("The server sent a compressed page (%s), which is not supported yet."), encoding));
        return;
    }
    if (status == 200 && (web::isAttachment(header(client, "content-disposition")) || !isShowable(contentType))) {
        // A download asks for the address again, without the form
        if (sentForm) showError(tr("Can't show this"), tr("The answer to a form is a file, which can't be downloaded."));
        else offerDownload(finalUrl, contentType);
        return;
    }
    web::HtmlParser parser;
    if (!beginParser(parser, finalUrl, contentType)) return;

    const std::string etag = header(client, "etag");
    const std::string modified = header(client, "last-modified");
    const web::CachePolicy policy = web::cachePolicy(header(client, "cache-control"), header(client, "expires"), header(client, "date"),
        header(client, "vary"));
    const bool store = !sentForm && status == 200 && policy.store;
    if (store) cache.beginStore(requestUrl);

    const int64_t length = http_client_get_content_length(client);
    char buffer[BUFFER_SIZE];
    size_t total = 0;
    size_t updated = 0;
    bool complete = false;
    const char* notice = nullptr;
    while (!cancelled) {
        const int count = http_client_read(client, buffer, sizeof(buffer));
        if (count == 0) {
            complete = true;
            break;
        }
        if (count < 0) {
            notice = tr("Connection lost: page incomplete");
            break;
        }
        total += count;
        if (total > limits.downloadBytes || parser.isFull()) {
            notice = tr("Page truncated");
            break;
        }
        if (store) cache.write(buffer, count);
        parse(parser, buffer, count);
        if (length > 0) progress = static_cast<int>(static_cast<int64_t>(total) * 100 / length);
        // The first part is shown as soon as there is something to read
        if (total - updated >= (updated == 0 ? BUFFER_SIZE : UPDATE_BYTES)) {
            updated = total;
            signal();
        }
    }
    if (store && complete) {
        web::CacheEntry entry;
        entry.url = requestUrl;
        entry.finalUrl = finalUrl;
        entry.fragment = page->fragment;
        entry.contentType = contentType;
        entry.etag = etag;
        entry.lastModified = modified;
        entry.expiresAt = static_cast<int64_t>(time(nullptr)) + policy.lifetime;
        cache.commitStore(entry);
    } else {
        cache.abortStore();
    }
    finishPage(parser, complete);
    lvgl_lock();
    if (notice != nullptr) page->notice = notice;
    else if (status >= 400) page->notice = "HTTP " + std::to_string(status);
    if (page->document.getBlocks().empty()) {
        lvgl_unlock();
        showError(tr("Empty page"), filled(tr("The server answered with status %s and no text."), std::to_string(status)));
        return;
    }
    lvgl_unlock();
}

void Fetcher::loadFile() {
    const std::string path = web::filePath(url);
    const std::string name = lowered(path.substr(path.rfind('/') + 1));
    const size_t dot = name.rfind('.');
    const std::string extension = dot == std::string::npos ? "" : name.substr(dot + 1);
    std::string type = "text/plain";
    if (extension == "html" || extension == "htm" || extension == "xhtml") {
        type = "text/html";
    } else if (!extension.empty() && extension != "txt" && extension != "md" && extension != "log" && extension != "json" &&
               extension != "xml" && extension != "csv") {
        showError(tr("Can't show this"), tr("Only HTML and text files can be shown."));
        return;
    }
    FILE* file = path.empty() ? nullptr : fopen(path.c_str(), "rb");
    if (file == nullptr) {
        showError(tr("File not found"), tr("The file could not be opened."));
        return;
    }
    web::HtmlParser parser;
    if (beginParser(parser, web::withoutFragment(url), type)) {
        char buffer[BUFFER_SIZE];
        size_t count;
        size_t total = 0;
        size_t updated = 0;
        while (!cancelled && !parser.isFull() && total < limits.downloadBytes &&
               (count = fread(buffer, 1, limits.downloadBytes - total < sizeof(buffer) ? limits.downloadBytes - total : sizeof(buffer), file)) > 0) {
            parse(parser, buffer, count);
            total += count;
            if (total - updated >= UPDATE_BYTES) {
                updated = total;
                signal();
            }
        }
        // A file of exactly the limit is complete
        const bool truncated = total >= limits.downloadBytes && fgetc(file) != EOF;
        finishPage(parser, !cancelled && !truncated);
        if (truncated) {
            lvgl_lock();
            page->notice = tr("Page truncated");
            lvgl_unlock();
        }
    }
    fclose(file);
}

bool Fetcher::downloadImage(const std::string& address, ImageDownload& download) {
    char buffer[BUFFER_SIZE];
    auto readFile = [&](const std::string& path) {
        FILE* file = fopen(path.c_str(), "rb");
        if (file == nullptr) return false;
        size_t count;
        bool ok = true;
        while (ok && !cancelled && (count = fread(buffer, 1, sizeof(buffer), file)) > 0) {
            ok = download.add(buffer, count);
        }
        fclose(file);
        return ok && !cancelled && download.size > 0;
    };

    if (web::isFileUrl(address)) return readFile(web::filePath(address));

    const std::string requestUrl = web::withoutFragment(address);
    web::CacheEntry entry;
    std::string bodyPath;
    const bool cached = cache.lookup(requestUrl, entry, bodyPath);
    if (cached && mode != LoadMode::Reload && (mode == LoadMode::History || web::isFresh(entry, time(nullptr)))) {
        return readFile(bodyPath);
    }

    std::string target = requestUrl;
    for (int redirect = 0; redirect <= MAX_REDIRECTS && !cancelled; redirect++) {
        if (!newClient()) return false;
        http_client_set_header(client, "Accept", "image/png,image/jpeg,*/*;q=0.1");
        if (http_client_open(client, target.c_str()) != ERROR_NONE) {
            // Offline: an old copy is better than none
            return cached && http_client_get_failure(client) == HTTP_CLIENT_FAILURE_CONNECT && readFile(bodyPath);
        }
        const int status = http_client_get_status_code(client);
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            target = web::withoutFragment(web::resolveUrl(target, header(client, "location")));
            if (target.empty()) return false;
            continue;
        }
        const int64_t length = http_client_get_content_length(client);
        if (status != 200 || length > static_cast<int64_t>(limits.downloadBytes)) return false;

        const web::CachePolicy policy = web::cachePolicy(header(client, "cache-control"), header(client, "expires"), header(client, "date"),
            header(client, "vary"));
        if (policy.store) cache.beginStore(requestUrl);
        web::CacheEntry stored;
        stored.url = requestUrl;
        stored.finalUrl = target;
        stored.contentType = header(client, "content-type");
        stored.expiresAt = static_cast<int64_t>(time(nullptr)) + policy.lifetime;

        int count = 0;
        bool ok = true;
        while (ok && !cancelled && (count = http_client_read(client, buffer, sizeof(buffer))) > 0) {
            if (policy.store) cache.write(buffer, count);
            ok = download.add(buffer, count);
        }
        if (!ok || cancelled || count != 0) {
            cache.abortStore();
            return false;
        }
        if (policy.store) cache.commitStore(stored);
        return download.size > 0;
    }
    return false;
}

/** @return the picture, one without pixels when it can't be shown, or NULL when cancelled */
std::unique_ptr<PageImage> Fetcher::loadImage(const web::ImageSource& source, size_t& bytesLeft) {
    auto image = std::make_unique<PageImage>();
    ImageDownload download(limits.downloadBytes);
    if (!downloadImage(web::toStd(source.url), download)) return cancelled ? nullptr : std::move(image);

    const web::ImageInfo& info = download.info;
    if (info.type == web::ImageType::Unknown) return image;
    uint32_t width = 0;
    uint32_t height = 0;
    web::fitImage(info.width, info.height, source.width, source.height, maxImageWidth, width, height, zoom);
    // A very tall picture can't be placed
    const size_t shown = static_cast<size_t>(width) * height * (info.alpha ? 4 : 2);
    if (height > 0x7FFF || shown > bytesLeft) return image;
    // Checked again, now that the file takes its part
    const uint64_t decode = web::decodeMemory(info) + shown;
    if (decode == shown || !imageMemoryFits(decode, static_cast<uint64_t>(info.width) * info.height * 4)) {
        LOG_W(TAG, "Not enough memory for a %ux%u image", static_cast<unsigned>(info.width), static_cast<unsigned>(info.height));
        return image;
    }

    web::Bitmap bitmap;
    if (!web::decodeImage(download.data, download.size, width, height, bitmap)) return image;
    bytesLeft -= bitmap.bytes();
    image->descriptor.header.magic = LV_IMAGE_HEADER_MAGIC;
    image->descriptor.header.cf = bitmap.alpha ? LV_COLOR_FORMAT_ARGB8888 : LV_COLOR_FORMAT_RGB565;
    image->descriptor.header.w = width;
    image->descriptor.header.h = height;
    image->descriptor.header.stride = width * (bitmap.alpha ? 4 : 2);
    image->descriptor.data_size = bitmap.bytes();
    image->descriptor.data = bitmap.pixels;
    return image;
}

void Fetcher::loadImages() {
    // The document is complete: only the pictures change
    const auto& sources = page->document.getImages();
    size_t bytesLeft = limits.imageBytes;
    lvgl_lock();
    for (const auto& image : page->images) {
        if (image != nullptr) bytesLeft -= image->descriptor.data_size < bytesLeft ? image->descriptor.data_size : bytesLeft;
    }
    lvgl_unlock();

    for (size_t i = 0; i < sources.size() && !cancelled; i++) {
        lvgl_lock();
        const bool present = i < page->images.size() && page->images[i] != nullptr;
        lvgl_unlock();
        if (present) continue;
        auto image = i < MAX_IMAGES ? loadImage(sources[i], bytesLeft) : std::make_unique<PageImage>();
        if (image == nullptr || cancelled) break;
        lvgl_lock();
        // The UI drops the pictures of pages that aren't shown
        if (page->images.size() < sources.size()) page->images.resize(sources.size());
        page->images[i] = std::move(image);
        lvgl_unlock();
        signal();
    }
}

/** Streams the response to storage, through a ".part" file so that a broken download leaves nothing */
bool Fetcher::saveFile() {
    const std::string temporary = downloadTarget + ".part";
    FILE* file = nullptr;
    char buffer[BUFFER_SIZE];
    uint32_t total = 0;
    uint32_t signalled = 0;
    bool ok = true;
    auto add = [&](size_t count) {
        if (fwrite(buffer, 1, count, file) != count) return false;
        total += count;
        downloadedBytes = total;
        if (total - signalled >= 4 * UPDATE_BYTES) {
            signalled = total;
            signal();
        }
        return true;
    };
    auto copy = [&](const std::string& source) {
        FILE* input = fopen(source.c_str(), "rb");
        if (input == nullptr) return false;
        file = fopen(temporary.c_str(), "wb");
        size_t count;
        bool copied = file != nullptr;
        while (copied && !cancelled && (count = fread(buffer, 1, sizeof(buffer), input)) > 0) copied = add(count);
        // A read error also ends the loop
        if (ferror(input) != 0) copied = false;
        fclose(input);
        return copied;
    };

    const std::string requestUrl = web::withoutFragment(url);
    web::CacheEntry entry;
    std::string bodyPath;
    if (web::isFileUrl(url)) {
        ok = copy(web::filePath(url));
    } else if (cache.lookup(requestUrl, entry, bodyPath) && web::isFresh(entry, time(nullptr))) {
        // E.g. an image of the page on screen
        ok = copy(bodyPath);
    } else {
        std::string target = requestUrl;
        ok = false;
        for (int redirect = 0; redirect <= MAX_REDIRECTS && !cancelled; redirect++) {
            if (!newClient()) break;
            http_client_set_header(client, "Accept", "*/*");
            if (http_client_open(client, target.c_str()) != ERROR_NONE) break;
            const int status = http_client_get_status_code(client);
            if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
                target = web::withoutFragment(web::resolveUrl(target, header(client, "location")));
                if (target.empty()) break;
                continue;
            }
            const std::string encoding = lowered(header(client, "content-encoding"));
            // A compressed response would be saved as it is, which isn't the file
            if (status != 200 || (!encoding.empty() && encoding != "identity")) break;
            file = fopen(temporary.c_str(), "wb");
            if (file == nullptr) break;
            const int64_t length = http_client_get_content_length(client);
            int count = 0;
            ok = true;
            while (ok && !cancelled && (count = http_client_read(client, buffer, sizeof(buffer))) > 0) {
                ok = add(count);
                if (length > 0) progress = static_cast<int>(static_cast<int64_t>(total) * 100 / length);
            }
            ok = ok && count == 0;
            break;
        }
    }

    if (file != nullptr && fclose(file) != 0) ok = false;
    if (ok && !cancelled && file != nullptr) {
        // It was confirmed that an existing file may be replaced
        if (web::replaceFile(temporary, downloadTarget)) return true;
    }
    remove(temporary.c_str());
    return false;
}

/** Notes that the address is a file to save, instead of showing something */
void Fetcher::offerDownload(const std::string& finalUrl, const std::string& contentType) {
    const std::string name = web::downloadName(finalUrl, header(client, "content-disposition"), contentType);
    lvgl_lock();
    page->downloadUrl = finalUrl;
    page->downloadName = name;
    lvgl_unlock();
}

void Fetcher::run() {
    if (web::isFileUrl(url)) {
        loadFile();
        return;
    }
    const std::string requestUrl = web::withoutFragment(url);
    web::CacheEntry entry;
    std::string bodyPath;
    // The cache also holds pictures, which a page load offers to download instead
    bool cached = !sentForm && cache.lookup(requestUrl, entry, bodyPath) && isShowable(entry.contentType);
    if (cached && (mode == LoadMode::History || (mode == LoadMode::Normal && web::isFresh(entry, time(nullptr))))) {
        if (loadFromCache(entry, bodyPath, nullptr)) return;
    }

    std::string target = requestUrl;
    for (int redirect = 0; redirect <= MAX_REDIRECTS && !cancelled; redirect++) {
        if (!newClient()) {
            showError(tr("Out of memory"), tr("There is not enough memory to connect."));
            return;
        }
        if (cached && target == entry.finalUrl) {
            if (!entry.etag.empty()) http_client_set_header(client, "If-None-Match", entry.etag.c_str());
            if (!entry.lastModified.empty()) http_client_set_header(client, "If-Modified-Since", entry.lastModified.c_str());
        }

        error_t result;
        if (posting) {
            http_client_set_header(client, "Content-Type", "application/x-www-form-urlencoded");
            result = http_client_send(client, "POST", target.c_str(), postBody.data(), postBody.size());
        } else {
            result = http_client_open(client, target.c_str());
        }
        if (result != ERROR_NONE) {
            const HttpClientFailure failure = http_client_get_failure(client);
            LOG_W(TAG, "Request failed: %d", static_cast<int>(failure));
            if (failure == HTTP_CLIENT_FAILURE_CANCELLED) return;
            if (failure == HTTP_CLIENT_FAILURE_CERTIFICATE) {
                showError(tr("Certificate error"), tr("The server's identity could not be verified, so the page was not loaded."));
            } else if (failure == HTTP_CLIENT_FAILURE_CONNECT) {
                if (cached && loadFromCache(entry, bodyPath, tr("Offline copy"))) return;
                showError(tr("Can't connect"), tr("Check the address and the network connection. A secure connection also needs free memory."));
            } else if (failure == HTTP_CLIENT_FAILURE_URL) {
                showError(tr("Invalid address"), tr("This address can't be opened."));
            } else if (failure == HTTP_CLIENT_FAILURE_MEMORY) {
                showError(tr("Out of memory"), tr("There is not enough memory to connect."));
            } else {
                showError(tr("Bad response"), tr("The server's answer could not be read."));
            }
            return;
        }

        const int status = http_client_get_status_code(client);
        if (status == 304 && cached) {
            const web::CachePolicy policy = web::cachePolicy(header(client, "cache-control"), header(client, "expires"), header(client, "date"));
            entry.expiresAt = static_cast<int64_t>(time(nullptr)) + policy.lifetime;
            cache.refresh(entry);
            if (loadFromCache(entry, bodyPath, nullptr)) return;
            // The copy is gone: asks once more, for all of it
            cache.remove(requestUrl);
            cached = false;
            redirect--;
            continue;
        }
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            const std::string next = web::resolveUrl(target, header(client, "location"));
            if (next.empty()) {
                showError(tr("Bad redirect"), tr("The server redirected to an address that can't be opened."));
                return;
            }
            if (status != 307 && status != 308) {
                posting = false;
            } else if (posting && !web::isSameOrigin(target, next)) {
                showError(tr("Form not sent"), filled(tr("The server wanted the form to be sent to another site: %s"), next));
                return;
            }
            // A fragment of the new address replaces the one that was asked for
            if (header(client, "location").find('#') != std::string::npos) {
                lvgl_lock();
                page->fragment = web::fragmentOf(next);
                lvgl_unlock();
            }
            target = web::withoutFragment(next);
            continue;
        }
        lvgl_lock();
        page->post = posting;
        lvgl_unlock();
        receive(requestUrl, target);
        return;
    }
    if (!cancelled) showError(tr("Too many redirects"), tr("The server keeps redirecting."));
}
