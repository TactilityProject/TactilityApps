// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Document.h"

#include <cstdint>
#include <string>
#include <vector>

namespace tactwrite {
namespace docx {

/** CRC-32 table, the ZIP variant (reflected polynomial 0xEDB88320). Computed at
 *  compile time: the app links without a C++ runtime, so no static initialization. */
struct CrcTable {
    uint32_t v[256];
    constexpr CrcTable() : v() {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) != 0u ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            v[i] = c;
        }
    }
};
inline constexpr CrcTable kCrcTable{};

inline uint32_t crc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc = kCrcTable.v[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

inline void put16(std::string& out, uint16_t v) {
    out.push_back(static_cast<char>(v & 0xFFu));
    out.push_back(static_cast<char>((v >> 8) & 0xFFu));
}

inline void put32(std::string& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<char>((v >> (8 * i)) & 0xFFu));
    }
}

/**
 * A store-only (no compression) ZIP writer: local headers, central directory and
 * end-of-central-directory record, no dependencies. Word and LibreOffice accept it.
 * The timestamps are fixed so the output is reproducible.
 */
class ZipWriter {
public:
    void add(const std::string& name, const std::string& data) {
        Entry e;
        e.name = name;
        e.crc = crc32(reinterpret_cast<const uint8_t*>(data.data()), data.size());
        e.size = static_cast<uint32_t>(data.size());
        e.offset = static_cast<uint32_t>(buf_.size());
        entries_.push_back(e);

        put32(buf_, 0x04034b50); // local file header
        put16(buf_, 20);         // version needed
        put16(buf_, 0);          // flags
        put16(buf_, 0);          // method: store
        put16(buf_, kDosTime);
        put16(buf_, kDosDate);
        put32(buf_, e.crc);
        put32(buf_, e.size);     // compressed size
        put32(buf_, e.size);     // uncompressed size
        put16(buf_, static_cast<uint16_t>(name.size()));
        put16(buf_, 0);          // extra length
        buf_.append(name);
        buf_.append(data);
    }

    std::string finish() {
        const uint32_t cdOffset = static_cast<uint32_t>(buf_.size());
        for (const Entry& e : entries_) {
            put32(buf_, 0x02014b50); // central directory header
            put16(buf_, 20);         // version made by
            put16(buf_, 20);         // version needed
            put16(buf_, 0);          // flags
            put16(buf_, 0);          // method: store
            put16(buf_, kDosTime);
            put16(buf_, kDosDate);
            put32(buf_, e.crc);
            put32(buf_, e.size);
            put32(buf_, e.size);
            put16(buf_, static_cast<uint16_t>(e.name.size()));
            put16(buf_, 0);          // extra length
            put16(buf_, 0);          // comment length
            put16(buf_, 0);          // disk number start
            put16(buf_, 0);          // internal attributes
            put32(buf_, 0);          // external attributes
            put32(buf_, e.offset);   // local header offset
            buf_.append(e.name);
        }
        const uint32_t cdSize = static_cast<uint32_t>(buf_.size()) - cdOffset;
        put32(buf_, 0x06054b50); // end of central directory
        put16(buf_, 0);         // disk number
        put16(buf_, 0);         // cd start disk
        put16(buf_, static_cast<uint16_t>(entries_.size()));
        put16(buf_, static_cast<uint16_t>(entries_.size()));
        put32(buf_, cdSize);
        put32(buf_, cdOffset);
        put16(buf_, 0);         // comment length
        return buf_;
    }

private:
    struct Entry {
        std::string name;
        uint32_t crc = 0;
        uint32_t size = 0;
        uint32_t offset = 0;
    };

    // 2026-01-01 00:00:00, fixed for reproducible output
    static constexpr uint16_t kDosTime = 0;
    static constexpr uint16_t kDosDate = static_cast<uint16_t>(((2026 - 1980) << 9) | (1 << 5) | 1);

    std::string buf_;
    std::vector<Entry> entries_;
};

inline std::string escapeXml(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c;
        }
    }
    return out;
}

