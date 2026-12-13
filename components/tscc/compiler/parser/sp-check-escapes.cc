/**
 * @file sp-check-escapes.cc
 * @brief Escape sequence diagnostics.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Report the first missing hex digit or terminator of each escape.
 * @param token Quoted literal with its original UTF-8 spelling.
 */
void Parser::CheckEscapes(const Token& token) {
    const auto text = token.text_;
    if (text.find('\\') == text.npos) {
        return;
    }
    size_t position = token.start_;
    for (size_t i = 0; i < text.size();) {
        const auto byte = static_cast<unsigned char>(text[i++]);
        if ((byte & 0xc0) != 0x80) {
            position += byte >= 0xf0 ? 2 : 1;
        }
        if (byte != '\\' || i == text.size()) {
            continue;
        }
        if (text[i] == '\\') {
            ++i;
            ++position;
            continue;
        }
        if (text[i] >= '0' && text[i] <= '9') {
            const auto start     = i;
            const auto maxDigits = text[i] < '4' ? 3u : 2u;
            if (text[i] >= '8') {
                errors_.push_back({1488, position - 1, position + 1, token.byte_ + i - 1});
                continue;
            }
            while (i < text.size() && i - start < maxDigits && text[i] >= '0' && text[i] <= '7') {
                ++i;
            }
            if (i - start > 1 || text[start] != '0' ||
                (i < text.size() && (text[i] == '8' || text[i] == '9'))) {
                errors_.push_back(
                    {1487, position - 1, position + (i - start), token.byte_ + start - 1});
            }
            position += i - start;
            continue;
        }
        if (text[i] != 'x' && text[i] != 'u') {
            continue;
        }
        const size_t width = text[i++] == 'x' ? 2 : 4;
        ++position;
        const bool extended = width == 4 && i < text.size() && text[i] == '{';
        if (extended) {
            ++i;
            ++position;
        }
        const auto first = i;
        unsigned   value = 0;
        while (i < text.size() && (extended || i - first < width)) {
            const auto c = text[i];
            unsigned   digit;
            if (c >= '0' && c <= '9') {
                digit = c - '0';
            } else if (c >= 'a' && c <= 'f') {
                digit = c - 'a' + 10;
            } else if (c >= 'A' && c <= 'F') {
                digit = c - 'A' + 10;
            } else {
                break;
            }
            if (value <= 0x10ffff) {
                value = value * 16 + digit;
            }
            ++position;
            ++i;
        }
        if (first == i || (!extended && i - first != width)) {
            errors_.push_back({1125, position, position, token.byte_ + i});
        } else if (extended && value > 0x10ffff) {
            errors_.push_back({1198, position - (i - first), position, token.byte_ + first});
        } else if (extended && (i == text.size() || text[i] != '}')) {
            errors_.push_back({1199, position, position, token.byte_ + i});
        }
    }
}

}
