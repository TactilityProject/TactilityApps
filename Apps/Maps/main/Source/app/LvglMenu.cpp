// SPDX-License-Identifier: GPL-3.0-or-later
#include "LvglMenu.h"

#include "../platform/Platform.h"
#include "../ui/Canvas.h"

#include <lvgl/devices/keyboard.h>
#include <lvgl/fonts.h>
#include <lvgl/icons/shared.h>
#include <lvgl/lvgl.h>
#include <lvgl/widgets/list.h>
#include <lvgl/widgets/toolbar.h>
#include <lvgl_window_manager/system_bars.h>
#include <lvgl_window_manager/window_manager.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace maps {

namespace {

/** Copies text, cut at a character boundary when it doesn't fit, so the copy stays valid UTF-8 */
void copyText(char* out, size_t size, const char* text) {
    if (size == 0) {
        return;
    }
    const char* source = text != nullptr ? text : "";
    size_t length = strlen(source);
    if (length >= size) {
        length = size - 1;
        // Back to the first byte of the character that was cut, which goes too
        while (length > 0 && (static_cast<uint8_t>(source[length]) & 0xC0) == 0x80) {
            length--;
        }
    }
    memcpy(out, source, length);
    out[length] = '\0';
}

bool isBackKey(uint32_t key) {
    return key == LV_KEY_ESC || key == LV_KEY_BACKSPACE;
}

/** M opens the main menu on the map, and closes it again */
bool isMenuKey(uint32_t key) {
    return key == 'm' || key == 'M';
}

/** The widgets are built for the app's focus group, as the window manager does for a window's own widgets. */
class AppGroupScope {
public:
    AppGroupScope() : previous(lv_group_get_default()) { lv_group_set_default(lvgl_keyboard_get_app_group()); }
    ~AppGroupScope() { lv_group_set_default(previous); }

private:
    lv_group_t* previous;
};

LvglTileGridIndicator getPageIndicator(lv_obj_t*) {
    if (system_bars_get_layout() != SYSTEM_BARS_LAYOUT_SIDE) {
        return LVGL_TILE_GRID_INDICATOR_BELOW;
    }
    // The dots are on the inner side of the strip
    return system_bars_get_alignment() == SYSTEM_BARS_ALIGNMENT_RIGHT ? LVGL_TILE_GRID_INDICATOR_RIGHT : LVGL_TILE_GRID_INDICATOR_LEFT;
}

bool isVerticalSwipe(lv_obj_t*) {
    // The page buttons are up and down in the side layout
    return system_bars_get_layout() == SYSTEM_BARS_LAYOUT_SIDE;
}

bool ignoreSwipe(lv_obj_t*) {
    // A swipe down from the top of the screen opens the system menu
    return system_bars_get_layout() == SYSTEM_BARS_LAYOUT_SIDE && system_bars_is_menu_swipe_zone_pressed();
}

void onPreviousPage(void* userData) {
    lvgl_tile_grid_previous_page(static_cast<lv_obj_t*>(userData));
}

void onNextPage(void* userData) {
    lvgl_tile_grid_next_page(static_cast<lv_obj_t*>(userData));
}

/** The grid that the page buttons of the system bars change. Only used with the LVGL lock held. */
lv_obj_t* pagingGrid = nullptr;

void onPagingGridDeleted(lv_event_t* event) {
    if (pagingGrid == lv_event_get_target_obj(event)) {
        pagingGrid = nullptr;
        system_bars_set_page_button_callbacks(nullptr, nullptr, nullptr);
        system_bars_set_page_buttons_visible(false);
    }
}

void onPagingVisible(lv_obj_t* grid, bool visible) {
    if (pagingGrid != grid) {
        pagingGrid = grid;
        lv_obj_add_event_cb(grid, onPagingGridDeleted, LV_EVENT_DELETE, nullptr);
        system_bars_set_page_button_callbacks(onPreviousPage, onNextPage, grid);
    }
    system_bars_set_page_buttons_visible(visible);
}

/** A shorter window, e.g. under the statusbar, can need a second page for the tiles */
const LvglTileGridPaging SYSTEM_BARS_PAGING = {
    .get_indicator = getPageIndicator,
    .is_vertical_swipe = isVerticalSwipe,
    .ignore_swipe = ignoreSwipe,
    .on_paging_visible = onPagingVisible,
};

} // namespace