inline std::string contentTypesXml() {
    return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/>"
        "<Override PartName=\"/word/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml\"/>"
        "</Types>";
}

inline std::string rootRelsXml() {
    return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/>"
        "</Relationships>";
}

inline std::string documentRelsXml() {
    return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>"
        "</Relationships>";
}

inline std::string stylesXml() {
    return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<w:styles xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\">"
        "<docDefaults><rPrDefault><rPr>"
        "<rFonts w:ascii=\"Calibri\" w:hAnsi=\"Calibri\"/>"
        "<sz w:val=\"24\"/>"
        "</rPr></rPrDefault></docDefaults>"
        "<w:style w:type=\"paragraph\" w:default=\"1\" w:styleId=\"Normal\"><w:name w:val=\"Normal\"/></w:style>"
        "</w:styles>";
}

/** Builds word/document.xml: one w:p per paragraph, direct formatting, page margins
 *  in twips (device pixels map to 15 twips at 96 dpi). */
inline std::string buildDocumentXml(const Document& doc) {
    const int32_t halfPoints = doc.fontSize * 3 / 2; // px -> pt -> half-points at 96 dpi
    const std::string szTag = "<w:sz w:val=\"" + std::to_string(halfPoints) + "\"/>";
    std::string out;
    out += "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";
    out += "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:body>";
    for (const Paragraph& p : doc.paragraphs) {
        out += "<w:p><w:pPr>";
        out += "<w:jc w:val=\"";
        out += (p.align == Align::Center) ? "center" : (p.align == Align::Right) ? "right" : "left";
        out += "\"/>";
        // Formatting of the paragraph mark itself (the first run's), so empty
        // paragraphs keep it
        const bool markBold = !p.runs.empty() && p.runs[0].bold;
        const bool markItalic = !p.runs.empty() && p.runs[0].italic;
        out += "<w:rPr>";
        if (markBold) {
            out += "<w:b/>";
        }
        if (markItalic) {
            out += "<w:i/>";
        }
        out += szTag;
        out += "</w:rPr></w:pPr>";
        // One w:r per run, each with its own formatting
        for (const Run& run : p.runs) {
            if (run.text.empty()) {
                continue;
            }
            out += "<w:r><w:rPr>";
            if (run.bold) {
                out += "<w:b/>";
            }
            if (run.italic) {
                out += "<w:i/>";
            }
            out += szTag + "</w:rPr>";
            // Newlines become line breaks inside the run
            size_t start = 0;
            while (true) {
                const size_t pos = run.text.find('\n', start);
                if (pos == std::string::npos) {
                    out += "<w:t xml:space=\"preserve\">" + escapeXml(run.text.substr(start)) + "</w:t>";
                    break;
                }
                out += "<w:t xml:space=\"preserve\">" + escapeXml(run.text.substr(start, pos - start)) + "</w:t><w:br/>";
                start = pos + 1;
            }
            out += "</w:r>";
        }
        out += "</w:p>";
    }
    out += "<w:sectPr><w:pgMar w:top=\"" + std::to_string(doc.margins.top * 15)
         + "\" w:right=\"" + std::to_string(doc.margins.right * 15)
         + "\" w:bottom=\"" + std::to_string(doc.margins.bottom * 15)
         + "\" w:left=\"" + std::to_string(doc.margins.left * 15)
         + "\" w:header=\"720\" w:footer=\"720\" w:gutter=\"0\"/></w:sectPr>";
    out += "</w:body></w:document>";
    return out;
}

/** Builds a complete .docx file: the OPC package with document, styles and relationships. */
inline std::string buildDocx(const Document& doc) {
    ZipWriter zip;
    zip.add("[Content_Types].xml", contentTypesXml());
    zip.add("_rels/.rels", rootRelsXml());
    zip.add("word/document.xml", buildDocumentXml(doc));
    zip.add("word/_rels/document.xml.rels", documentRelsXml());
    zip.add("word/styles.xml", stylesXml());
    return zip.finish();
}

} // namespace docx
} // namespace tactwrite