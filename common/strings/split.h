/**
 * @file split.h
 * @brief Splits and trims strings using views of caller-owned storage.
 */

#ifndef COMMON_STRINGS_SPLIT_H
#define COMMON_STRINGS_SPLIT_H

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace XOS::Common {

/**
 * @brief Delimiters treated as whitespace by byte-string operations.
 */
inline constexpr std::string_view kAsciiWhitespace = " \t\n\v\f\r";

/**
 * @brief Drop a leading run of bytes found in a delimiter set.
 * @param text Borrowed input that must outlive the returned view.
 * @param bytes Set of individual bytes to strip. Defaults to ASCII whitespace.
 * @return Trimmed view, possibly empty.
 */
[[nodiscard]] constexpr std::string_view StripLeft(
    std::string_view text,
    std::string_view bytes = kAsciiWhitespace) noexcept {
    const auto first = text.find_first_not_of(bytes);
    return text.substr(first == std::string_view::npos ? text.size() : first);
}

/**
 * @brief Drop a trailing run of bytes found in a delimiter set.
 * @param text Borrowed input that must outlive the returned view.
 * @param bytes Set of individual bytes to strip. Defaults to ASCII whitespace.
 * @return Trimmed view, possibly empty.
 */
[[nodiscard]] constexpr std::string_view StripRight(
    std::string_view text,
    std::string_view bytes = kAsciiWhitespace) noexcept {
    const auto last = text.find_last_not_of(bytes);
    return text.substr(0, last == std::string_view::npos ? 0 : last + 1);
}

/**
 * @brief Strip specified bytes from both ends.
 * @param text Borrowed input that must outlive the returned view.
 * @param bytes Set of individual bytes to strip. Defaults to ASCII whitespace.
 * @return Trimmed view, possibly empty.
 */
[[nodiscard]] constexpr std::string_view Strip(
    std::string_view text,
    std::string_view bytes = kAsciiWhitespace) noexcept {
    return StripRight(StripLeft(text, bytes), bytes);
}

/**
 * @brief Split from the left using an exact separator or runs of ASCII whitespace.
 * @param text Borrowed input that must outlive every returned view.
 * @param separator Exact, nonempty delimiter. Omit it to collapse whitespace runs and drop
 *                  whitespace at the leading edge and after the last field.
 * @param maxSplits Maximum separators to consume. The default consumes all separators.
 * @return Borrowed fields. The vector owns the views but never copies their bytes.
 * @throws std::invalid_argument If an explicit separator is empty.
 * @throws std::bad_alloc If vector storage cannot grow.
 */
[[nodiscard]] std::vector<std::string_view> Split(
    std::string_view                text,
    std::optional<std::string_view> separator = std::nullopt,
    std::size_t                     maxSplits = std::string_view::npos);

/**
 * @brief Split from the right and return fields in their original order.
 * @param text Borrowed input that must outlive every returned view.
 * @param separator Exact, nonempty delimiter, or no value for runs of ASCII whitespace.
 * @param maxSplits Maximum separators to consume from the right.
 * @return Borrowed fields in input order.
 * @throws std::invalid_argument If an explicit separator is empty.
 * @throws std::bad_alloc If vector storage cannot grow.
 */
[[nodiscard]] std::vector<std::string_view> ReverseSplit(
    std::string_view                text,
    std::optional<std::string_view> separator = std::nullopt,
    std::size_t                     maxSplits = std::string_view::npos);

/**
 * @brief Partition at the first exact separator.
 * @param text Borrowed input that must outlive every returned view.
 * @param separator Nonempty substring to find.
 * @return Prefix, matched separator and suffix. If absent, only the prefix contains the input.
 * @throws std::invalid_argument If the separator is empty.
 */
[[nodiscard]] std::array<std::string_view, 3> Partition(
    std::string_view text,
    std::string_view separator);

/**
 * @brief Partition at the last exact separator.
 * @param text Borrowed input that must outlive every returned view.
 * @param separator Nonempty substring to find.
 * @return Prefix, matched separator and suffix. If absent, only the suffix contains the input.
 * @throws std::invalid_argument If the separator is empty.
 */
[[nodiscard]] std::array<std::string_view, 3> ReversePartition(
    std::string_view text,
    std::string_view separator);

/**
 * @brief Split bytes at LF, CR and CRLF line endings.
 * @param text Borrowed input that must outlive every returned view.
 * @param keepEnds Whether to include each matched line ending in the corresponding view.
 * @return Line views with no extra empty line after a final line break.
 * @throws std::bad_alloc If vector storage cannot grow.
 */
[[nodiscard]] std::vector<std::string_view> SplitLines(
    std::string_view text,
    bool             keepEnds = false);

}  // namespace XOS::Common

#endif  // COMMON_STRINGS_SPLIT_H
