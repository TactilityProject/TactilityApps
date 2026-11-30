#pragma once

#include "Document.h"
#include "Image.h"

#include <lvgl.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

enum class LoadMode {
    Normal,  // a fresh cache entry is used, an old one is checked with the server
    Reload,  // always asks the server
    History, // a cache entry is used however old it is
};

/** A picture that was loaded, or couldn't be */
struct PageImage {
    /** Without pixels when it couldn't be shown */
    lv_image_dsc_t descriptor {};

    PageImage() = default;
    PageImage(const PageImage&) = delete;
    PageImage& operator=(const PageImage&) = delete;
    ~PageImage() { web::freeImageMemory(const_cast<uint8_t*>(descriptor.data)); }
};

/**
 * A page that is loading or loaded. While it loads, the fetch task changes it with the LVGL lock held,
 * so the UI may only read it with that lock.
 */
struct Page {
    explicit Page(size_t budget) : document(budget) {}

    web::Document document;
    /** Where redirects ended */
    std::string url;
    /** The part after "#" of the address that a redirect led to. It may be empty, which isn't the same as none. */
    std::optional<std::string> fragment;
    /** Something to tell about the page, e.g. that it's an offline copy */
    std::string notice;
    /** False when the load stopped before the end */
    bool complete = false;
    LoadMode mode = LoadMode::Normal;
    /** The content is the answer to a form that was sent with POST: loading it again sends the form again */
    bool post = false;
    /** Set instead of content, when the address is a file to save */
    std::string downloadUrl;
    std::string downloadName;
    /** By the document's image index. Empty entries are still to be loaded. */
    std::vector<std::unique_ptr<PageImage>> images;

    bool hasPendingImages() const {
        const size_t count = document.getImages().size();
        if (images.size() < count) return true;
        for (const auto& image : images) {
            if (image == nullptr) return true;
        }
        return false;
    }

    /** The picture to draw, or NULL */
    const lv_image_dsc_t* getImage(size_t index) const {
        if (index >= images.size() || images[index] == nullptr || images[index]->descriptor.data == nullptr) return nullptr;
        return &images[index]->descriptor;
    }
};
