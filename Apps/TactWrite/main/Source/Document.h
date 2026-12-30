#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace tactwrite {

/** Horizontal alignment of a paragraph. */
enum class Align : uint8_t {
    Left = 0,
    Center = 1,
    Right = 2,
};

/** Page margins in pixels. */
struct Margins {
    int32_t left = 32;
    int32_t right = 32;
    int32_t top = 32;
    int32_t bottom = 32;
};

/** A run of text with uniform formatting. Paragraphs are sequences of runs, so
 *  typing with bold on produces bold text without touching earlier text. */
struct Run {
    std::string text;
    bool bold = false;
    bool italic = false;
};

/** A paragraph: a sequence of formatted runs plus its alignment.
 *  The editor shows the runs' concatenated text; runs carry the formatting. */
struct Paragraph {
    std::vector<Run> runs;  // always at least one run
    Align align = Align::Left;

    Paragraph() { runs.emplace_back(); }

    /** The paragraph's text as the editor shows and edits it. */
    std::string text() const {
        std::string out;
        for (const Run& run : runs) {
            out += run.text;
        }
        return out;
    }
};

/** The whole document: paragraphs, page margins, base font size, and the file
 *  state (path of the saved file, dirty flag). */
struct Document {
    std::vector<Paragraph> paragraphs;  // always at least one paragraph
    Margins margins;
    int32_t fontSize = 20;  // base font size in px (16, 20 or 28)
    std::string path;
    bool dirty = false;

    Document() { paragraphs.emplace_back(); }
};

}  // namespace tactwrite