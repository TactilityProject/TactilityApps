#pragma once

#include "Charset.h"
#include "Document.h"

#include <cstdint>
#include <string>
#include <vector>

typedef struct lxb_html_document lxb_html_document_t;
typedef struct lxb_dom_element lxb_dom_element_t;
typedef struct lxb_dom_node lxb_dom_node_t;

namespace web {

/** @return true when the font can show the character */
using GlyphFilter = bool (*)(uint32_t codepoint, void* userData);

/**
 * Builds a Document from the bytes of a page, chunk by chunk. Lexbor parses HTML into a DOM tree, which finish()
 * turns into the document, so an HTML page appears when it is complete. Plain text is added as it arrives.
 */
class HtmlParser {
public:
    HtmlParser() = default;
    HtmlParser(const HtmlParser&) = delete;
    HtmlParser& operator=(const HtmlParser&) = delete;
    ~HtmlParser() { release(); }

    /**
     * Call once.
     * @param url the page's address, for relative links
     * @param charset from the Content-Type header, or ""
     * @param plainText the page isn't HTML
     * @param domBudget the memory that the DOM tree may grow by, on top of what Lexbor reserves at the start
     * @return false when there isn't enough memory for HTML
     */
    bool begin(Document* document, const std::string& url, const std::string& charset, bool plainText, size_t domBudget = SIZE_MAX);
    void setGlyphFilter(GlyphFilter filter, void* userData) { glyphFilter = filter; glyphUserData = userData; }
    /** What buttons and pictures without a text of their own are called, in the user's language */
    void setDefaultLabels(const std::string& submit, const std::string& image) {
        submitLabel = submit;
        imageLabel = image;
    }
    /** Pictures become blocks of their own, instead of only their description. Call before finish(). */
    void enableImages() { images = true; }
    void feed(const char* data, size_t length);
    void finish();
    /** @return true when more input would be dropped */
    bool isFull() const { return full || document->isTruncated(); }

private:
    Document* document = nullptr;
    TextDecoder decoder;
    std::string baseUrl;
    std::string pageUrl;
    /** The form that fields belong to, or NO_FIELD */
    uint16_t form = NO_FIELD;
    bool plain = false;
    bool images = false;
    GlyphFilter glyphFilter = nullptr;
    std::string submitLabel = "Submit";
    std::string imageLabel = "image";
    void* glyphUserData = nullptr;

    lxb_html_document_t* dom = nullptr;
    size_t budget = 0;
    size_t memoryBefore = 0;
    bool full = false;

    // Text that isn't added to the document yet
    std::string word;
    bool pendingSpace = false;

    int bold = 0;
    int italic = 0;
    int code = 0;
    int pre = 0;
    int heading = 0;
    int quoteDepth = 0;
    uint16_t link = NO_LINK;
    std::vector<int> lists; // the next number of each open list, 0 for bullets

    void release();
    void consume(const std::string& decoded);
    std::string caption(const std::string& label) const;
    void render();
    /** @return false when the content of the element isn't shown */
    bool enter(lxb_dom_node_t* node, const std::string& name);
    void readTitle(lxb_dom_node_t* node);
    void openElement(const std::string& name, lxb_dom_element_t* element);
    void closeElement(const std::string& name);
    void addImage(lxb_dom_element_t* element);
    void addForm(lxb_dom_element_t* element);
    void addInput(lxb_dom_element_t* element);
    void addButton(lxb_dom_node_t* node);
    void addSelect(lxb_dom_node_t* node);
    void addTextArea(lxb_dom_node_t* node);
    void addField(Field field, const std::string& label);
    void setTitle(std::string title);
    void character(char c);
    void codepoint(uint32_t cp);
    void flush();
    void emitSpace();
    void emit(const std::string& text, uint8_t style);
    void breakBlock(bool gap);
    uint8_t currentStyle() const;
    uint8_t currentIndent() const;
};

}
