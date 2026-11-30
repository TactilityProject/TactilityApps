#pragma once

#include <string>

namespace web {

/** True for http:// and https:// URLs */
bool isWebUrl(const std::string& url);

/** True for file:// URLs */
bool isFileUrl(const std::string& url);

/** The file:// URL of an absolute path */
std::string fileUrl(const std::string& path);

/** The path of a file:// URL, without percent-encoding, query and fragment */
std::string filePath(const std::string& url);

/** True when two web URLs have the same scheme, host and port. Both as resolveUrl() writes them. */
bool isSameOrigin(const std::string& first, const std::string& second);

/** The URL without its #fragment */
std::string withoutFragment(const std::string& url);

/** The part after '#', or "" */
std::string fragmentOf(const std::string& url);

/**
 * Resolves a link against the URL of its page.
 * Only a file:// page can link to a file.
 * @return the absolute http(s) or file URL, or "" when the link is empty or not allowed (mailto:, javascript:, ...)
 */
std::string resolveUrl(const std::string& base, const std::string& reference);

/** Turns what was typed into a URL: adds https://, or searches for text that isn't an address */
std::string urlFromInput(const std::string& input);

}
