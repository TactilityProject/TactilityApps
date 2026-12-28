// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../ui/MenuIcons.h"

#include <app/instance.h>
#include <lvgl.h>
#include <lvgl/widgets/tile_grid.h>

#include <atomic>
#include <cstdint>

namespace maps {

/** A tile of the LVGL main menu. */
struct LvglMenuTile {
    uint16_t action;
    MenuIcon icon;
    char label[28];
    /** Shown in the theme's secondary colour: something is on (location, a recording). */
    bool highlighted;
};

/** An icon button in the main menu's toolbar, right of the title: a glyph of the shared icon font (lvgl/icons/shared.h). */
struct LvglMenuButton {
    uint16_t action;
    const char* icon;
};

/**
 * What the user did in the LVGL menu: chose a tile (value: its action) or a list row (value: its index), went back, or
 * pressed a key on a list row that the page may use (value: the key, row: the row).
 */
struct LvglMenuEvent {
    enum class Kind : uint8_t { None, Chosen, Back, Key };
    Kind kind = Kind::None;
    uint16_t value = 0;
    int16_t row = -1;
};

/**
 * The map's menus and pages as LVGL widgets, over the map image, one at a time: the main menu as Tactility's tile
 * grid under a toolbar, lists (the smaller menus, and the pages Maps, Settings, Waypoints...) under a toolbar, and a
 * page of text (About). Only with the LVGL output.
 *
 * The map task calls show and hide under no lock: they take the LVGL lock. The widgets' events come on the LVGL task
 * and are queued; the map task takes them with takeEvent(). While a menu is shown, LVGL reads the keys, the trackball
 * and touch, so the map must not read them (MapView skips its input then).
 *
 * The window manager deletes the window's widgets while another window covers the map: attach() and detach() follow
 * it, and a menu that was shown is built again when the window returns.
 */
class LvglMenu {
public:
    static constexpr int MAX_TILES = 16;
    /** As many as a ListView holds (the region catalog is the longest). */
    static constexpr int MAX_ROWS = 72;
    /** As long as a ListView's texts (63 bytes and the terminator) */
    static constexpr int TEXT_LENGTH = 64;
    static constexpr uint16_t NO_ACTION = 0xFFFF;

    ~LvglMenu();

    /** The app of the window. Call it before attach(). */
    void setApp(AppInstanceId instanceId) { app = instanceId; }

    /** The window's widgets were built: the menu goes on root. Under the LVGL lock. */
    void attach(lv_obj_t* root);
    /** The window's widgets are gone. Under the LVGL lock. */
    void detach();

    /**
     * Shows the main menu, or updates it when it is shown (the selection stays). The focus goes to the tile of
     * focusAction when it is a new menu. The buttons go in the toolbar, in this order.
     */
    void showGrid(const char* title, const LvglMenuTile* tiles, int count, uint16_t focusAction, const LvglMenuButton* buttons, int buttonCount);
    /**
     * Shows a list of rows, each a label, an optional detail and an optional description under the label, with the
     * focus on focusRow. Replaces what is shown. newView: it replaces another page or menu, whose queued events are
     * dropped; otherwise the same page is filled again and its events stay.
     * @return false when there was no memory for the rows: what was shown stays
     */
    bool showList(const char* title, const char* const* labels, const char* const* details, const char* const* descriptions, int count,
        int focusRow, bool newView);
    /**
     * Shows paragraphs of text under a toolbar; a paragraph that starts with '#' is a heading. Replaces what is shown.
     * newView as for showList().
     * @return false when there was no memory for the text: what was shown stays
     */
    bool showText(const char* title, const char* const* paragraphs, int count, bool newView);
    void hide();
    bool isShown() const { return shown; }
    /** A short message over whatever is shown, until it is set to null or empty. */
    void setToast(const char* text);
    bool takeEvent(LvglMenuEvent& event);
    /** Drops the queued events, e.g. when a dialog opens over the menu. */
    void dropEvents();

private:
    enum class Kind : uint8_t { None, Grid, List, Text };

    void buildLocked();
    void deleteLocked();
    void push(LvglMenuEvent::Kind kind, uint16_t value, int16_t row = -1);
    void buildText(lv_obj_t* parent);
    void buildToastLocked();
    const lv_image_dsc_t* iconImage(MenuIcon icon);

    static void onBack(lv_event_t* event);
    static void onToolbarButton(lv_event_t* event);
    /** The action of the focused tile, NO_ACTION when the focus is elsewhere. Under the LVGL lock. */
    uint16_t focusedTileLocked() const;
    static void onRowClicked(lv_event_t* event);
    static void onKey(lv_event_t* event);
    /** The keys of the main menu's toolbar buttons: the back keys and M close the menu */
    static void onGridToolbarKey(lv_event_t* event);
    static void onTextKey(lv_event_t* event);
    static void collectTiles(lv_obj_t* grid, void* userData);
    static void onTileClicked(lv_obj_t* grid, const LvglTileGridItem* item, void* userData);
    static void onTileKey(lv_obj_t* grid, const LvglTileGridItem* item, uint32_t key, void* userData);

    AppInstanceId app = 0;
    lv_obj_t* root = nullptr;
    lv_obj_t* panel = nullptr;
    lv_obj_t* grid = nullptr;
    std::atomic<bool> shown = false;
    Kind kind = Kind::None;
    /** Set when the next build should focus focusAction. */
    bool focusPending = false;

    char title[TEXT_LENGTH] = "";
    LvglMenuTile tiles[MAX_TILES] {};
    int tileCount = 0;
    uint16_t focusAction = NO_ACTION;
    /** The page of the main menu, shown again when the grid is built again (e.g. back from a submenu) */
    uint32_t gridPage = 0;
    static constexpr int MAX_BUTTONS = 3;
    LvglMenuButton buttons[MAX_BUTTONS] {};
    int buttonCount = 0;
    lv_obj_t* buttonObjects[MAX_BUTTONS] {};
    lv_obj_t* toolbar = nullptr;
    /** MAX_ROWS labels, MAX_ROWS details, then MAX_ROWS descriptions, in PSRAM: the output that owns the menu is on the app task's stack. */
    char* rowText = nullptr;
    char* rowLabel(int row) { return rowText + static_cast<size_t>(row) * TEXT_LENGTH; }
    char* rowDetail(int row) { return rowText + static_cast<size_t>(MAX_ROWS + row) * TEXT_LENGTH; }
    char* rowDescription(int row) { return rowText + static_cast<size_t>(2 * MAX_ROWS + row) * TEXT_LENGTH; }
    int rowCount = 0;
    int focusRow = 0;
    /** The text page: paragraphs one after the other, each ended by a NUL. */
    char* text = nullptr;
    size_t textSize = 0;
    int paragraphCount = 0;
    lv_obj_t* textBox = nullptr;
    char toastText[TEXT_LENGTH] = "";
    lv_obj_t* toast = nullptr;

    /** A8 masks of the icons, drawn on first use at the tile grid's icon size, painted in the theme's icon colour. */
    static constexpr int ICON_KINDS = 16;
    lv_image_dsc_t icons[ICON_KINDS] {};
    uint8_t* iconPixels[ICON_KINDS] {};
    int iconSize = 0;

    /** Filled by the LVGL task, emptied by the map task, both under the LVGL lock. */
    static constexpr int QUEUE_SIZE = 8;
    LvglMenuEvent queue[QUEUE_SIZE] {};
    std::atomic<int> queueCount = 0;
};

} // namespace maps
