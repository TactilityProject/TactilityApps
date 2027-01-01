#pragma once

#include "Document.h"

#include <cstddef>
#include <string>
#include <utility>

namespace tactwrite {

/** Where a character position sits: the run index and the offset inside it.
 *  A position at a run boundary resolves to the left (ending) run. */
struct RunPos {
    size_t run = 0;
    size_t offset = 0;
};

/** Finds the run covering @a pos and the offset inside it. @a pos may equal the
 *  end of the last run. */
inline RunPos findRunAt(const Paragraph& paragraph, size_t pos) {
    size_t acc = 0;
    for (size_t i = 0; i < paragraph.runs.size(); ++i) {
        const size_t end = acc + paragraph.runs[i].text.size();
        if (pos <= end) {
            return {i, pos - acc};
        }
        acc = end;
    }
    return {paragraph.runs.size() - 1, paragraph.runs.back().text.size()};
}

/** Drops empty runs, then merges adjacent runs with equal formatting, keeping
 *  at least one run. Empties go first so their neighbours can merge. */
inline void normalizeRuns(Paragraph& paragraph) {
    std::vector<Run> out;
    out.reserve(paragraph.runs.size());
    for (Run& run : paragraph.runs) {
        if (!run.text.empty()) {
            out.push_back(std::move(run));
        }
    }
    std::vector<Run> merged;
    merged.reserve(out.size());
    for (Run& run : out) {
        if (!merged.empty() && merged.back().bold == run.bold &&
            merged.back().italic == run.italic) {
            merged.back().text += run.text;
        } else {
            merged.push_back(std::move(run));
        }
    }
    if (merged.empty()) {
        merged.emplace_back();
    }
    paragraph.runs = std::move(merged);
}

/** Inserts @a text at character position @a pos with the given formatting.
 *  Runs are split as needed; when a neighbouring run already has the
 *  formatting, the text joins it instead of creating a new run. */
inline void insertText(Paragraph& paragraph, size_t pos, const std::string& text,
                       bool bold, bool italic) {
    if (text.empty()) {
        return;
    }
    const size_t total = paragraph.text().size();
    if (pos > total) {
        pos = total;
    }
    const RunPos found = findRunAt(paragraph, pos);
    Run& target = paragraph.runs[found.run];
    const bool targetMatches = target.bold == bold && target.italic == italic;
    const bool atEnd = found.offset == target.text.size();

    if (targetMatches) {
        target.text.insert(found.offset, text);
    } else if (atEnd && found.run + 1 < paragraph.runs.size()) {
        Run& next = paragraph.runs[found.run + 1];
        if (next.bold == bold && next.italic == italic) {
            next.text.insert(0, text);
        } else {
            paragraph.runs.insert(paragraph.runs.begin() + static_cast<long>(found.run) + 1,
                                  Run{text, bold, italic});
        }
    } else {
        // Split the run at the insertion point
        Run right{target.text.substr(found.offset), target.bold, target.italic};
        target.text.resize(found.offset);
        paragraph.runs.insert(paragraph.runs.begin() + static_cast<long>(found.run) + 1,
                              Run{text, bold, italic});
        paragraph.runs.insert(paragraph.runs.begin() + static_cast<long>(found.run) + 2,
                              std::move(right));
    }
    normalizeRuns(paragraph);
}

/** Removes @a len characters starting at @a pos. */
inline void deleteText(Paragraph& paragraph, size_t pos, size_t len) {
    if (len == 0) {
        return;
    }
    size_t acc = 0;
    size_t remaining = len;
    const size_t delEnd = pos + len;
    for (Run& run : paragraph.runs) {
        if (remaining == 0) {
            break;
        }
        const size_t start = acc;
        const size_t end = acc + run.text.size();
        acc = end;
        if (end <= pos) {
            continue;  // run entirely before the deletion
        }
        if (start >= delEnd) {
            break;  // run entirely after the deletion
        }
        const size_t from = start > pos ? start : pos;
        const size_t to = end < delEnd ? end : delEnd;
        const size_t cutFrom = from - start;
        const size_t cutTo = to - start;
        run.text.erase(cutFrom, cutTo - cutFrom);
        remaining -= cutTo - cutFrom;
    }
    normalizeRuns(paragraph);
}

}  // namespace tactwrite