#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace web {

/**
 * A file name for a download, from the Content-Disposition header, else from the URL. It is safe to use on FAT:
 * no folders, no characters that are not allowed, not hidden. An extension is added from the type when it lacks one.
 */
std::string downloadName(const std::string& url, const std::string& contentDisposition, const std::string& contentType);

/** True when Content-Disposition asks to save the response instead of showing it */
bool isAttachment(const std::string& contentDisposition);

/** @a path, or when something is there or @a taken says so, "name-1.ext", "name-2.ext", ... */
std::string freePath(const std::string& path, const std::function<bool(const std::string&)>& taken = nullptr);

enum class DownloadState : uint8_t {
    Waiting,
    Active,
    Done,
    Failed,
    Cancelled,
};

struct Download {
    uint32_t id = 0;
    std::string url;
    std::string path;
    DownloadState state = DownloadState::Waiting;
    uint32_t bytes = 0;

    bool isFinished() const { return state != DownloadState::Waiting && state != DownloadState::Active; }
    std::string getName() const { return path.substr(path.rfind('/') + 1); }
};

/**
 * The downloads that wait or run, and a history of the finished ones, the oldest first. The history is saved and
 * limited; downloads that didn't finish before the app closed are listed as cancelled.
 */
class Downloads {
public:
    static constexpr size_t MAX_HISTORY = 10;

    void load(const std::string& path);

    const std::vector<Download>& getAll() const { return items; }
    const Download* find(uint32_t id) const;
    /** The download that has waited longest, or NULL */
    const Download* nextWaiting() const;
    const Download* getActive() const;

    /** True when a download that waits or runs will write there */
    bool isPending(const std::string& target) const;
    /** @a target, or a numbered name next to it, that no file has and no pending download will write */
    std::string freeTarget(const std::string& target) const;

    /** @return its id */
    uint32_t add(const std::string& url, const std::string& path);
    void setState(uint32_t id, DownloadState state, uint32_t bytes = 0);
    /** Removes an entry, not its file */
    void remove(uint32_t id);
    void clearFinished();

private:
    std::string path;
    std::vector<Download> items;
    uint32_t nextId = 1;

    void trim();
    void save() const;
};

}
