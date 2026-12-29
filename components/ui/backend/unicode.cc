/**
 * @file unicode.cc
 * @brief Uses Skia Unicode for desktop input encoding conversion.
 */

#include "unicode.h"

#include "modules/skunicode/include/SkUnicode.h"

#include <climits>

namespace XOS::UI::Detail {

/**
 * @brief Reject unmatched high and low surrogates before native text transfer.
 * @param text UTF-16 text to inspect.
 * @return True if the code units are well formed.
 */
bool IsWellFormedUtf16(std::u16string_view text) noexcept {
    for (std::size_t index = 0; index < text.size(); ++index) {
        const auto unit = text[index];
        if (unit >= 0xdc00 && unit <= 0xdfff) {
            return false;
        }
        if (unit >= 0xd800 && unit <= 0xdbff) {
            if (++index == text.size() || text[index] < 0xdc00 || text[index] > 0xdfff) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Check for a valid UTF-16 offset between scalar values.
 * @param text Borrowed UTF-16 text.
 * @param offset Requested code unit offset.
 * @return True when in bounds and outside a surrogate pair.
 */
bool IsUtf16Boundary(std::u16string_view text, std::size_t offset) noexcept {
    return offset <= text.size() &&
           (offset == text.size() || text[offset] < 0xdc00 || text[offset] > 0xdfff);
}

/**
 * @brief Compare a UTF-8 update with committed UTF-16 without allocating a converted document.
 * @param current Current item identity, if available.
 * @param utf8 Utf8.
 * @return True if both inputs represent the same text.
 */
bool EqualsUtf8(std::u16string_view current, std::string_view utf8) noexcept {
    if (current.size() > utf8.size() || utf8.size() > INT_MAX) {
        return false;
    }
    std::size_t byte  = 0;
    const auto  match = [&](unsigned value) {
        return byte < utf8.size() && static_cast<unsigned char>(utf8[byte++]) == value;
    };

    /*
     * Compare the canonical encoding. Overlong sequences and isolated surrogates never match.
     */
    for (std::size_t i = 0; i < current.size(); ++i) {
        unsigned c = current[i];
        if (c < 0x80) {
            if (!match(c)) {
                return false;
            }
            continue;
        }
        if (c < 0x800) {
            if (!match(0xc0 | (c >> 6))) {
                return false;
            }
        } else {
            if (c >= 0xd800 && c <= 0xdfff) {
                if (c >= 0xdc00 || ++i == current.size() || current[i] < 0xdc00 ||
                    current[i] > 0xdfff) {
                    return false;
                }
                c = 0x10000 + ((c - 0xd800) << 10) + current[i] - 0xdc00;
                if (!match(0xf0 | (c >> 18)) || !match(0x80 | ((c >> 12) & 63))) {
                    return false;
                }
            } else if (!match(0xe0 | (c >> 12))) {
                return false;
            }
            if (!match(0x80 | ((c >> 6) & 63))) {
                return false;
            }
        }
        if (!match(0x80 | (c & 63))) {
            return false;
        }
    }
    return byte == utf8.size();
}

/**
 * @brief Convert UTF-8 without exposing a system-specific string type.
 * @param text Borrowed UTF-8 bytes.
 * @return Converted UTF-16 text.
 */
std::u16string ToUtf16(std::string_view text) {
    if (text.empty() || text.size() > INT_MAX) {
        return {};
    }
    return SkUnicode::convertUtf8ToUtf16(text.data(), static_cast<int>(text.size()));
}

/**
 * @brief Convert UTF-16 without changing the selected code unit indices.
 * @param text Borrowed UTF-16 code units.
 * @return Converted UTF-8 bytes.
 */
std::string ToUtf8(std::u16string_view text) {
    if (text.empty() || text.size() > INT_MAX) {
        return {};
    }
    const auto encoded = SkUnicode::convertUtf16ToUtf8(text.data(), static_cast<int>(text.size()));
    return std::string(encoded.c_str(), encoded.size());
}

}
