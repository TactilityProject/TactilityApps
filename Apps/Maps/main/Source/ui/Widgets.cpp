// SPDX-License-Identifier: GPL-3.0-or-later
#include "Widgets.h"

#include "Metrics.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace maps {

namespace {

using metrics::PADDING;
using metrics::ROW_PADDING;

} // namespace

void drawButton(Canvas& canvas, Font& font, const UiTheme& theme, const Rect& rect, const char* label, bool focused, bool danger) {
    const uint16_t fill = focused ? (danger ? theme.danger : theme.accent) : theme.panel;
    const uint16_t text = focused ? (danger ? theme.dangerText : theme.accentText) : theme.text;
    canvas.fillRoundRect(rect.x, rect.y, rect.width, rect.height, metrics::BUTTON_RADIUS, focused ? fill : theme.border);
    if (!focused) {
        canvas.fillRoundRect(rect.x + 1, rect.y + 1, rect.width - 2, rect.height - 2, metrics::BUTTON_RADIUS - 1, fill);
    }
    const int width = font.textWidth(label);
    const int y = rect.y + (rect.height - font.lineHeight()) / 2;
    if (width > rect.width - 4) {
        // A narrow button: the label is cut instead of running over its edges
        drawClippedText(canvas, font, rect.x + 2, y, label, rect.width - 4, text);
        return;
    }
    font.drawText(canvas, rect.x + (rect.width - width) / 2, y, label, text);
}

HeaderLayout headerLayout(int x, int y, int width, int height) {
    // At least a finger wide on boards without a keyboard
    const int button = metrics::backWidth(height + 8);
    return { { x, y, width, height }, { x, y, button, height }, { x + width - button, y, button, height } };
}

void drawHeader(Canvas& canvas, Font& font, const UiTheme& theme, const HeaderLayout& header, const char* title, bool hasSelect) {
    // Drawn as lines, so they need no glyphs in the font
    const auto backX = static_cast<float>(header.back.x + header.back.width / 2);
    const auto centerY = static_cast<float>(header.bar.y + header.bar.height / 2 - 1);
    metrics::drawBackChevron(canvas, backX, centerY, theme.text);
    const int titleX = header.back.x + header.back.width;
    const int titleRight = hasSelect ? header.select.x : header.bar.x + header.bar.width - PADDING;
    drawClippedText(canvas, font, titleX, header.bar.y + (header.bar.height - font.lineHeight()) / 2 - 1, title, titleRight - titleX, theme.text);
    if (hasSelect) {
        const auto checkX = static_cast<float>(header.select.x + header.select.width / 2);
        canvas.line(checkX - 6.0f, centerY, checkX - 2.0f, centerY + 4.0f, 2.0f, theme.accent);
        canvas.line(checkX - 2.0f, centerY + 4.0f, checkX + 6.0f, centerY - 5.0f, 2.0f, theme.accent);
    }
    canvas.fillRect(header.bar.x, header.bar.y + header.bar.height - 1, header.bar.width, 1, theme.border);
}

// ---------------------------------------------------------------------------------------------------------------

void ListView::clear() {
    itemCount = 0;
    selection = 0;
    firstVisible = 0;
    offset = 0;
    descriptions = nullptr;
    descriptionCount = 0;
}

void ListView::setTitle(const char* text) {
    snprintf(title, sizeof(title), "%s", text);
}

void ListView::setHint(const char* text) {
    snprintf(hint, sizeof(hint), "%s", text);
}

int ListView::add(const char* label, const char* detail) {
    if (itemCount >= MAX_ITEMS) {
        return -1;
    }
    snprintf(items[itemCount].label, TEXT_LENGTH, "%s", label);
    snprintf(items[itemCount].detail, TEXT_LENGTH, "%s", detail);
    return itemCount++;
}

void ListView::setDetail(int index, const char* detail) {
    if (index >= 0 && index < itemCount) {
        snprintf(items[index].detail, TEXT_LENGTH, "%s", detail);
    }
}

void ListView::setDescriptions(const char* const* texts, int count) {
    descriptions = texts;
    descriptionCount = texts != nullptr ? count : 0;
}

void ListView::restoreScroll(int pixels) {
    firstVisible = 0;
    offset = 0;
    scrollPixels(pixels);
}

