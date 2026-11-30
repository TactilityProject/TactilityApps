#pragma once

#include "Document.h"

#include <cstdint>
#include <vector>

namespace web {

enum class FontRole : uint8_t {
    Body,
    Heading,
};

/** The font metrics that layout needs */
class Measurer {
public:
    virtual ~Measurer() = default;
    virtual int32_t width(uint32_t codepoint, FontRole font) const = 0;
    virtual int32_t lineHeight(FontRole font) const = 0;
    /** @return false while there is no picture to show */
    virtual bool imageSize(uint16_t /*image*/, int32_t& /*width*/, int32_t& /*height*/) const { return false; }
};

struct Line {
    uint32_t start;  // in the document's text
    uint32_t length;
    uint32_t firstRun;
    uint32_t block;
    int32_t y;
    uint16_t height;
    int16_t x;
    /** The width of a line that is a picture or a field, otherwise 0 */
    uint16_t imageWidth = 0;
};

/** Breaks the blocks of a document into lines of a given width */
class Layout {
public:
    void reset(int32_t width, const Measurer* measurer);

    /** Lays out the blocks that were added since the last call */
    void update(const Document& document);

    const Vector<Line>& getLines() const { return lines; }
    int32_t getHeight() const { return height; }
    int32_t getWidth() const { return width; }

    /** The first line that ends below @a y, or the number of lines */
    size_t lineAt(int32_t y) const;

    /** The first line of a block or after it, or the number of lines */
    size_t lineOfBlock(uint32_t block) const;

    /** The first line that shows a link, or -1 */
    int32_t lineOfLink(const Document& document, uint16_t link) const;

    /** @return the link at a position, or NO_LINK */
    uint16_t linkAt(const Document& document, int32_t x, int32_t y) const;

    static FontRole fontOf(BlockKind kind) { return kind == BlockKind::Heading ? FontRole::Heading : FontRole::Body; }

private:
    const Measurer* measurer = nullptr;
    Vector<Line> lines;
    size_t blockCount = 0;
    int32_t width = 0;
    int32_t height = 0;

    void addBlock(const Document& document, uint32_t index);
    void addLine(const Document& document, uint32_t block, uint32_t start, uint32_t end, int32_t x, FontRole font);
};

}
