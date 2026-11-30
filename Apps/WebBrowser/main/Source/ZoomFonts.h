#pragma once

#include <lvgl.h>

#include <string>

struct BinFont;

/**
 * Page fonts at a zoom level, generated from a TrueType file. Without them (100%, or when generating fails) the
 * page uses the system fonts.
 */
class ZoomFonts {
public:
    ~ZoomFonts() { clear(); }

    /**
     * Replaces the fonts. Generating takes a moment: call without the LVGL lock.
     * Nothing may use the previous fonts during or after the call.
     */
    void load(const std::string& ttfPath, int percent);

    /** @return the zoomed font, or NULL for the system font */
    const lv_font_t* getBody() const { return body.font; }
    const lv_font_t* getHeading() const { return heading.font; }

private:
    struct Font {
        BinFont* data = nullptr;
        lv_font_t* font = nullptr;
    };

    Font body;
    Font heading;

    void clear();
};
