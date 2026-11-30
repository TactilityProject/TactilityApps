#include "PageView.h"
#include "Charset.h"

#include <lvgl/fonts.h>
#include <lvgl/lvgl.h>

using namespace web;

namespace {

constexpr int32_t MARGIN = 4;

const lv_font_t* systemFont(FontRole role) {
    return lvgl_get_text_font(role == FontRole::Heading ? FONT_SIZE_LARGE : FONT_SIZE_DEFAULT);
}

void drawText(lv_layer_t* layer, const std::string& text, const lv_font_t* font, lv_color_t color, lv_opa_t opacity,
    bool underline, const lv_area_t& area) {
    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.font = font;
    dsc.color = color;
    dsc.opa = opacity;
    dsc.text = text.c_str();
    // The text doesn't outlive this call
    dsc.text_local = 1;
    dsc.flag = LV_TEXT_FLAG_EXPAND;
    if (underline) dsc.decor = LV_TEXT_DECOR_UNDERLINE;
    lv_draw_label(layer, &dsc, &area);
}

void fill(lv_layer_t* layer, lv_color_t color, lv_opa_t opacity, const lv_area_t& area) {
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = color;
    dsc.bg_opa = opacity;
    lv_draw_rect(layer, &dsc, &area);
}

}

bool pageFontHasGlyph(uint32_t codepoint, void*) {
    lv_font_glyph_dsc_t dsc;
    return lv_font_get_glyph_dsc(systemFont(FontRole::Body), &dsc, codepoint, 0) && !dsc.is_placeholder;
}

const lv_font_t* LvglMeasurer::font(FontRole role) const {
    const lv_font_t* zoomed = role == FontRole::Heading ? headingFont : bodyFont;
    return zoomed != nullptr ? zoomed : systemFont(role);
}

int32_t LvglMeasurer::width(uint32_t codepoint, FontRole font) const {
    return lv_font_get_glyph_width(this->font(font), codepoint, 0);
}

int32_t LvglMeasurer::lineHeight(FontRole font) const {
    return lv_font_get_line_height(this->font(font)) + 2;
}

bool LvglMeasurer::imageSize(uint16_t image, int32_t& width, int32_t& height) const {
    const lv_image_dsc_t* descriptor = page != nullptr ? page->getImage(image) : nullptr;
    if (descriptor == nullptr) return false;
    width = descriptor->header.w;
    height = descriptor->header.h;
    return true;
}

void PageView::setCallbacks(LinkCallback follow, Callback selectionChanged, Callback back, ImageCallback imageLongPressed,
    void* userData) {
    imageCallback = imageLongPressed;
    followCallback = follow;
    selectionCallback = selectionChanged;
    backCallback = back;
    callbackData = userData;
}

