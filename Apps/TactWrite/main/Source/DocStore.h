// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Document.h"

#include <string>

namespace tactwrite {

/** Serializes a document to the internal .tdoc text format. */
std::string serializeDocument(const Document& doc);

/** Parses the .tdoc format; returns false when the content is not a valid document. */
bool parseDocument(const std::string& content, Document& doc);

/** Writes to @a path atomically (temporary file plus rename). Returns false on I/O errors. */
bool saveDocumentToFile(const std::string& path, const Document& doc);

/** Reads and parses @a path. Returns false when the file is missing or malformed. */
bool loadDocumentFromFile(const std::string& path, Document& doc);

} // namespace tactwrite