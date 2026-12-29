/**
 * @file unicode.h
 * @brief Converts native input text between UTF-8 and UTF-16.
 */

#ifndef NXR_UI_BACKEND_UNICODE_H
#define NXR_UI_BACKEND_UNICODE_H

#include <string>
#include <string_view>

namespace XOS::UI::Detail {

/**
 * @brief Check that UTF-16 surrogate pairs are complete and correctly ordered.
 * @param text Borrowed UTF-16 code units.
 * @return True if all units form valid Unicode scalar values.
 */
[[nodiscard]] bool IsWellFormedUtf16(std::u16string_view text) noexcept;

/**
 * @brief Check whether an offset falls within a string without splitting a surrogate pair.
 * @param text Borrowed UTF-16 text.
 * @param offset Code unit offset, including the end of the string.
 * @return True when the offset is a scalar boundary.
 */
[[nodiscard]] bool IsUtf16Boundary(std::u16string_view text, std::size_t offset) noexcept;

/**
 * @brief Convert a UTF-8 string to portable UTF-16 input.
 * @param text UTF-8 text.
 * @return UTF-16 code units.
 */
[[nodiscard]] std::u16string ToUtf16(std::string_view text);

/**
 * @brief Compare a UTF-8 update with committed UTF-16 without allocating a converted document.
 * @param current Current item identity, if available.
 * @param utf8 Utf8.
 * @return True if both inputs represent the same text.
 */
[[nodiscard]] bool EqualsUtf8(std::u16string_view current, std::string_view utf8) noexcept;

/**
 * @brief Convert portable UTF-16 input to UTF-8.
 * @param text UTF-16 text.
 * @return UTF-8 bytes.
 */
[[nodiscard]] std::string ToUtf8(std::u16string_view text);

}

#endif
