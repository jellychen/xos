/**
 * @file lex-quoted-name.cc
 * @brief Match special property names across escaped spellings.
 */

#include "lex-cursor.h"

#include <charconv>

namespace XOS::TSCC::Detail {

/**
 * @brief Decode hexadecimal and Unicode escapes while comparing a quoted name.
 * @param text Source spelling of the string literal.
 * @param keyword Expected ASCII name.
 * @return True for an exact decoded match.
 */
bool Cursor::MatchesKeyword(std::string_view text, std::string_view keyword) noexcept {
    if (text.size() < 2 || text.front() != text.back()) {
        return false;
    }
    return MatchesIdentifier(text.substr(1, text.size() - 2), keyword);
}

/**
 * @brief Compare escapes without allocating a decoded temporary string.
 * @param text Source spelling without quotes.
 * @param keyword Decoded ASCII name.
 * @return True for an exact match.
 */
bool Cursor::MatchesIdentifier(std::string_view text, std::string_view keyword) noexcept {
    if (text == keyword) {
        return true;
    }
    for (const char expected : keyword) {
        if (text.empty()) {
            return false;
        }
        const auto first = text.front();
        text.remove_prefix(1);
        if (first != '\\') {
            if (first != expected) {
                return false;
            }
            continue;
        }
        if (text.empty()) {
            return false;
        }

        const auto escape = text.front();
        text.remove_prefix(1);
        if (escape != 'u' && escape != 'x') {
            if (escape != expected) {
                return false;
            }
            continue;
        }
        const bool extended = escape == 'u' && text.starts_with('{');
        if (extended) {
            text.remove_prefix(1);
        }
        const auto count = extended ? text.find('}') : (escape == 'u' ? 4u : 2u);
        if (!count || count > text.size()) {
            return false;
        }
        unsigned    code   = 0;
        const auto* end    = text.data() + count;
        const auto  result = std::from_chars(text.data(), end, code, 16);
        if (result.ec != std::errc{} || result.ptr != end ||
            code != static_cast<unsigned char>(expected)) {
            return false;
        }
        text.remove_prefix(count + extended);
    }
    return text.empty();
}

}