LvglMenu::~LvglMenu() {
    hide();
    largeFree(rowText);
    rowText = nullptr;
    largeFree(text);
    text = nullptr;
    for (uint8_t*& pixels : iconPixels) {
        largeFree(pixels);
        pixels = nullptr;
    }
}

void LvglMenu::attach(lv_obj_t* parent) {
    root = parent;
    panel = nullptr;
    grid = nullptr;
    textBox = nullptr;
    toast = nullptr;
    if (shown) {
        focusPending = true;
        buildLocked();
    }
    buildToastLocked();
}

void LvglMenu::detach() {
    if (grid != nullptr) {
        gridPage = lvgl_tile_grid_get_page(grid);
    }
    root = nullptr;
    panel = nullptr;
    grid = nullptr;
    textBox = nullptr;
    toast = nullptr;
    toolbar = nullptr;
    for (lv_obj_t*& button : buttonObjects) {
        button = nullptr;
    }
}

void LvglMenu::setToast(const char* message) {
    const char* wanted = message != nullptr ? message : "";
    if (strcmp(wanted, toastText) == 0) {
        return;
    }
    lvgl_lock();
    copyText(toastText, sizeof(toastText), wanted);
    buildToastLocked();
    lvgl_unlock();
}

void LvglMenu::buildToastLocked() {
    if (toast != nullptr) {
        lv_obj_delete(toast);
        toast = nullptr;
    }
    if (root == nullptr || toastText[0] == '\0') {
        return;
    }
    // A pill at the bottom, over the page; it takes no input
    toast = lv_label_create(root);
    lv_label_set_text(toast, toastText);
    lv_obj_set_style_bg_color(toast, lv_color_hex(0x202020), LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(toast, LV_OPA_90, LV_STATE_DEFAULT);
    lv_obj_set_style_text_color(toast, lv_color_white(), LV_STATE_DEFAULT);
    lv_obj_set_style_radius(toast, LV_RADIUS_CIRCLE, LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(toast, 12, LV_STATE_DEFAULT);
    lv_obj_set_style_pad_ver(toast, 6, LV_STATE_DEFAULT);
    lv_obj_set_clickable(toast, false);
    lv_obj_align(toast, LV_ALIGN_BOTTOM_MID, 0, -8);
}

void LvglMenu::showGrid(const char* text, const LvglMenuTile* items, int count, uint16_t focus, const LvglMenuButton* newButtons, int newButtonCount) {
    lvgl_lock();
    const bool update = shown && kind == Kind::Grid && grid != nullptr;
    if (!update) {
        // Events of the view this replaces mean nothing for the menu
        queueCount = 0;
    }
    newButtonCount = std::min(newButtonCount, MAX_BUTTONS);
    bool sameButtons = newButtonCount == buttonCount;
    for (int i = 0; sameButtons && i < newButtonCount; i++) {
        sameButtons = newButtons[i].action == buttons[i].action;
    }
    copyText(title, sizeof(title), text);
    tileCount = std::min(count, MAX_TILES);
    memcpy(tiles, items, sizeof(LvglMenuTile) * tileCount);
    memcpy(buttons, newButtons, sizeof(LvglMenuButton) * newButtonCount);
    buttonCount = newButtonCount;
    kind = Kind::Grid;
    shown = true;
    if (update && sameButtons) {
        // A download's percentage in the title, location on or off: the selection stays
        if (toolbar != nullptr) {
            lvgl_toolbar_set_title(toolbar, title);
        }
        lvgl_tile_grid_request_repopulate(grid, true);
    } else {
        // A new menu, or a button came or went: built again, on the tile that had the focus
        const uint16_t focused = update ? focusedTileLocked() : NO_ACTION;
        focusAction = focused != NO_ACTION ? focused : focus;
        focusPending = true;
        buildLocked();
    }
    lvgl_unlock();
}

uint16_t LvglMenu::focusedTileLocked() const {
    lv_obj_t* focused = lv_group_get_focused(lvgl_keyboard_get_app_group());
    if (grid == nullptr || focused == nullptr) {
        return NO_ACTION;
    }
    const LvglTileGridItem* item = lvgl_tile_grid_get_tile_item(grid, focused);
    return item != nullptr ? static_cast<uint16_t>(reinterpret_cast<uintptr_t>(item->user_data)) : NO_ACTION;
}

bool LvglMenu::showList(const char* titleText, const char* const* labels, const char* const* details, const char* const* descriptions,
    int count, int focus, bool newView) {
    if (rowText == nullptr) {
        rowText = static_cast<char*>(largeAlloc(static_cast<size_t>(3 * MAX_ROWS) * TEXT_LENGTH));
        if (rowText == nullptr) {
            logError("LVGL menu: no memory for the rows");
            return false;
        }
    }
    lvgl_lock();
    if (newView) {
        // Events of the view this replaces would act on the wrong rows; the new rows' own come after this
        queueCount = 0;
    }
    copyText(title, sizeof(title), titleText);
    rowCount = std::min(count, MAX_ROWS);
    for (int i = 0; i < rowCount; i++) {
        copyText(rowLabel(i), TEXT_LENGTH, labels[i]);
        copyText(rowDetail(i), TEXT_LENGTH, details != nullptr ? details[i] : nullptr);
        copyText(rowDescription(i), TEXT_LENGTH, descriptions != nullptr ? descriptions[i] : nullptr);
    }
    focusRow = focus;
    kind = Kind::List;
    shown = true;
    focusPending = true;
    buildLocked();
    lvgl_unlock();
    return true;
}

bool LvglMenu::showText(const char* titleText, const char* const* paragraphs, int count, bool newView) {
    size_t size = 0;
    for (int i = 0; i < count; i++) {
        size += strlen(paragraphs[i]) + 1;
    }
    // The new text is made first: the shown text stays valid for a rebuild (the window can come back any time)
    char* replacement = static_cast<char*>(largeAlloc(size > 0 ? size : 1));
    if (replacement == nullptr) {
        logError("LVGL menu: no memory for the text");
        return false;
    }
    char* at = replacement;
    for (int i = 0; i < count; i++) {
        const size_t length = strlen(paragraphs[i]);
        memcpy(at, paragraphs[i], length + 1);
        at += length + 1;
    }
    lvgl_lock();
    if (newView) {
        queueCount = 0;
    }
    char* old = text;
    text = replacement;
    textSize = size;
    copyText(title, sizeof(title), titleText);
    paragraphCount = count;
    kind = Kind::Text;
    shown = true;
    focusPending = true;
    buildLocked();
    lvgl_unlock();
    largeFree(old);
    return true;
}

void LvglMenu::hide() {
    if (!shown) {
        return;
    }
    lvgl_lock();
    shown = false;
    kind = Kind::None;
    deleteLocked();
    // Events of a menu that is gone mean nothing anymore
    queueCount = 0;
    lvgl_unlock();
}

bool LvglMenu::takeEvent(LvglMenuEvent& event) {
    // Not waiting while LVGL draws (a full screen takes long): an event waits for the next pass
    if (queueCount == 0 || !lvgl_try_lock(0)) {
        return false;
    }
    const bool any = queueCount > 0;
    if (any) {
        event = queue[0];
        queueCount--;
        memmove(queue, queue + 1, sizeof(LvglMenuEvent) * queueCount);
    }
    lvgl_unlock();
    return any;
}

void LvglMenu::dropEvents() {
    lvgl_lock();
    queueCount = 0;
    lvgl_unlock();
}

void LvglMenu::push(LvglMenuEvent::Kind eventKind, uint16_t value, int16_t row) {
    if (queueCount < QUEUE_SIZE) {
        queue[queueCount++] = { eventKind, value, row };
    }
}

void LvglMenu::deleteLocked() {
    if (grid != nullptr) {
        gridPage = lvgl_tile_grid_get_page(grid);
    }
    if (panel != nullptr) {
        lv_obj_delete(panel);
    }
    panel = nullptr;
    grid = nullptr;
    textBox = nullptr;
    toolbar = nullptr;
    for (lv_obj_t*& button : buttonObjects) {
        button = nullptr;
    }
}

void LvglMenu::buildLocked() {
    deleteLocked();
    if (root == nullptr || kind == Kind::None) {
        return;
    }
    AppGroupScope scope;
    // A plain panel over the map image, in the theme's background
    panel = lv_obj_create(root);
    lv_obj_set_size(panel, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_all(panel, 0, LV_STATE_DEFAULT);
    lv_obj_set_style_pad_row(panel, 0, LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(panel, 0, LV_STATE_DEFAULT);
    lv_obj_set_style_radius(panel, 0, LV_STATE_DEFAULT);
    lv_obj_set_scrollable(panel, false);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    // The panel is newer than a toast that is shown: the toast goes back on top
    if (toast != nullptr) {
        lv_obj_move_foreground(toast);
    }

    toolbar = window_manager_toolbar_create(panel, app, title);
    lvgl_toolbar_set_nav_action(toolbar, LV_SYMBOL_LEFT, onBack, this);
    for (int i = 0; i < MAX_BUTTONS; i++) {
        buttonObjects[i] = nullptr;
        if (kind == Kind::Grid && i < buttonCount) {
            // Toolbar actions are square: an icon, as the toolbar's own back button has
            lv_obj_t* button = lvgl_toolbar_add_text_button_action(toolbar, buttons[i].icon, onToolbarButton, this);
            lv_obj_t* glyph = lv_obj_get_child(button, 0);
            if (glyph != nullptr) {
                lv_obj_set_style_text_font(glyph, lvgl_get_shared_icon_default_font(), LV_STATE_DEFAULT);
            }
            lv_obj_set_user_data(button, reinterpret_cast<void*>(static_cast<uintptr_t>(buttons[i].action)));
            lv_obj_add_event_cb(button, onGridToolbarKey, LV_EVENT_KEY, this);
            buttonObjects[i] = button;
        }
    }

    if (kind == Kind::Grid) {
        LvglTileGridConfig config {};
        config.style = LVGL_TILE_GRID_STYLE_TILE;
        config.icon_color = LVGL_TILE_GRID_ICON_COLOR_DEFAULT;
        config.swipe_navigation = true;
        config.paging = &SYSTEM_BARS_PAGING;
        config.page = gridPage;
        config.callbacks.collect = collectTiles;
        config.callbacks.on_clicked = onTileClicked;
        config.callbacks.on_key = onTileKey;
        config.callbacks.user_data = this;
        grid = lvgl_tile_grid_create(panel, &config);
        if (grid != nullptr && focusPending && focusAction != NO_ACTION) {
            char id[8];
            snprintf(id, sizeof(id), "%u", focusAction);
            lv_obj_t* tile = lvgl_tile_grid_find_tile(grid, id);
            if (tile != nullptr) {
                lv_group_focus_obj(tile);
            }
        }
    } else if (kind == Kind::Text) {
        buildText(panel);
    } else {
        lv_obj_t* list = lvgl_list_create(panel);
        lv_obj_set_width(list, LV_PCT(100));
        lv_obj_set_flex_grow(list, 1);
        lv_obj_t* focused = nullptr;
        for (int i = 0; i < rowCount; i++) {
            lv_obj_t* button = lvgl_list_add_button(list, nullptr, rowLabel(i));
            lv_obj_set_user_data(button, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
            lv_obj_add_event_cb(button, onRowClicked, LV_EVENT_CLICKED, this);
            lv_obj_add_event_cb(button, onKey, LV_EVENT_KEY, this);
            if (rowDetail(i)[0] != '\0') {
                lv_obj_t* detail = lv_label_create(button);
                lv_label_set_text(detail, rowDetail(i));
                lv_obj_set_style_text_color(detail, lv_theme_get_color_secondary(detail), LV_STATE_DEFAULT);
            }
            if (rowDescription(i)[0] != '\0') {
                // What the row does, on a line of its own under the label and the detail
                lv_obj_set_flex_flow(button, LV_FLEX_FLOW_ROW_WRAP);
                if (lv_obj_t* label = lv_obj_get_child(button, 0)) {
                    lv_obj_set_flex_grow(label, 1);
                }
                lv_obj_t* description = lv_label_create(button);
                lv_obj_set_width(description, LV_PCT(100));
                lv_label_set_long_mode(description, LV_LABEL_LONG_MODE_WRAP);
                lv_label_set_text(description, rowDescription(i));
                lv_obj_set_style_text_font(description, lvgl_get_text_font(FONT_SIZE_SMALL), LV_STATE_DEFAULT);
            }
            if (focused == nullptr || i == focusRow) {
                focused = button;
            }
        }
        lvgl_list_hide_last_divider(list);
        if (focused != nullptr && focusPending) {
            lv_group_focus_obj(focused);
            lv_obj_scroll_to_view(focused, LV_ANIM_OFF);
        }
    }
    focusPending = false;
}

const lv_image_dsc_t* LvglMenu::iconImage(MenuIcon icon) {
    const int index = static_cast<int>(icon);
    if (icon == MenuIcon::None || index >= ICON_KINDS) {
        return nullptr;
    }
    const int size = static_cast<int>(lvgl_tile_grid_get_tile_icon_size());
    if (size != iconSize) {
        // Another theme scale: every icon is drawn again
        for (uint8_t*& pixels : iconPixels) {
            largeFree(pixels);
            pixels = nullptr;
        }
        iconSize = size;
    }
    if (iconPixels[index] == nullptr && size > 0) {
        const size_t count = static_cast<size_t>(size) * size;
        auto* rgb = static_cast<uint16_t*>(largeAlloc(count * sizeof(uint16_t)));
        auto* alpha = static_cast<uint8_t*>(largeAlloc(count));
        if (rgb == nullptr || alpha == nullptr) {
            largeFree(rgb);
            largeFree(alpha);
            return nullptr;
        }
        memset(rgb, 0, count * sizeof(uint16_t));
        Canvas canvas;
        canvas.pixels = rgb;
        canvas.width = size;
        canvas.height = size;
        // Drawn white on black, the brightness is the coverage: the tile paints it in its icon colour
        drawMenuIcon(canvas, icon, size / 2, size / 2, size, 0xFFFF);
        for (size_t i = 0; i < count; i++) {
            alpha[i] = static_cast<uint8_t>(((rgb[i] >> 5) & 0x3F) * 255 / 63);
        }
        largeFree(rgb);
        iconPixels[index] = alpha;
        lv_image_dsc_t& image = icons[index];
        image = {};
        image.header.magic = LV_IMAGE_HEADER_MAGIC;
        image.header.cf = LV_COLOR_FORMAT_A8;
        image.header.w = static_cast<uint32_t>(size);
        image.header.h = static_cast<uint32_t>(size);
        image.header.stride = static_cast<uint32_t>(size);
        image.data = alpha;
        image.data_size = static_cast<uint32_t>(count);
    }
    return iconPixels[index] != nullptr ? &icons[index] : nullptr;
}

void LvglMenu::collectTiles(lv_obj_t* grid, void* userData) {
    auto* self = static_cast<LvglMenu*>(userData);
    for (int i = 0; i < self->tileCount; i++) {
        const LvglMenuTile& tile = self->tiles[i];
        char id[8];
        snprintf(id, sizeof(id), "%u", tile.action);
        LvglTileGridItem item {};
        item.id = id;
        item.name = tile.label;
        item.highlighted = tile.highlighted;
        item.image = self->iconImage(tile.icon);
        item.image_recolor = true;
        item.user_data = reinterpret_cast<void*>(static_cast<uintptr_t>(tile.action));
        lvgl_tile_grid_add_item(grid, &item);
    }
}

void LvglMenu::onTileClicked(lv_obj_t*, const LvglTileGridItem* item, void* userData) {
    auto* self = static_cast<LvglMenu*>(userData);
    self->push(LvglMenuEvent::Kind::Chosen, static_cast<uint16_t>(reinterpret_cast<uintptr_t>(item->user_data)));
}

void LvglMenu::onTileKey(lv_obj_t*, const LvglTileGridItem*, uint32_t key, void* userData) {
    if (isBackKey(key) || isMenuKey(key)) {
        static_cast<LvglMenu*>(userData)->push(LvglMenuEvent::Kind::Back, 0);
    }
}

void LvglMenu::onGridToolbarKey(lv_event_t* event) {
    const uint32_t key = lv_event_get_key(event);
    if (isBackKey(key) || isMenuKey(key)) {
        static_cast<LvglMenu*>(lv_event_get_user_data(event))->push(LvglMenuEvent::Kind::Back, 0);
    }
}

void LvglMenu::onBack(lv_event_t* event) {
    static_cast<LvglMenu*>(lv_event_get_user_data(event))->push(LvglMenuEvent::Kind::Back, 0);
}

void LvglMenu::onToolbarButton(lv_event_t* event) {
    auto* self = static_cast<LvglMenu*>(lv_event_get_user_data(event));
    const void* data = lv_obj_get_user_data(lv_event_get_current_target_obj(event));
    self->push(LvglMenuEvent::Kind::Chosen, static_cast<uint16_t>(reinterpret_cast<uintptr_t>(data)));
}

void LvglMenu::onRowClicked(lv_event_t* event) {
    auto* self = static_cast<LvglMenu*>(lv_event_get_user_data(event));
    const auto row = static_cast<uint16_t>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(lv_event_get_current_target_obj(event))));
    self->push(LvglMenuEvent::Kind::Chosen, row);
}

void LvglMenu::onKey(lv_event_t* event) {
    auto* self = static_cast<LvglMenu*>(lv_event_get_user_data(event));
    const uint32_t key = lv_event_get_key(event);
    if (isBackKey(key)) {
        self->push(LvglMenuEvent::Kind::Back, 0);
        return;
    }
    // Keys a page may use on its rows: Delete and X delete, R renames
    if (key == LV_KEY_DEL || key == 'x' || key == 'X' || key == 'r' || key == 'R') {
        lv_obj_t* target = lv_event_get_current_target_obj(event);
        const void* data = lv_obj_get_user_data(target);
        const auto row = static_cast<int16_t>(reinterpret_cast<intptr_t>(data));
        self->push(LvglMenuEvent::Kind::Key, static_cast<uint16_t>(key == LV_KEY_DEL ? 0x7F : key), row);
    }
}

void LvglMenu::buildText(lv_obj_t* parent) {
    // One scrolling box with a label per paragraph; the box takes the keys, so W/S and the arrows scroll it
    textBox = lv_obj_create(parent);
    lv_obj_set_width(textBox, LV_PCT(100));
    lv_obj_set_flex_grow(textBox, 1);
    lv_obj_set_style_border_width(textBox, 0, LV_STATE_DEFAULT);
    lv_obj_set_style_radius(textBox, 0, LV_STATE_DEFAULT);
    lv_obj_set_flex_flow(textBox, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(textBox, LV_DIR_VER);
    const char* at = text;
    for (int i = 0; i < paragraphCount; i++) {
        const bool heading = at[0] == '#';
        lv_obj_t* label = lv_label_create(textBox);
        lv_obj_set_width(label, LV_PCT(100));
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
        lv_label_set_text(label, heading ? at + 1 : (at[0] == '\0' ? " " : at));
        if (heading) {
            lv_obj_set_style_text_color(label, lv_theme_get_color_primary(label), LV_STATE_DEFAULT);
        }
        at += strlen(at) + 1;
    }
    lv_group_add_obj(lv_group_get_default(), textBox);
    lv_obj_add_event_cb(textBox, onTextKey, LV_EVENT_KEY, this);
    if (focusPending) {
        lv_group_focus_obj(textBox);
    }
}

void LvglMenu::onTextKey(lv_event_t* event) {
    auto* self = static_cast<LvglMenu*>(lv_event_get_user_data(event));
    const uint32_t key = lv_event_get_key(event);
    if (self->textBox == nullptr) {
        return;
    }
    const int32_t step = lv_font_get_line_height(lv_obj_get_style_text_font(self->textBox, LV_PART_MAIN)) * 3;
    if (key == LV_KEY_UP || key == LV_KEY_LEFT || key == LV_KEY_PREV || key == 'w' || key == 'W') {
        lv_obj_scroll_by_bounded(self->textBox, 0, step, LV_ANIM_ON);
    } else if (key == LV_KEY_DOWN || key == LV_KEY_RIGHT || key == LV_KEY_NEXT || key == 's' || key == 'S') {
        lv_obj_scroll_by_bounded(self->textBox, 0, -step, LV_ANIM_ON);
    } else if (isBackKey(key) || key == LV_KEY_ENTER || key == ' ') {
        self->push(LvglMenuEvent::Kind::Back, 0);
    }
}

} // namespace maps
