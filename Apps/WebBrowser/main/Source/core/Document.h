#pragma once

#include "Memory.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace web {

constexpr uint16_t NO_LINK = 0xFFFF;

enum Style : uint8_t {
    STYLE_BOLD = 1,
    STYLE_ITALIC = 2,
    STYLE_CODE = 4,
    STYLE_IMAGE = 8,
    /** A button, checkbox or radio button in the text */
    STYLE_FIELD = 16,
};

enum class BlockKind : uint8_t {
    Text,
    Heading,
    Preformatted,
    Rule,
    /** Its text is shown until the picture is there */
    Image,
    /** A text field or a selection, on a line of its own. The block's image is the field. */
    Field,
};

constexpr uint16_t NO_IMAGE = 0xFFFF;

constexpr uint16_t NO_FIELD = 0xFFFF;

enum class FieldType : uint8_t {
    Text,
    /** Shown, but forms with one aren't sent */
    Password,
    Hidden,
    Checkbox,
    Radio,
    Select,
    Submit,
};

struct Form {
    /** The absolute URL, or "" when it isn't allowed */
    String action;
    bool post = false;
    /** Asks for an encoding or method that isn't supported */
    bool unsupported = false;
};

struct Field {
    FieldType type = FieldType::Text;
    uint16_t form = 0;
    /** What selects it on screen, NO_LINK for hidden fields */
    uint16_t link = NO_LINK;
    /** Of checkboxes and radio buttons */
    bool checked = false;
    /** The option of a selection */
    uint16_t selected = 0;
    String name;
    String value;
    /** Shown while the value is empty */
    String placeholder;
    Vector<String> labels;
    Vector<String> values;
};

struct ImageSource {
    String url;
    /** The size that the page asks for, or 0 */
    uint16_t width;
    uint16_t height;
};

/** A piece of text with one style. The runs of a block are adjacent in the text. */
struct Run {
    uint32_t offset;
    uint32_t length;
    uint16_t link;
    uint8_t style;
};

struct Block {
    uint32_t firstRun;
    uint16_t runCount;
    BlockKind kind;
    uint8_t indent;
    /** Space above the block */
    bool gap;
    uint16_t image = NO_IMAGE;
};

struct Anchor {
    String name;
    uint32_t block;
};

/**
 * The content of a page. Blocks are only listed once they are complete, so a page can be shown while it loads.
 * The size is limited by a budget: what doesn't fit is dropped and isTruncated() turns true.
 */
class Document {
public:
    explicit Document(size_t budget) : budget(budget) {}

    // Building
    void beginBlock(BlockKind kind, uint8_t indent, bool gap);
    void append(const char* text, size_t length, uint8_t style, uint16_t link);
    void endBlock();
    void addRule();
    /** A block of its own with a picture, and @a text in case it can't be shown */
    void addImage(const ImageSource& source, const std::string& text, uint16_t link, uint8_t indent);
    /** @return the index of the link, or NO_LINK when there is no room */
    uint16_t addLink(const std::string& url);
    void addAnchor(const std::string& name);
    /** @return the index of the form, or NO_FIELD when there is no room */
    uint16_t addForm(const std::string& action, bool post, bool unsupported = false);
    /**
     * Adds a field, and what shows it unless it is hidden. Text fields and selections get a line of their own, others
     * are part of the text, with @a label for a button.
     */
    void addField(Field field, const std::string& label, uint8_t indent);
    void setTitle(const std::string& value) { title = value.substr(0, 200); }
    bool hasOpenText() const { return open && runs.size() > current.firstRun; }
    uint8_t lastStyle() const { return hasOpenText() ? runs.back().style : 0; }
    uint16_t lastLink() const { return hasOpenText() ? runs.back().link : NO_LINK; }
    bool endsWithSpace() const { return !hasOpenText() || text.back() == ' ' || text.back() == '\n'; }

    // The user's input
    /** Checks a checkbox or radio button, or turns a checkbox off */
    void toggle(size_t field);
    void setValue(size_t field, const std::string& value);
    void select(size_t field, size_t option);

    // Reading
    const Vector<Form>& getForms() const { return forms; }
    const Vector<Field>& getFields() const { return fields; }
    /** @return the field that a link selects, or NO_FIELD */
    uint16_t fieldOfLink(uint16_t link) const;
    const Vector<Block>& getBlocks() const { return blocks; }
    const Vector<Run>& getRuns() const { return runs; }
    const char* getText() const { return text.data(); }
    size_t getLinkCount() const { return links.size(); }
    std::string getLink(uint16_t index) const { return toStd(links[index]); }
    const std::string& getTitle() const { return title; }
    const Vector<ImageSource>& getImages() const { return images; }
    /** @return the block that an anchor points to, or -1 */
    int32_t findAnchor(const std::string& name) const;
    bool isTruncated() const { return truncated; }
    size_t getSize() const { return used; }

private:
    size_t budget;
    size_t used = 0;
    bool truncated = false;
    bool open = false;
    Block current {};
    std::string title;
    String text;
    Vector<Run> runs;
    Vector<Block> blocks;
    Vector<String> links;
    Vector<ImageSource> images;
    Vector<Anchor> anchors;
    size_t placedAnchors = 0;
    Vector<Form> forms;
    Vector<Field> fields;

    bool reserve(size_t bytes);
    void commit();
    void placeAnchors();
};

}
