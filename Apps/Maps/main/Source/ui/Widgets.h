// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Canvas.h"

#include <algorithm>
#include <cstdint>

namespace maps {

/** Key code points, the same values as Tactility's CodePoint (tactility/drivers/keyboard.h). */
namespace keys {
constexpr uint32_t ENTER = 10;
constexpr uint32_t ESCAPE = 0x1B;
constexpr uint32_t BACKSPACE = '\b';
constexpr uint32_t DELETE = 0x7F;
constexpr uint32_t TAB = '\t';
constexpr uint32_t LEFT = 0x2190;
constexpr uint32_t UP = 0x2191;
constexpr uint32_t RIGHT = 0x2192;
constexpr uint32_t DOWN = 0x2193;
constexpr uint32_t YES = 0x2713;
constexpr uint32_t NO = 0x2717;
constexpr uint32_t FOCUS_NEXT = 0x21E5;
constexpr uint32_t FOCUS_PREVIOUS = 0x21E4;
} // namespace keys

struct Rect {
    int x;
    int y;
    int width;
    int height;

    bool contains(int px, int py) const { return px >= x && py >= y && px < x + width && py < y + height; }
};

/** What an input did to a list or dialog. */
enum class UiAction : uint8_t {
    None,
    Moved,
    Chosen,
    Back,
    Delete
};

/** A button with a text label, highlighted when focused. */
void drawButton(Canvas& canvas, Font& font, const UiTheme& theme, const Rect& rect, const char* label, bool focused, bool danger = false);

/** The buttons of a screen header: < goes back one level, the check mark chooses the highlighted row. */
struct HeaderLayout {
    Rect bar;
    Rect back;
    Rect select;
};

/** A header bar of height pixels across width at x, y: back button, title, and a select button when hasSelect. */
HeaderLayout headerLayout(int x, int y, int width, int height);
void drawHeader(Canvas& canvas, Font& font, const UiTheme& theme, const HeaderLayout& header, const char* title, bool hasSelect);

/**
 * A list with a highlighted row, either full screen or a popup in the middle of the screen, both under a header with
 * a back button (<), the title and a select button (a check mark) that chooses the highlighted row. Full screen lists
 * have a hint line at the bottom. Rows are at least the font's line height plus padding, about six fit a 240 px
 * screen.
 */
class ListView {
public:
    /** The longest list is the region catalog: 62 regions in North America, plus "All of ...". */
    static constexpr int MAX_ITEMS = 72;
    static constexpr int TEXT_LENGTH = 64;

    void clear();
    void setTitle(const char* text);
    /** The hint at the bottom of a full screen list. A '\n' starts a second line. */
    void setHint(const char* text);
    /** Adds a row with a label and an optional detail on the right. Returns its index, -1 when full. */
    int add(const char* label, const char* detail = "");
    void setDetail(int index, const char* detail);
    /**
     * One short line per row, in row order, shown under the row's label in a smaller line of its own (rows are that
     * much taller while descriptions are set). The texts must outlive the list.
     */
    void setDescriptions(const char* const* texts, int count);
    /** The scroll position in pixels, to keep it when a list is filled again (restoreScroll after layout). */
    int scrollTop() const { return firstVisible * rowPixels + offset; }
    void restoreScroll(int pixels);
    int count() const { return itemCount; }
    /** A row's texts (for tests). */
    const char* label(int index) const { return items[index].label; }
    const char* detail(int index) const { return items[index].detail; }
    /** A row's description (setDescriptions), null when it has none. */
    const char* description(int index) const {
        return descriptions != nullptr && index < descriptionCount ? descriptions[index] : nullptr;
    }
    int selected() const { return selection; }
    const char* titleText() const { return title; }
    /** Moves the selection without showing the highlight. */
    void select(int index);
    /**
     * Whether the highlight shows. A list opens without one: keys and the trackball show it, touch never does, so a
     * finger scrolls the list and taps rows directly.
     */
    bool isHighlighted() const { return highlighted; }
    /** clear() keeps it, so a list filled again keeps its highlight; a list that opens calls setHighlighted(false). */
    void setHighlighted(bool value) { highlighted = value; }
    /** Scrolls the rows by a number of rows, leaving the selection where it is. */
    void scrollBy(int rows);
    /** Scrolls by pixels, following a finger (a part-row shows at the edges of a full screen list). */
    void scrollPixels(int pixels);

    void layoutFullScreen(int width, int height, Font& font);
    void draw(Canvas& canvas, Font& font, const UiTheme& theme);

    /**
     * W/S, arrows and focus keys move, Enter and Space choose, Esc and Backspace go back, Del and X delete. Without a
     * highlight the first moving key or Enter only shows it on the first visible row.
     */
    UiAction handleKey(uint32_t key);
    /** A tap on a row chooses it, the check mark the highlighted row; < and a tap outside a popup go back. */
    UiAction handleTap(int x, int y);
    /** Trackball steps move the selection and show the highlight. */
    UiAction move(int rows);
    /** The row at a screen position, -1 when there is none. */
    int rowAt(int x, int y) const;
    const Rect& bounds() const { return frame; }
    int rowHeight() const { return rowPixels; }
    /** For tests: the rectangle of a visible row (the highlight's size), false when the row is not visible. */
    bool rowRect(int index, Rect& rect) const;
    /** For tests: the rows that show at once, and the header's back and select areas. */
    int visibleRowCount() const { return std::min(visibleRows, itemCount); }
    const Rect& backRect() const { return header.back; }
    const Rect& selectRect() const { return header.select; }

private:
    void keepVisible();
    int hintLines() const;

    struct Item {
        char label[TEXT_LENGTH];
        char detail[TEXT_LENGTH];
    };

    Item items[MAX_ITEMS] {};
    int itemCount = 0;
    int selection = 0;
    int firstVisible = 0;
    /** Pixels the list is scrolled past the top of firstVisible (0 .. rowPixels - 1). */
    int offset = 0;
    int visibleRows = 1;
    bool highlighted = false;
    char title[TEXT_LENGTH] = "";
    char hint[TEXT_LENGTH * 2] = "";
    Rect frame {};
    HeaderLayout header {};
    const char* const* descriptions = nullptr;
    int descriptionCount = 0;
    int rowPixels = 24;
    int listTop = 0;
    bool fullScreen = true;
};

} // namespace maps