void PageView::create(lv_obj_t* parent) {
    // Deleting the previous widgets may have moved the focus
    hadFocus = false;
    lv_group_t* group = lv_group_get_default();

    // Two invisible widgets around the page turn "focus next/previous" into "next/previous link"
    auto createSentinel = [this, parent, group] {
        lv_obj_t* sentinel = lv_obj_create(parent);
        lv_obj_remove_style_all(sentinel);
        lv_obj_set_size(sentinel, 0, 0);
        lv_obj_add_flag(sentinel, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_add_event_cb(sentinel, onSentinel, LV_EVENT_FOCUSED, this);
        if (group != nullptr) lv_group_add_obj(group, sentinel);
        return sentinel;
    };

    before = createSentinel();

    view = lv_obj_create(parent);
    lv_obj_remove_style_all(view);
    lv_obj_set_width(view, LV_PCT(100));
    lv_obj_set_flex_grow(view, 1);
    lv_obj_set_style_pad_left(view, MARGIN, 0);
    lv_obj_set_style_pad_right(view, MARGIN, 0);
    lv_obj_set_scroll_dir(view, LV_DIR_VER);
    lv_obj_remove_flag(view, LV_OBJ_FLAG_SCROLL_WITH_ARROW);
    lv_obj_remove_flag(view, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    lv_obj_add_event_cb(view, onKey, LV_EVENT_KEY, this);
    lv_obj_add_event_cb(view, onScroll, LV_EVENT_SCROLL, this);
    lv_obj_add_event_cb(view, onDefocused, LV_EVENT_DEFOCUSED, this);
    if (group != nullptr) lv_group_add_obj(group, view);

    canvas = lv_obj_create(view);
    lv_obj_remove_style_all(canvas);
    lv_obj_set_size(canvas, LV_PCT(100), 0);
    lv_obj_add_flag(canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(canvas, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(canvas, onDraw, LV_EVENT_DRAW_MAIN, this);
    lv_obj_add_event_cb(canvas, onClicked, LV_EVENT_SHORT_CLICKED, this);
    lv_obj_add_event_cb(canvas, onPressed, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(canvas, onLongPressed, LV_EVENT_LONG_PRESSED, this);

    after = createSentinel();

    lv_obj_update_layout(view);
    layout.reset(lv_obj_get_content_width(view), &measurer);
    shownImages = countImages();
    refresh();
    if (group != nullptr) lv_group_focus_obj(view);
}

void PageView::destroy() {
    if (view != nullptr) wantedScroll = getScroll();
    if (stepTimer != nullptr) lv_timer_delete(stepTimer);
    stepTimer = nullptr;
    view = nullptr;
    canvas = nullptr;
    // Deleted with their parent
    imageWidgets.clear();
    before = nullptr;
    after = nullptr;
    hadFocus = false;
}

void PageView::focus() {
    if (view != nullptr && lv_group_get_default() != nullptr) lv_group_focus_obj(view);
}

size_t PageView::countImages() const {
    size_t count = 0;
    for (size_t i = 0; page != nullptr && i < page->images.size(); i++) {
        if (page->getImage(i) != nullptr) count++;
    }
    return count;
}

/** Widgets refer to the pixels of their page, so they must go before the page does */
void PageView::removeImages() {
    for (lv_obj_t* widget : imageWidgets) {
        if (widget != nullptr) lv_obj_delete(widget);
    }
    imageWidgets.clear();
}

/** Lays out again after pictures arrived, keeping what is at the top of the screen there */
void PageView::relayout() {
    const int32_t scroll = getScroll();
    const size_t top = layout.lineAt(scroll);
    const bool anchored = scroll > 0 && top < layout.getLines().size();
    const uint32_t block = anchored ? layout.getLines()[top].block : 0;
    const int32_t within = anchored ? scroll - layout.getLines()[layout.lineOfBlock(block)].y : 0;

    layout.reset(layout.getWidth(), &measurer);
    layout.update(page->document);
    lv_obj_set_height(canvas, layout.getHeight());
    const size_t line = layout.lineOfBlock(block);
    if (anchored && line < layout.getLines().size()) scrollTo(layout.getLines()[line].y + within);
}

void PageView::placeImages() {
    for (const Line& line : layout.getLines()) {
        if (line.imageWidth == 0 || page->document.getBlocks()[line.block].kind != BlockKind::Image) continue;
        const uint16_t image = page->document.getBlocks()[line.block].image;
        if (image >= imageWidgets.size()) imageWidgets.resize(image + 1, nullptr);
        if (imageWidgets[image] == nullptr) {
            imageWidgets[image] = lv_image_create(canvas);
            lv_image_set_src(imageWidgets[image], page->getImage(image));
        }
        lv_obj_set_pos(imageWidgets[image], line.x, line.y + 2);
    }
}

void PageView::releaseResources() {
    removeImages();
}

void PageView::setFonts(const lv_font_t* body, const lv_font_t* heading) {
    // The same part of the page stays on screen, roughly
    const int32_t height = layout.getHeight();
    const int32_t scroll = getScroll();
    measurer.bodyFont = body;
    measurer.headingFont = heading;
    if (view == nullptr || page == nullptr) return;
    layout.reset(layout.getWidth(), &measurer);
    shownImages = countImages();
    refresh();
    if (height > 0) scrollTo(static_cast<int32_t>(static_cast<int64_t>(scroll) * layout.getHeight() / height));
}

void PageView::setPage(const std::shared_ptr<Page>& newPage, int32_t scroll) {
    removeImages();
    page = newPage;
    measurer.page = page.get();
    selected = NO_LINK;
    wantedScroll = scroll;
    if (view == nullptr) return;
    layout.reset(lv_obj_get_content_width(view), &measurer);
    shownImages = countImages();
    lv_obj_set_height(canvas, 0);
    lv_obj_scroll_to(view, 0, 0, LV_ANIM_OFF);
    refresh();
    if (selectionCallback != nullptr) selectionCallback(callbackData);
}

void PageView::refresh() {
    if (view == nullptr || page == nullptr) return;
    const size_t images = countImages();
    if (images != shownImages) {
        shownImages = images;
        relayout();
    }
    layout.update(page->document);
    lv_obj_set_height(canvas, layout.getHeight());
    placeImages();
    lv_obj_invalidate(canvas);
    if (wantedScroll > 0) {
        lv_obj_update_layout(view);
        if (layout.getHeight() >= wantedScroll + lv_obj_get_height(view) || page->complete) {
            const int32_t target = wantedScroll;
            wantedScroll = 0;
            scrollTo(target);
        }
    }
}

int32_t PageView::getScroll() const {
    return view != nullptr ? lv_obj_get_scroll_y(view) : wantedScroll;
}

void PageView::scrollTo(int32_t y) {
    if (view == nullptr) return;
    lv_obj_update_layout(view);
    const int32_t maximum = layout.getHeight() - lv_obj_get_height(view);
    if (y > maximum) y = maximum;
    if (y < 0) y = 0;
    lv_obj_scroll_to(view, 0, y, LV_ANIM_OFF);
    lv_obj_invalidate(view);
}

void PageView::scrollBy(int32_t delta) {
    scrollTo(getScroll() + delta);
}

void PageView::scrollPage(int direction) {
    if (view == nullptr) return;
    // One line stays, to not lose the place
    scrollBy(direction * (lv_obj_get_height(view) - measurer.lineHeight(FontRole::Body)));
}

bool PageView::scrollToAnchor(const std::string& name) {
    if (page == nullptr || view == nullptr) return false;
    const int32_t block = page->document.findAnchor(name);
    if (block < 0) return false;
    const size_t line = layout.lineOfBlock(static_cast<uint32_t>(block));
    if (line >= layout.getLines().size()) return false;
    wantedScroll = 0;
    scrollTo(layout.getLines()[line].y);
    return true;
}

std::string PageView::getSelectedUrl() const {
    if (page == nullptr || selected >= page->document.getLinkCount()) return "";
    return page->document.getLink(selected);
}

void PageView::select(uint16_t link) {
    selected = link;
    if (canvas != nullptr) lv_obj_invalidate(canvas);
    if (selectionCallback != nullptr) selectionCallback(callbackData);
}

void PageView::follow() {
    const uint16_t field = page != nullptr ? page->document.fieldOfLink(selected) : NO_FIELD;
    if (field != NO_FIELD) {
        if (fieldCallback != nullptr) fieldCallback(field, callbackData);
        return;
    }
    const std::string url = getSelectedUrl();
    if (!url.empty() && followCallback != nullptr) followCallback(url, callbackData);
}

bool PageView::isLineVisible(const Line& line) const {
    const int32_t top = getScroll();
    return line.y >= top && line.y + line.height <= top + lv_obj_get_height(view);
}

/** @return the first (or for -1, the last) link that is on screen */
uint16_t PageView::visibleLink(int direction) const {
    const auto& lines = layout.getLines();
    const auto& runs = page->document.getRuns();
    uint16_t found = NO_LINK;
    for (size_t i = layout.lineAt(getScroll()); i < lines.size() && lines[i].y < getScroll() + lv_obj_get_height(view); i++) {
        const Line& line = lines[i];
        if (!isLineVisible(line)) continue;
        for (size_t run = line.firstRun; line.length > 0 && run < runs.size() && runs[run].offset < line.start + line.length; run++) {
            if (runs[run].link == NO_LINK) continue;
            found = runs[run].link;
            if (direction > 0) return found;
        }
    }
    return found;
}

/**
 * Selects the next (1) or previous (-1) link, or scrolls towards it when it is further than a screen away.
 * @return false at the end of the page, when there is nothing left to do
 */
bool PageView::step(int direction) {
    if (page == nullptr || view == nullptr) return false;
    const int32_t height = lv_obj_get_height(view);
    const int32_t scroll = getScroll();
    const int32_t maximum = layout.getHeight() - height;

    const int32_t current = selected != NO_LINK ? layout.lineOfLink(page->document, selected) : -1;
    uint16_t target = NO_LINK;
    bool onScreen = false;
    if (current >= 0 && isLineVisible(layout.getLines()[current])) {
        int next = selected + direction;
        // Links without any text can't be selected
        while (next >= 0 && next < static_cast<int>(page->document.getLinkCount())) {
            if (layout.lineOfLink(page->document, static_cast<uint16_t>(next)) >= 0) {
                target = static_cast<uint16_t>(next);
                break;
            }
            next += direction;
        }
    } else {
        target = visibleLink(direction);
        onScreen = true;
    }

    // A link that started above the screen: going back to its start would never get past it
    if (direction > 0 && onScreen && target != NO_LINK && layout.getLines()[layout.lineOfLink(page->document, target)].y < scroll) {
        if (target != selected) {
            select(target);
            return true;
        }
        // It is selected already: the next one may be on screen further down
        target = NO_LINK;
        for (size_t next = selected + 1u; next < page->document.getLinkCount() && target == NO_LINK; next++) {
            if (layout.lineOfLink(page->document, static_cast<uint16_t>(next)) >= 0) target = static_cast<uint16_t>(next);
        }
    }

    if (target != NO_LINK) {
        const Line& line = layout.getLines()[layout.lineOfLink(page->document, target)];
        const bool near = direction > 0 ? line.y < scroll + 2 * height : line.y > scroll - height;
        if (near) {
            if (!isLineVisible(line)) {
                scrollTo(direction > 0 ? line.y + line.height - height * 2 / 3 : line.y - height / 3);
            }
            select(target);
            return true;
        }
    }
    if (direction > 0 ? scroll < maximum : scroll > 0) {
        scrollBy(direction * height * 3 / 4);
        const uint16_t shown = visibleLink(direction);
        if (shown != NO_LINK) select(shown);
        return true;
    }
    return false;
}

void PageView::drawLine(lv_layer_t* layer, const Line& line, int32_t left, int32_t top) {
    const Block& block = page->document.getBlocks()[line.block];
    const lv_color_t textColor = lv_obj_get_style_text_color(canvas, LV_PART_MAIN);
    if (block.kind == BlockKind::Rule) {
        const int32_t y = top + line.height / 2;
        fill(layer, textColor, LV_OPA_40, { left, y, left + layout.getWidth() - 1, y });
        return;
    }

    const lv_color_t primary = lv_theme_get_color_primary(canvas);
    if (block.kind == BlockKind::Field) {
        drawField(layer, line, left, top, textColor, primary);
        return;
    }
    if (line.imageWidth > 0) {
        // The picture is a widget on top: this frames a link
        const uint16_t link = page->document.getRuns()[line.firstRun].link;
        const int32_t x = left + line.x;
        if (link != NO_LINK && link == selected) {
            fill(layer, primary, LV_OPA_COVER, { x - 2, top, x + line.imageWidth + 1, top + line.height - 1 });
        } else if (link != NO_LINK) {
            fill(layer, primary, LV_OPA_COVER, { x, top + line.height - 2, x + line.imageWidth - 1, top + line.height - 1 });
        }
        return;
    }
    // Black or white, whichever can be read on the primary colour
    const bool brightPrimary = primary.red * 3 + primary.green * 6 + primary.blue > 1400;
    const FontRole role = Layout::fontOf(block.kind);
    const lv_font_t* font = measurer.font(role);
    const auto& runs = page->document.getRuns();
    const char* text = page->document.getText();
    const uint32_t end = line.start + line.length;

    int32_t x = left + line.x;
    uint32_t position = line.start;
    for (size_t run = line.firstRun; position < end && run < runs.size(); run++) {
        const uint32_t segmentEnd = runs[run].offset + runs[run].length < end ? runs[run].offset + runs[run].length : end;
        if (segmentEnd <= position) continue;
        std::string segment(text + position, segmentEnd - position);
        int32_t width = 0;
        for (size_t i = 0; i < segment.size();) {
            width += measurer.width(nextUtf8(segment.data(), segment.size(), i), role);
        }

        const bool isLink = runs[run].link != NO_LINK;
        const bool isSelected = isLink && runs[run].link == selected;
        lv_color_t color = isLink ? primary : textColor;
        const bool isField = (runs[run].style & STYLE_FIELD) != 0;
        // The box takes the place of the placeholder, whose width was laid out
        if (isField && (segment == "[_]" || segment == "(_)")) {
            const uint16_t field = page->document.fieldOfLink(runs[run].link);
            const bool checked = field != NO_FIELD && page->document.getFields()[field].checked;
            segment[1] = checked ? 'x' : ' ';
        }
        if (isSelected) {
            fill(layer, primary, LV_OPA_COVER, { x, top, x + width - 1, top + line.height - 1 });
            color = brightPrimary ? lv_color_black() : lv_color_white();
        }
        const lv_opa_t opacity = (runs[run].style & STYLE_IMAGE) != 0 ? LV_OPA_60 : LV_OPA_COVER;
        lv_area_t area = { x, top + 1, x + width + 8, top + line.height - 1 };
        drawText(layer, segment, font, color, opacity, isLink && !isField, area);
        // There is no bold font: drawn twice, one pixel apart
        if ((runs[run].style & STYLE_BOLD) != 0) {
            area.x1++;
            area.x2++;
            drawText(layer, segment, font, color, opacity, false, area);
        }
        x += width;
        position = segmentEnd;
    }
}

/** A text field or selection: a box with its value */
void PageView::drawField(lv_layer_t* layer, const Line& line, int32_t left, int32_t top, lv_color_t textColor, lv_color_t primary) {
    const Block& block = page->document.getBlocks()[line.block];
    if (block.image >= page->document.getFields().size()) return;
    const Field& field = page->document.getFields()[block.image];
    const bool isSelected = field.link == selected;

    const int32_t x1 = left + line.x;
    const int32_t x2 = x1 + line.imageWidth - 1;
    const int32_t y1 = top + 1;
    const int32_t y2 = top + line.height - 2;
    const lv_color_t border = isSelected ? primary : textColor;
    const int32_t thickness = isSelected ? 2 : 1;
    const lv_opa_t strength = isSelected ? LV_OPA_COVER : LV_OPA_60;
    fill(layer, border, strength, { x1, y1, x2, y1 + thickness - 1 });
    fill(layer, border, strength, { x1, y2 - thickness + 1, x2, y2 });
    fill(layer, border, strength, { x1, y1 + thickness, x1 + thickness - 1, y2 - thickness });
    fill(layer, border, strength, { x2 - thickness + 1, y1 + thickness, x2, y2 - thickness });

    std::string value;
    if (field.type == FieldType::Select) {
        if (field.selected < field.labels.size()) value = toStd(field.labels[field.selected]);
    } else if (field.type == FieldType::Password) {
        value = std::string(field.value.size() < 8 ? field.value.size() : 8, '*');
    } else {
        value = toStd(field.value);
    }
    const bool empty = value.empty() && field.type != FieldType::Select;
    if (empty) value = toStd(field.placeholder);

    // What doesn't fit is left out, and a selection keeps room for its arrow
    const lv_font_t* font = measurer.font(FontRole::Body);
    const int32_t arrow = field.type == FieldType::Select ? measurer.width('v', FontRole::Body) + 6 : 0;
    const int32_t room = line.imageWidth - 8 - arrow;
    int32_t width = 0;
    size_t end = 0;
    while (end < value.size()) {
        size_t next = end;
        const uint32_t codepoint = nextUtf8(value.data(), value.size(), next);
        const int32_t advance = measurer.width(codepoint == '\n' ? ' ' : codepoint, FontRole::Body);
        if (width + advance > room) break;
        if (codepoint == '\n') value[end] = ' ';
        width += advance;
        end = next;
    }
    value.resize(end);
    const int32_t textTop = top + 3;
    drawText(layer, value, font, textColor, empty ? LV_OPA_50 : LV_OPA_COVER, false, { x1 + 4, textTop, x2 - arrow, y2 - 1 });
    if (arrow > 0) drawText(layer, "v", font, textColor, LV_OPA_COVER, false, { x2 - arrow, textTop, x2 - 2, y2 - 1 });
}

void PageView::draw(lv_layer_t* layer) {
    if (page == nullptr) return;
    lv_area_t canvasArea;
    lv_area_t viewArea;
    lv_obj_get_coords(canvas, &canvasArea);
    lv_obj_get_coords(view, &viewArea);

    const auto& lines = layout.getLines();
    for (size_t i = layout.lineAt(viewArea.y1 - canvasArea.y1); i < lines.size(); i++) {
        const int32_t top = canvasArea.y1 + lines[i].y;
        if (top > viewArea.y2) break;
        drawLine(layer, lines[i], canvasArea.x1, top);
    }
}

void PageView::onDraw(lv_event_t* e) {
    static_cast<PageView*>(lv_event_get_user_data(e))->draw(lv_event_get_layer(e));
}

/** Touching the page takes the focus from the address field */
void PageView::onPressed(lv_event_t* e) {
    static_cast<PageView*>(lv_event_get_user_data(e))->focus();
}

/** A long press on a picture, or on its description */
void PageView::onLongPressed(lv_event_t* e) {
    auto* self = static_cast<PageView*>(lv_event_get_user_data(e));
    lv_indev_t* indev = lv_indev_active();
    if (self->page == nullptr || indev == nullptr || lv_indev_get_type(indev) != LV_INDEV_TYPE_POINTER) return;
    lv_point_t point;
    lv_indev_get_point(indev, &point);
    lv_area_t area;
    lv_obj_get_coords(self->canvas, &area);
    const int32_t y = point.y - area.y1;
    const size_t index = self->layout.lineAt(y);
    if (index >= self->layout.getLines().size()) return;
    const Line& line = self->layout.getLines()[index];
    const Document& document = self->page->document;
    const Block& block = document.getBlocks()[line.block];
    if (y < line.y || block.kind != BlockKind::Image || block.image >= document.getImages().size()) return;
    // Only on the picture or its description, not on the room beside it
    int32_t extent = line.imageWidth;
    if (extent == 0) {
        const FontRole role = Layout::fontOf(block.kind);
        for (size_t i = line.start; i < line.start + line.length;) {
            extent += self->measurer.width(nextUtf8(document.getText(), line.start + line.length, i), role);
        }
    }
    const int32_t x = point.x - area.x1 - line.x;
    if (x < 0 || x >= extent) return;
    // The release would otherwise follow the link
    lv_indev_wait_release(indev);
    const uint16_t link = document.getRuns()[block.firstRun].link;
    if (self->imageCallback != nullptr) {
        self->imageCallback(toStd(document.getImages()[block.image].url), link != NO_LINK ? document.getLink(link) : "", self->callbackData);
    }
}

void PageView::onClicked(lv_event_t* e) {
    auto* self = static_cast<PageView*>(lv_event_get_user_data(e));
    lv_indev_t* indev = lv_indev_active();
    if (self->page == nullptr || indev == nullptr || lv_indev_get_type(indev) != LV_INDEV_TYPE_POINTER) return;
    lv_point_t point;
    lv_indev_get_point(indev, &point);
    lv_area_t area;
    lv_obj_get_coords(self->canvas, &area);
    const int32_t x = point.x - area.x1;
    const int32_t y = point.y - area.y1;
    // Fingers are less precise than the lines are high
    const int32_t reach = self->measurer.lineHeight(FontRole::Body) / 3;
    uint16_t link = NO_LINK;
    const int32_t offsets[] = { 0, -reach, reach };
    for (const int32_t offset : offsets) {
        link = self->layout.linkAt(self->page->document, x, y + offset);
        if (link != NO_LINK) break;
    }
    if (link == NO_LINK) {
        self->select(NO_LINK);
        return;
    }
    self->select(link);
    self->follow();
}

void PageView::onKey(lv_event_t* e) {
    auto* self = static_cast<PageView*>(lv_event_get_user_data(e));
    const uint32_t key = lv_event_get_key(e);
    const int32_t line = self->measurer.lineHeight(FontRole::Body);
    if (key == LV_KEY_UP) {
        self->scrollBy(-3 * line);
    } else if (key == LV_KEY_DOWN) {
        self->scrollBy(3 * line);
    } else if (key == ' ') {
        self->scrollPage(1);
    } else if (key == LV_KEY_LEFT) {
        self->step(-1);
    } else if (key == LV_KEY_RIGHT) {
        self->step(1);
    } else if (key == LV_KEY_ENTER) {
        self->follow();
    } else if ((key == LV_KEY_BACKSPACE || key == LV_KEY_ESC) && self->backCallback != nullptr) {
        self->backCallback(self->callbackData);
    }
}

void PageView::onScroll(lv_event_t* e) {
    auto* self = static_cast<PageView*>(lv_event_get_user_data(e));
    if (self->canvas != nullptr) lv_obj_invalidate(self->canvas);
}

void PageView::onDefocused(lv_event_t* e) {
    static_cast<PageView*>(lv_event_get_user_data(e))->hadFocus = true;
}

void PageView::onSentinel(lv_event_t* e) {
    auto* self = static_cast<PageView*>(lv_event_get_user_data(e));
    const bool forward = lv_event_get_target_obj(e) == self->after;
    // From the page: a link step. From elsewhere: into the page.
    self->pendingStep = self->hadFocus ? (forward ? 1 : -1) : 0;
    self->hadFocus = false;
    // The focus can't change while it is changing. A timer, as it can be deleted with the widgets.
    if (self->view != nullptr && self->stepTimer == nullptr) self->stepTimer = lv_timer_create(onStep, 1, self);
}

void PageView::onStep(lv_timer_t* timer) {
    auto* self = static_cast<PageView*>(lv_timer_get_user_data(timer));
    lv_timer_delete(timer);
    self->stepTimer = nullptr;
    lv_group_t* group = lv_group_get_default();
    if (self->view == nullptr || group == nullptr) return;
    const int direction = self->pendingStep;
    if (direction == 0 || self->step(direction)) {
        lv_group_focus_obj(self->view);
    } else {
        // Past the last link: on to the next widget
        self->hadFocus = false;
        if (direction > 0) lv_group_focus_next(group);
        else lv_group_focus_prev(group);
    }
}
