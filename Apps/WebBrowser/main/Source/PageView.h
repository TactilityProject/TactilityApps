#pragma once

#include "Layout.h"
#include "Page.h"

#include <lvgl.h>

#include <memory>
#include <string>
#include <vector>

/** @return true when the page font can show the character. Requires the LVGL lock. */
bool pageFontHasGlyph(uint32_t codepoint, void* userData);

class LvglMeasurer final : public web::Measurer {
public:
    int32_t width(uint32_t codepoint, web::FontRole font) const override;
    int32_t lineHeight(web::FontRole font) const override;
    bool imageSize(uint16_t image, int32_t& width, int32_t& height) const override;

    const Page* page = nullptr;
    /** Zoomed fonts, or NULL for the system fonts */
    const lv_font_t* bodyFont = nullptr;
    const lv_font_t* headingFont = nullptr;

    const lv_font_t* font(web::FontRole role) const;
};

/**
 * Draws a page and handles its links. A single widget draws only the visible lines.
 * All methods require the LVGL lock.
 */
class PageView {
public:
    using LinkCallback = void (*)(const std::string& url, void* userData);
    using Callback = void (*)(void* userData);

    /** @param linkUrl where the picture links to, or "" */
    using ImageCallback = void (*)(const std::string& imageUrl, const std::string& linkUrl, void* userData);

    /** For when a field is clicked or entered */
    using FieldCallback = void (*)(uint16_t field, void* userData);
    void setFieldCallback(FieldCallback callback) { fieldCallback = callback; }

    void setCallbacks(LinkCallback follow, Callback selectionChanged, Callback back, ImageCallback imageLongPressed, void* userData);

    /** Creates the widgets and adds them to the keyboard focus after what exists already */
    void create(lv_obj_t* parent);
    /** Call when the widgets are destroyed */
    void destroy();
    /** Moves the focus away from the page, so that the next key goes to the first link */
    void forgetFocus() { hadFocus = false; }
    void focus();

    /** Call before the zoomed fonts or the pictures of the page are freed */
    void releaseResources();
    /** Lays out with other fonts, NULL for the system fonts. Call after releaseResources(). */
    void setFonts(const lv_font_t* body, const lv_font_t* heading);
    void setPage(const std::shared_ptr<Page>& newPage, int32_t scroll);
    /** The room for a line, and so the widest a picture can be */
    int32_t getContentWidth() const { return layout.getWidth(); }
    /** Call when the page has more content or pictures */
    void refresh();
    const std::shared_ptr<Page>& getPage() const { return page; }

    int32_t getScroll() const;
    void scrollTo(int32_t y);
    /** Scrolls by a screen, down for 1 and up for -1 */
    void scrollPage(int direction);
    /** @return false when the page has no such anchor (yet) */
    bool scrollToAnchor(const std::string& name);

    /** @return the URL of the selected link, or "" */
    std::string getSelectedUrl() const;

private:
    LinkCallback followCallback = nullptr;
    FieldCallback fieldCallback = nullptr;
    Callback selectionCallback = nullptr;
    Callback backCallback = nullptr;
    ImageCallback imageCallback = nullptr;
    void* callbackData = nullptr;

    lv_obj_t* view = nullptr;
    lv_obj_t* canvas = nullptr;
    lv_obj_t* before = nullptr;
    lv_obj_t* after = nullptr;
    bool hadFocus = false;
    int pendingStep = 0;
    lv_timer_t* stepTimer = nullptr;

    std::shared_ptr<Page> page;
    web::Layout layout;
    LvglMeasurer measurer;
    uint16_t selected = web::NO_LINK;
    /** A position to restore once the page is tall enough */
    int32_t wantedScroll = 0;

    /** By the document's image index */
    std::vector<lv_obj_t*> imageWidgets;
    size_t shownImages = 0;

    size_t countImages() const;
    void relayout();
    void placeImages();
    void removeImages();
    void draw(lv_layer_t* layer);
    void drawField(lv_layer_t* layer, const web::Line& line, int32_t left, int32_t top, lv_color_t textColor, lv_color_t primary);
    void drawLine(lv_layer_t* layer, const web::Line& line, int32_t left, int32_t top);
    void select(uint16_t link);
    void scrollBy(int32_t delta);
    void follow();
    bool step(int direction);
    bool isLineVisible(const web::Line& line) const;
    uint16_t visibleLink(int direction) const;

    static void onDraw(lv_event_t* e);
    static void onPressed(lv_event_t* e);
    static void onLongPressed(lv_event_t* e);
    static void onClicked(lv_event_t* e);
    static void onKey(lv_event_t* e);
    static void onScroll(lv_event_t* e);
    static void onDefocused(lv_event_t* e);
    static void onSentinel(lv_event_t* e);
    static void onStep(lv_timer_t* timer);
};
