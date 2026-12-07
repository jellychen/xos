/**
 * @file utf8.h
 * @brief Validates, traverses and converts UTF-8 by Unicode scalar value.
 */

#ifndef COMMON_STRINGS_UTF8_H
#define COMMON_STRINGS_UTF8_H

#include "search.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace XOS::Common {

/**
 * @brief Consume one well-formed scalar from the start of a UTF-8 view.
 * @param text Borrowed view advanced past the scalar on success.
 * @return Decoded scalar, including U+0000, or no value for empty or invalid input.
 */
[[nodiscard]] std::optional<char32_t> ConsumeUtf8(std::string_view& text) noexcept;

/**
 * @brief Check that each encoded code point is a Unicode scalar in its shortest UTF-8 form.
 * @param text Borrowed byte string, which may contain embedded NUL bytes.
 * @return True if the complete string is valid UTF-8, including an empty string.
 */
[[nodiscard]] bool IsValidUtf8(std::string_view text) noexcept;

/**
 * @brief Count scalars in a UTF-8 view.
 * @param text Borrowed UTF-8 bytes.
 * @return Scalar count, or no value when any byte is malformed.
 */
[[nodiscard]] std::optional<std::size_t> CountUtf8(std::string_view text) noexcept;

/**
 * @brief Borrow a contiguous slice measured by Unicode scalar index.
 * @param text UTF-8 storage that must outlive the result.
 * @param start Inclusive index. Negative indices count from the end.
 * @param end Exclusive index. Negative indices count from the end.
 * @return Borrowed whole-scalar slice, or no value if the full input is invalid UTF-8.
 */
[[nodiscard]] std::optional<std::string_view> SliceUtf8(
    std::string_view text,
    std::ptrdiff_t   start = 0,
    std::ptrdiff_t   end   = kStringEnd) noexcept;

/**
 * @brief Append one Unicode scalar as UTF-8.
 * @param output Destination string. Existing bytes are left intact.
 * @param scalar Unicode code point. Surrogates and values above U+10FFFF are rejected.
 * @return True when the encoded bytes were appended.
 * @throws std::length_error If the result exceeds string capacity.
 * @throws std::bad_alloc If the destination cannot grow.
 */
[[nodiscard]] bool AppendUtf8(std::string& output, char32_t scalar);

/**
 * @brief Encode a sequence of Unicode scalars as UTF-8.
 * @param scalars Borrowed Unicode code points.
 * @return Owned UTF-8 string or no value for invalid scalars.
 * @throws std::length_error If the result exceeds string capacity.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> EncodeUtf8(std::span<const char32_t> scalars);

/**
 * @brief Decode a complete UTF-8 byte string as Unicode scalars.
 * @param text Borrowed UTF-8 bytes.
 * @return Owned UTF-32 string or no value for malformed UTF-8.
 * @throws std::length_error If the result exceeds string capacity.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::u32string> DecodeUtf8(std::string_view text);

}  // namespace XOS::Common

#endif  // COMMON_STRINGS_UTF8_H