void ListView::scrollPixels(int pixels) {
    const int total = std::clamp(firstVisible * rowPixels + offset + pixels, 0, std::max(0, itemCount - visibleRows) * rowPixels);
    firstVisible = total / rowPixels;
    offset = total % rowPixels;
}

void ListView::select(int index) {
    selection = std::clamp(index, 0, std::max(0, itemCount - 1));
    keepVisible();
}

void ListView::scrollBy(int rows) {
    firstVisible = std::clamp(firstVisible + rows, 0, std::max(0, itemCount - visibleRows));
    offset = 0;
}

void ListView::keepVisible() {
    const int before = firstVisible;
    if (selection < firstVisible) {
        firstVisible = selection;
    } else if (selection >= firstVisible + visibleRows) {
        firstVisible = selection - visibleRows + 1;
    }
    firstVisible = std::clamp(firstVisible, 0, std::max(0, itemCount - visibleRows));
    if (firstVisible != before || firstVisible >= std::max(0, itemCount - visibleRows)) {
        offset = 0;
    }
}

void ListView::layoutFullScreen(int width, int height, Font& font) {
    fullScreen = true;
    // A row with a description holds a second, muted line under its label
    rowPixels = metrics::rowHeight(font.lineHeight()) + (descriptions != nullptr ? font.lineHeight() - 2 : 0);
    frame = { 0, 0, width, height };
    // Header on top, hint at the bottom, rows in between
    listTop = metrics::headerHeight(font.lineHeight(), 10, height) + 2;
    header = headerLayout(0, 0, width, listTop - 2);
    const int hintHeight = (hint[0] != '\0' ? hintLines() * font.lineHeight() + 4 : 0);
    visibleRows = std::max(1, (height - listTop - hintHeight) / rowPixels);
    keepVisible();
}

void ListView::draw(Canvas& canvas, Font& font, const UiTheme& theme) {
    if (fullScreen) {
        canvas.fillRect(frame.x, frame.y, frame.width, frame.height, theme.panel);
    } else {
        // The map stays visible but dimmed behind a popup
        canvas.fillRect(0, 0, canvas.width, canvas.height, theme.scrim, metrics::SCRIM_ALPHA);
        canvas.fillRoundRect(frame.x, frame.y, frame.width, frame.height, metrics::PANEL_RADIUS, theme.panel, theme.panelOpacity);
    }
    if (itemCount == 0 && hint[0] != '\0' && fullScreen) {
        drawHeader(canvas, font, theme, header, title, false);
        return;
    }
    // One more row while scrolled by pixels: the part-rows at the edges are covered again by the header and the hint
    const int listBottom = frame.y + listTop + visibleRows * rowPixels;
    for (int row = 0; row <= visibleRows && firstVisible + row < itemCount; row++) {
        const int index = firstVisible + row;
        const Item& item = items[index];
        const int y = frame.y + listTop + row * rowPixels - offset;
        if (y >= listBottom || (!fullScreen && (y < frame.y + listTop || y + rowPixels > listBottom))) {
            // A popup floats over the map: only whole rows inside it
            continue;
        }
        const bool isHighlighted = highlighted && index == selection;
        const int left = frame.x + 4;
        const int width = frame.width - 8;
        if (isHighlighted) {
            canvas.fillRoundRect(left, y, width, rowPixels - 2, 5, theme.accent);
        }
        const uint16_t color = isHighlighted ? theme.accentText : theme.text;
        const bool described = fullScreen && descriptions != nullptr && index < descriptionCount && descriptions[index] != nullptr;
        const int lines = described ? 2 : 1;
        const int textY = y + (rowPixels - 2 - lines * font.lineHeight() + (described ? 2 : 0)) / 2;
        if (described) {
            drawClippedText(canvas, font, left + PADDING, textY + font.lineHeight() - 2, descriptions[index], width - 2 * PADDING,
                isHighlighted ? theme.accentText : theme.muted);
        }
        const int detailWidth = item.detail[0] != '\0' ? font.textWidth(item.detail) : 0;
        drawClippedText(canvas, font, left + PADDING, textY, item.label, width - 2 * PADDING - detailWidth - (detailWidth > 0 ? PADDING : 0), color);
        if (detailWidth > 0) {
            font.drawText(canvas, left + width - PADDING - detailWidth, textY, item.detail, isHighlighted ? theme.accentText : theme.muted);
        }
    }
    if (fullScreen) {
        canvas.fillRect(frame.x, frame.y, frame.width, listTop, theme.panel);
        canvas.fillRect(frame.x, listBottom, frame.width, frame.y + frame.height - listBottom, theme.panel);
    }
    drawHeader(canvas, font, theme, header, title, itemCount > 0 && highlighted);
    // A thin bar shows where the visible rows are in a longer list
    metrics::drawScrollbar(canvas, frame.x + frame.width, frame.y + listTop, visibleRows * rowPixels, visibleRows, itemCount, firstVisible, theme.muted);
    if (fullScreen && hint[0] != '\0') {
        int y = frame.height - hintLines() * font.lineHeight() - 2;
        canvas.fillRect(0, y - 2, frame.width, 1, theme.border);
        const char* line = hint;
        while (line != nullptr) {
            const char* end = strchr(line, '\n');
            char text[TEXT_LENGTH * 2];
            const size_t length = end != nullptr ? static_cast<size_t>(end - line) : strlen(line);
            snprintf(text, sizeof(text), "%.*s", static_cast<int>(length), line);
            drawClippedText(canvas, font, PADDING, y, text, frame.width - 2 * PADDING, theme.muted);
            y += font.lineHeight();
            line = end != nullptr ? end + 1 : nullptr;
        }
    }
}

