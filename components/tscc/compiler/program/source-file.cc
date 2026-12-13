/**
 * @file source-file.cc
 * @brief Original file coordinate conversion.
 */

#include "source-file.h"

#include <algorithm>

namespace XOS::TSCC {

/**
 * @brief Count UTF-16 units while coalescing CRLF into one line boundary.
 * @param offset Original UTF-8 byte offset clamped at EOF.
 * @return Zero-based line and column.
 */
std::pair<size_t, size_t> SourceFile::Locate(size_t offset) const noexcept {
    size_t line = 0, column = 0;
    for (size_t i = 0; i < std::min(offset, input_.size()); ++i) {
        const unsigned char c = input_[i];
        if (c == '\r' || c == '\n') {
            if (c != '\n' || !i || input_[i - 1] != '\r') {
                ++line;
            }
            column = 0;
        } else if (
            c == 226 && i + 2 < input_.size() && input_[i + 1] == '\x80' &&
            (input_[i + 2] == '\xa8' || input_[i + 2] == '\xa9')) {
            ++line;
            column = 0;
            i += 2;
        } else if ((c & 192) != 128) {
            column += 1 + (c >= 240);
        }
    }
    return {line, column};
}
}
