#pragma once

#include "HttpCache.h"
#include "HtmlParser.h"
#include "Page.h"

#include <http/client.h>
#include <tactility/concurrent/task_event_group.h>
#include <tactility/concurrent/thread.h>

#include <atomic>
#include <memory>
#include <string>

/** What fits in the memory of the device */
struct Limits {
    size_t documentBytes;
    size_t downloadBytes;
    size_t cacheBytes;
    /** Documents that history keeps in memory */
    size_t keptPages;
    /** The decoded pictures of a page, 0 for no pictures */
    size_t imageBytes;
    /** The DOM tree of a page while it is parsed */
    size_t domBytes;
};

/** Loads one page, the pictures of one page, or a file, at a time on a task of its own */
class Fetcher {
public:
    ~Fetcher();

    void init(const Limits& limits, TaskEventGroup* eventGroup, uint32_t bit, const std::string& cacheDirectory,
        web::GlyphFilter glyphFilter, void* glyphUserData);

    /** True from start() until join() */
    bool isBusy() const { return thread != nullptr; }

    /** True when the task has ended, or is about to */
    bool isDone() const { return done; }

    /** Requires that isBusy() is false */
    bool start(const std::string& url, LoadMode mode);
    /** Sends a form and loads the answer, which isn't cached */
    bool startPost(const std::string& url, const std::string& body);

    /** Loads the pictures that @a target lacks, scaled to fit @a maxWidth. Requires that isBusy() is false. */
    bool startImages(const std::shared_ptr<Page>& target, uint32_t maxWidth);

    /** Saves @a url as the file @a target. Requires that isBusy() is false. */
    bool startDownload(const std::string& url, const std::string& target);

    bool isDownloading() const { return job == Job::Download; }
    /** The bytes of the download so far */
    uint32_t getDownloadedBytes() const { return downloadedBytes; }
    /** Valid after join() */
    bool isDownloadSaved() const { return downloadSaved; }

    /** For the pictures that load after this. Requires that isBusy() is false. */
    void setZoom(uint32_t percent) { zoom = percent; }

    /** True when the last start was for pictures */
    bool isLoadingImages() const { return job == Job::Images; }

    /** Asks the task to stop. It may take until a network timeout. */
    void cancel();

    /** Waits for the task. Call without the LVGL lock. */
    void join();

    /** The page of the last start(). Read with the LVGL lock. */
    const std::shared_ptr<Page>& getPage() const { return page; }

    /** The received part of the response in percent, or -1 when unknown */
    int getProgress() const { return progress; }

    /** Requires that isBusy() is false */
    void clearCache() { cache.clear(); }

private:
    Limits limits {};
    TaskEventGroup* eventGroup = nullptr;
    uint32_t bit = 0;
    web::GlyphFilter glyphFilter = nullptr;
    void* glyphUserData = nullptr;
    web::HttpCache cache;

    Thread* thread = nullptr;
    HttpClient* client = nullptr; // swapped with the LVGL lock held
    std::atomic<bool> cancelled = false;
    std::atomic<bool> done = false;
    std::atomic<int> progress = -1;
    std::string url;
    /** The form that is sent, and whether the current request carries it: a redirect may drop it */
    std::string postBody;
    bool posting = false;
    /** The load began by sending a form */
    bool sentForm = false;
    LoadMode mode = LoadMode::Normal;
    std::shared_ptr<Page> page;

    enum class Job {
        Page,
        Images,
        Download,
    };
    Job job = Job::Page;
    std::string downloadTarget;
    std::atomic<uint32_t> downloadedBytes = 0;
    bool downloadSaved = false;
    uint32_t maxImageWidth = 0;
    uint32_t zoom = 100;

    bool startThread();
    void loadImages();
    bool saveFile();
    void offerDownload(const std::string& finalUrl, const std::string& contentType);
    std::unique_ptr<PageImage> loadImage(const web::ImageSource& source, size_t& bytesLeft);
    bool downloadImage(const std::string& url, class ImageDownload& download);

    static int32_t threadMain(void* context);
    void run();
    bool newClient();
    void showError(const std::string& title, const std::string& message);
    bool beginParser(web::HtmlParser& parser, const std::string& pageUrl, const std::string& contentType);
    void parse(web::HtmlParser& parser, const char* data, size_t size);
    void finishPage(web::HtmlParser& parser, bool complete);
    void loadFile();
    bool loadFromCache(const web::CacheEntry& entry, const std::string& bodyPath, const char* notice);
    void receive(const std::string& requestUrl, const std::string& finalUrl);
    void signal();
};