int ListView::hintLines() const {
    int lines = 1;
    for (const char* c = hint; *c != '\0'; c++) {
        lines += *c == '\n' ? 1 : 0;
    }
    return lines;
}

UiAction ListView::move(int rows) {
    if (itemCount == 0 || rows == 0) {
        return UiAction::None;
    }
    if (!highlighted) {
        // The first step shows the highlight where the list is, it does not move yet
        highlighted = true;
        if (selection < firstVisible || selection >= firstVisible + visibleRows) {
            selection = firstVisible;
        }
        return UiAction::Moved;
    }
    const int previous = selection;
    select(selection + rows);
    return selection != previous ? UiAction::Moved : UiAction::None;
}

UiAction ListView::handleKey(uint32_t key) {
    if (!highlighted && (key == keys::ENTER || key == ' ' || key == keys::YES)) {
        return move(1);
    }
    switch (key) {
        case 'w':
        case 'W':
        case keys::UP:
        case keys::LEFT:
        case keys::FOCUS_PREVIOUS:
            return move(-1);
        case 's':
        case 'S':
        case keys::DOWN:
        case keys::RIGHT:
        case keys::FOCUS_NEXT:
        case keys::TAB:
            return move(1);
        case keys::ENTER:
        case ' ':
        case keys::YES:
            return itemCount > 0 ? UiAction::Chosen : UiAction::None;
        case keys::ESCAPE:
        case keys::BACKSPACE:
        case keys::NO:
            return UiAction::Back;
        case keys::DELETE:
        case 'x':
        case 'X':
            return itemCount > 0 ? UiAction::Delete : UiAction::None;
        default:
            return UiAction::None;
    }
}

bool ListView::rowRect(int index, Rect& rect) const {
    if (index < firstVisible || index >= firstVisible + visibleRows || index >= itemCount) {
        return false;
    }
    rect = { frame.x + 4, frame.y + listTop + (index - firstVisible) * rowPixels - offset, frame.width - 8, rowPixels - 2 };
    return true;
}

int ListView::rowAt(int x, int y) const {
    if (!frame.contains(x, y)) {
        return -1;
    }
    const int fromTop = y - frame.y - listTop;
    if (fromTop < 0 || fromTop >= visibleRows * rowPixels) {
        return -1;
    }
    const int row = (fromTop + offset) / rowPixels;
    const int index = firstVisible + row;
    return index < itemCount ? index : -1;
}

UiAction ListView::handleTap(int x, int y) {
    if (header.back.contains(x, y)) {
        return UiAction::Back;
    }
    if (header.select.contains(x, y)) {
        return itemCount > 0 && highlighted ? UiAction::Chosen : UiAction::None;
    }
    const int index = rowAt(x, y);
    if (index >= 0) {
        select(index);
        return UiAction::Chosen;
    }
    // A popup also closes when tapped outside
    if (!fullScreen && !frame.contains(x, y)) {
        return UiAction::Back;
    }
    return UiAction::None;
}

} // namespace maps
