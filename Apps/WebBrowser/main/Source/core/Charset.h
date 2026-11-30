#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace web {

void appendUtf8(std::string& out, uint32_t codepoint);

/** Reads one character of valid UTF-8 and advances the position */
uint32_t nextUtf8(const char* text, size_t length, size_t& position);

/** An ASCII stand-in for a character that the font lacks. Never NULL, "?" when there is none. */
const char* asciiFallback(uint32_t codepoint);

/** Turns the bytes of a page into UTF-8, chunk by chunk */
class TextDecoder {
public:
    /**
     * @param charset from the Content-Type header, or "" to look for it at the start of the page
     */
    void begin(const std::string& charset);

    /** Appends the decoded text to @a out */
    void feed(const char* data, size_t length, std::string& out);

    /** Appends what was held back to find the character set. Call after the last chunk. */
    void finish(std::string& out);

private:
    std::string prefix;
    void decode(const char* data, size_t length, std::string& out);
    void drain(std::string& out);
    static void single(unsigned char byte, std::string& out);
    bool detected = false;
    bool latin = false;
    // An incomplete UTF-8 sequence at the end of the previous chunk
    unsigned char pending[4] = {};
    size_t pendingLength = 0;

    void select(const std::string& charset);
};

}
