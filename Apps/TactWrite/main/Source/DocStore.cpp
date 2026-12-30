// SPDX-License-Identifier: Apache-2.0
#include "DocStore.h"

#include <cstdio>
#include <unistd.h>
#include <cerrno>

#include <vector>

namespace tactwrite {
namespace {

constexpr const char* kMagic = "TDOC2";

/** Backslashes and newlines are the only characters that need escaping; a text
 *  line is therefore always exactly one line of the file. */
std::string escapeText(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        if (c == '\\') {
            out += "\\\\";
        } else if (c == '\n') {
            out += "\\n";
        } else {
            out += c;
        }
    }
    return out;
}

std::string unescapeText(const std::string& escaped) {
    std::string out;
    out.reserve(escaped.size());
    for (size_t i = 0; i < escaped.size(); ++i) {
        if (escaped[i] == '\\' && i + 1 < escaped.size()) {
            const char n = escaped[++i];
            if (n == 'n') {
                out += '\n';
            } else if (n == '\\') {
                out += '\\';
            } else {
                // Tolerate unknown escapes instead of rejecting the file
                out += '\\';
                out += n;
            }
        } else {
            out += escaped[i];
        }
    }
    return out;
}

std::vector<std::string> splitLines(const std::string& content) {
    std::vector<std::string> lines;
    size_t start = 0;
    while (start <= content.size()) {
        const size_t pos = content.find('\n', start);
        if (pos == std::string::npos) {
            lines.push_back(content.substr(start));
            break;
        }
        lines.push_back(content.substr(start, pos - start));
        start = pos + 1;
    }
    // A trailing newline yields one empty element that carries no line
    if (!lines.empty() && lines.back().empty() && !content.empty() && content.back() == '\n') {
        lines.pop_back();
    }
    return lines;
}

} // namespace

std::string serializeDocument(const Document& doc) {
    std::string out;
    out += kMagic;
    out += '\n';
    out += "MARGIN " + std::to_string(doc.margins.left) + " " + std::to_string(doc.margins.right) + " "
         + std::to_string(doc.margins.top) + " " + std::to_string(doc.margins.bottom) + "\n";
    out += "SIZE " + std::to_string(doc.fontSize) + "\n";
    for (const Paragraph& p : doc.paragraphs) {
        out += "PARA " + std::to_string(static_cast<int>(p.align)) + "\n";
        for (const Run& run : p.runs) {
            out += "RUN " + std::to_string(run.bold ? 1 : 0) + " " + std::to_string(run.italic ? 1 : 0) + "\n";
            out += escapeText(run.text);
            out += '\n';
        }
    }
    return out;
}

bool parseDocument(const std::string& content, Document& doc) {
    const std::vector<std::string> lines = splitLines(content);
    if (lines.empty() || lines[0] != kMagic) {
        return false;
    }
    Document parsed;
    parsed.paragraphs.clear();
    bool haveMargins = false;
    bool haveSize = false;
    size_t i = 1;
    while (i < lines.size()) {
        const std::string& line = lines[i];
        if (line.rfind("MARGIN ", 0) == 0) {
            int l = 0;
            int r = 0;
            int t = 0;
            int b = 0;
            if (sscanf(line.c_str() + 7, "%d %d %d %d", &l, &r, &t, &b) != 4) {
                return false;
            }
            parsed.margins = Margins{l, r, t, b};
            haveMargins = true;
        } else if (line.rfind("SIZE ", 0) == 0) {
            int s = 0;
            if (sscanf(line.c_str() + 5, "%d", &s) != 1) {
                return false;
            }
            parsed.fontSize = s;
            haveSize = true;
        } else if (line.rfind("PARA ", 0) == 0) {
            int align = 0;
            if (sscanf(line.c_str() + 5, "%d", &align) != 1) {
                return false;
            }
            Paragraph p;
            p.runs.clear(); // the RUN lines below fill it; none means rejection
            p.align = (align >= 0 && align <= 2) ? static_cast<Align>(align) : Align::Left;
            // A paragraph is one or more RUN blocks; each is a "RUN <b> <i>"
            // line followed by exactly one (possibly empty) escaped text line.
            while (i + 1 < lines.size() && lines[i + 1].rfind("RUN ", 0) == 0) {
                ++i;
                int bold = 0;
                int italic = 0;
                if (sscanf(lines[i].c_str() + 4, "%d %d", &bold, &italic) != 2) {
                    return false;
                }
                if (i + 1 >= lines.size()) {
                    return false;
                }
                Run run;
                run.bold = bold != 0;
                run.italic = italic != 0;
                run.text = unescapeText(lines[++i]);
                p.runs.push_back(std::move(run));
            }
            if (p.runs.empty()) {
                return false; // Paragraph without runs
            }
            parsed.paragraphs.push_back(std::move(p));
        } else {
            return false; // Unknown line
        }
        ++i;
    }
    if (!haveMargins || !haveSize || parsed.paragraphs.empty()) {
        return false;
    }
    doc = std::move(parsed);
    doc.path.clear();
    doc.dirty = false;
    return true;
}

bool saveDocumentToFile(const std::string& path, const Document& doc) {
    const std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (f == nullptr) {
        return false;
    }
    const std::string data = serializeDocument(doc);
    const size_t wrote = fwrite(data.data(), 1, data.size(), f);
    fclose(f);
    if (wrote != data.size()) {
        unlink(tmp.c_str());
        return false;
    }
    if (rename(tmp.c_str(), path.c_str()) != 0) {
        // FatFs on the SD card refuses to rename over an existing file (errno
        // EEXIST), so saving over a path that already exists would otherwise
        // report "could not write". Remove the old target and retry; the temp
        // file holds the new content until the rename lands. Any other failure
        // (e.g. an I/O error) leaves the existing file untouched.
        if (errno == EEXIST) {
            unlink(path.c_str());
            if (rename(tmp.c_str(), path.c_str()) != 0) {
                unlink(tmp.c_str());
                return false;
            }
        } else {
            unlink(tmp.c_str());
            return false;
        }
    }
    return true;
}

bool loadDocumentFromFile(const std::string& path, Document& doc) {
    FILE* f = fopen(path.c_str(), "rb");
    if (f == nullptr) {
        return false;
    }
    std::string content;
    char buf[1024];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        content.append(buf, n);
    }
    fclose(f);
    return parseDocument(content, doc);
}

} // namespace tactwrite