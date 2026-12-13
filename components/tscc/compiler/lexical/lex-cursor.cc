/**
 * @file lex-cursor.cc
 * @brief Decode UTF-8 identifiers and match Unicode whitespace and escape sequences.
 */

#include "lex-cursor.h"
#include "lex-spelling.h"
#include "lex-unicode.h"

#include <algorithm>
#include <charconv>

namespace XOS::TSCC::Detail {

namespace {

/**
 * @brief Check identifier membership using the ASCII fast path or Unicode property ranges.
 * @param scalar Decoded Unicode value.
 * @param first True for the first identifier character.
 * @return True for an allowed identifier character in this position.
 */
bool Allowed(char32_t scalar, bool first) noexcept {
    if (scalar < 128) {
        return scalar == '$' || scalar == '_' || (scalar >= 'a' && scalar <= 'z') ||
               (scalar >= 'A' && scalar <= 'Z') || (!first && scalar >= '0' && scalar <= '9');
    }

    if (!first && (scalar == 0x200c || scalar == 0x200d)) {
        return true;
    }

    /*
     * An odd number of interval boundaries precede a character inside a property range.
     */
    if (first) {
        return (std::upper_bound(std::begin(kStart), std::end(kStart), scalar) - kStart) % 2;
    }
    return (std::upper_bound(std::begin(kContinue), std::end(kContinue), scalar) - kContinue) % 2;
}

}

/**
 * @brief Decode a scalar without reading beyond the current file.
 * @param width Validated UTF-8 length, one byte on decoding failure.
 * @return Unicode scalar or replacement character.
 */
char32_t Cursor::Scalar(size_t& width) const noexcept {
    /*
     * Malformed bytes advance one at a time so a following valid token remains visible.
     */
    width           = 1;
    const auto lead = Peek();
    if (lead < 128) {
        return lead;
    }
    if (lead < 0xc2 || lead > 0xf4) {
        return 0xfffd;
    }

    /*
     * Exclude overlong encodings, surrogate code points and values beyond Unicode.
     */
    const size_t count = lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
    char32_t     value = lead & (0x7f >> count);
    for (size_t i = 1; i < count; ++i) {
        if ((Peek(i) & 0xc0) != 0x80) {
            return 0xfffd;
        }
        value = (value << 6) | (Peek(i) & 0x3f);
    }
    if ((count == 3 && value < 0x800) || (count == 4 && value < 0x10000) ||
        (value >= 0xd800 && value <= 0xdfff) || value > 0x10ffff) {
        return 0xfffd;
    }

    width = count;
    return value;
}

/**
 * @brief Consume one non-line-breaking whitespace character.
 * @return True if the cursor moved to the next character.
 */
bool Cursor::Space() noexcept {
    if (Peek() < 128) {
        return Take(' ') || Take('\t') || Take('\v') || Take('\f');
    }

    /*
     * ECMAScript includes BOM and Unicode Space_Separator characters.
     */
    size_t     width = 0;
    const auto value = Scalar(width);
    if (value == 0xfeff || value == 0x85 || value == 0xa0 || value == 0x1680 ||
        (value >= 0x2000 && value <= 0x200a) || value == 0x202f || value == 0x205f ||
        value == 0x3000) {
        offset_ += width;
        return true;
    }
    return false;
}

/**
 * @brief Decode a possible identifier part, committing only after validation.
 * @param first True for the first character.
 * @param scalar Decoded value for keyword recognition.
 * @return True for a consumed identifier character.
 */
bool Cursor::IdentifierPart(bool first, char32_t& scalar) noexcept {
    /*
     * The ordinary ASCII path avoids code point tables and temporary storage.
     */
    size_t width = 1;
    scalar       = Peek();
    if (scalar == '\\' && Peek(1) == 'u') {
        const bool braced = Peek(2) == '{';
        const auto start  = offset_ + (braced ? 3 : 2);
        const auto end    = braced ? source_.find('}', start) : start + 4;
        if (end == std::string_view::npos || end > source_.size() || start == end) {
            return false;
        }

        /*
         * Reject partial escapes before committing a byte range.
         */
        unsigned   value = 0;
        const auto result =
            std::from_chars(source_.data() + start, source_.data() + end, value, 16);
        if (result.ec != std::errc{} || result.ptr != source_.data() + end || value > 0x10ffff) {
            return false;
        }
        scalar = value;
        width  = end - offset_ + braced;
    } else if (scalar >= 128) {
        scalar = Scalar(width);
    }

    if (!Allowed(scalar, first)) {
        return false;
    }

    offset_ += width;
    return true;
}

/**
 * @brief Classify a name after decoding escapes without allocating a temporary string.
 * @return Keyword, ordinary name, private name or unconsumed Unknown.
 */
Kind Cursor::Word() noexcept {
    /*
     * Only ASCII names up to the longest grammar keyword can be reserved words.
     */
    const size_t begin       = offset_;
    const bool   privateName = Take('#');
    char         decoded[11];
    size_t       length = 0;
    char32_t     scalar = 0;

    while (IdentifierPart(length == 0, scalar)) {
        if (length < sizeof(decoded)) {
            decoded[length] = scalar < 128 ? static_cast<char>(scalar) : 0;
        }
        ++length;
    }

    if (!length) {
        offset_ = begin;
        return Kind::UNKNOWN;
    }
    if (privateName) {
        return Kind::PRIVATE_IDENTIFIER;
    }
    return length > sizeof(decoded) ? Kind::IDENTIFIER : Keyword({decoded, length});
}

}
