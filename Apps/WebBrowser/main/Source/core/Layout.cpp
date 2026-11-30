#include "Layout.h"
#include "Charset.h"

namespace web {

void Layout::reset(int32_t newWidth, const Measurer* newMeasurer) {
    measurer = newMeasurer;
    width = newWidth;
    height = 0;
    blockCount = 0;
    lines.clear();
}

void Layout::update(const Document& document) {
    if (measurer == nullptr || width <= 0) return;
    while (blockCount < document.getBlocks().size()) {
        addBlock(document, static_cast<uint32_t>(blockCount++));
    }
}

void Layout::addLine(const Document& document, uint32_t blockIndex, uint32_t start, uint32_t end, int32_t x, FontRole font) {
    const Block& block = document.getBlocks()[blockIndex];
    const auto& runs = document.getRuns();
    uint32_t run = block.firstRun;
    while (run + 1 < block.firstRun + block.runCount && runs[run].offset + runs[run].length <= start) run++;
    const int32_t lineHeight = measurer->lineHeight(font);
    lines.push_back({ start, end - start, run, blockIndex, height, static_cast<uint16_t>(lineHeight), static_cast<int16_t>(x) });
    height += lineHeight;
}

void Layout::addBlock(const Document& document, uint32_t index) {
    const Block& block = document.getBlocks()[index];
    const FontRole font = fontOf(block.kind);
    const int32_t em = measurer->width('M', FontRole::Body);
    if (block.gap && height > 0) height += measurer->lineHeight(FontRole::Body) / 2;

    if (block.kind == BlockKind::Rule) {
        const int32_t lineHeight = measurer->lineHeight(FontRole::Body) / 2;
        lines.push_back({ 0, 0, block.firstRun, index, height, static_cast<uint16_t>(lineHeight), 0 });
        height += lineHeight;
        return;
    }

    int32_t indent = block.indent * em;
    if (indent > width / 2) indent = width / 2;
    const int32_t available = width - indent;

    if (block.kind == BlockKind::Field) {
        const auto& textRun = document.getRuns()[block.firstRun];
        const int32_t boxWidth = available < 18 * em ? available : 18 * em;
        const int32_t lineHeight = measurer->lineHeight(FontRole::Body) + 6;
        lines.push_back({ textRun.offset, textRun.length, block.firstRun, index, height, static_cast<uint16_t>(lineHeight),
            static_cast<int16_t>(indent), static_cast<uint16_t>(boxWidth) });
        height += lineHeight;
        return;
    }

    int32_t imageWidth = 0;
    int32_t imageHeight = 0;
    if (block.kind == BlockKind::Image && measurer->imageSize(block.image, imageWidth, imageHeight)) {
        const auto& textRun = document.getRuns()[block.firstRun];
        // A little room around it, where the selection of a link shows
        const int32_t lineHeight = imageHeight + 4 > 0xFFFF ? 0xFFFF : imageHeight + 4;
        lines.push_back({ textRun.offset, textRun.length, block.firstRun, index, height, static_cast<uint16_t>(lineHeight),
            static_cast<int16_t>(indent), static_cast<uint16_t>(imageWidth) });
        height += lineHeight;
        return;
    }

    const auto& runs = document.getRuns();
    const char* text = document.getText();
    const uint32_t first = runs[block.firstRun].offset;
    const Run& last = runs[block.firstRun + block.runCount - 1];
    const uint32_t end = last.offset + last.length;
    const bool preformatted = block.kind == BlockKind::Preformatted;

    uint32_t lineStart = first;
    int32_t lineWidth = 0;
    // The last place where the line can be broken: before and after a space
    uint32_t breakEnd = 0;
    uint32_t breakNext = 0;

    size_t position = first;
    while (position < end) {
        const auto at = static_cast<uint32_t>(position);
        const uint32_t cp = nextUtf8(text, end, position);
        if (cp == '\n') {
            addLine(document, index, lineStart, at, indent, font);
            lineStart = static_cast<uint32_t>(position);
            lineWidth = 0;
            breakEnd = 0;
            continue;
        }
        if (cp == ' ' && !preformatted && at > lineStart) {
            breakEnd = at;
            breakNext = static_cast<uint32_t>(position);
        }
        const int32_t glyph = measurer->width(cp, font);
        if (lineWidth + glyph > available && at > lineStart) {
            if (cp == ' ' && !preformatted) {
                addLine(document, index, lineStart, at, indent, font);
                lineStart = static_cast<uint32_t>(position);
                lineWidth = 0;
                breakEnd = 0;
                continue;
            }
            if (breakEnd > lineStart) {
                addLine(document, index, lineStart, breakEnd, indent, font);
                lineStart = breakNext;
            } else {
                addLine(document, index, lineStart, at, indent, font);
                lineStart = at;
            }
            breakEnd = 0;
            lineWidth = 0;
            // Measure what moved to the new line
            size_t moved = lineStart;
            while (moved < at) lineWidth += measurer->width(nextUtf8(text, end, moved), font);
        }
        lineWidth += glyph;
    }
    if (lineStart < end) addLine(document, index, lineStart, end, indent, font);
}

size_t Layout::lineAt(int32_t y) const {
    size_t low = 0;
    size_t high = lines.size();
    while (low < high) {
        const size_t middle = (low + high) / 2;
        if (lines[middle].y + lines[middle].height <= y) low = middle + 1;
        else high = middle;
    }
    return low;
}

size_t Layout::lineOfBlock(uint32_t block) const {
    size_t low = 0;
    size_t high = lines.size();
    while (low < high) {
        const size_t middle = (low + high) / 2;
        if (lines[middle].block < block) low = middle + 1;
        else high = middle;
    }
    return low;
}

int32_t Layout::lineOfLink(const Document& document, uint16_t link) const {
    const auto& runs = document.getRuns();
    for (size_t i = 0; i < lines.size(); i++) {
        const Line& line = lines[i];
        for (size_t run = line.firstRun; line.length > 0 && run < runs.size() && runs[run].offset < line.start + line.length; run++) {
            if (runs[run].link == link) return static_cast<int32_t>(i);
        }
    }
    return -1;
}

uint16_t Layout::linkAt(const Document& document, int32_t x, int32_t y) const {
    const size_t index = lineAt(y);
    if (index >= lines.size() || y < lines[index].y) return NO_LINK;
    const Line& line = lines[index];
    if (line.length == 0 || x < line.x) return NO_LINK;
    if (line.imageWidth > 0) return x < line.x + line.imageWidth ? document.getRuns()[line.firstRun].link : NO_LINK;
    const FontRole font = fontOf(document.getBlocks()[line.block].kind);
    const auto& runs = document.getRuns();
    const uint32_t end = line.start + line.length;
    uint32_t run = line.firstRun;
    int32_t right = line.x;
    size_t position = line.start;
    while (position < end) {
        while (runs[run].offset + runs[run].length <= position) run++;
        right += measurer->width(nextUtf8(document.getText(), end, position), font);
        if (x < right) return runs[run].link;
    }
    return NO_LINK;
}

}
