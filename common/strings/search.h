/**
 * @file search.h
 * @brief Provides bounded byte slicing, searching and membership tests.
 */

#ifndef COMMON_STRINGS_SEARCH_H
#define COMMON_STRINGS_SEARCH_H

#include <algorithm>
#include <cstddef>
#include <limits>
#include <optional>
#include <string_view>

namespace XOS::Common {

/**
 * @brief Default exclusive terminal index for a byte or code-point slice.
 */
inline constexpr auto kStringEnd = std::numeric_limits<std::ptrdiff_t>::max();

namespace Detail {

/**
 * @brief Convert a relative index to an offset clamped to the input length.
 * @param index Signed zero-based index. Negative values count back from the end.
 * @param length Number of available units.
 * @return Offset from 0 through length, inclusive.
 */
[[nodiscard]] constexpr std::size_t ClampStringIndex(
    std::ptrdiff_t index,
    std::size_t    length) noexcept {
    if (index >= 0) {
        return std::min(static_cast<std::size_t>(index), length);
    }
    // Negate after adding one to accommodate the smallest signed index.
    const auto distance = static_cast<std::size_t>(-(index + 1)) + 1;
    return length - std::min(length, distance);
}

/**
 * @brief Valid byte window retaining its position in the source string.
 */
struct StringSearchRange {
    /**
     * @brief Borrowed matches must be contained within this view.
     */
    std::string_view bytes_;

    /**
     * @brief Starting position of the range within the original text.
     */
    std::size_t start_;
};

/**
 * @brief Resolve a Python-style bounded search window.
 * @param text Borrowed original input.
 * @param start Inclusive byte index, with negative values relative to the end.
 * @param end Exclusive byte index, with negative values relative to the end.
 * @return Borrowed window or no window when start exceeds the input or normalized end.
 */
[[nodiscard]] constexpr std::optional<StringSearchRange>
GetSearchRange(std::string_view text, std::ptrdiff_t start, std::ptrdiff_t end) noexcept {
    if (start > 0 && static_cast<std::size_t>(start) > text.size()) {
        return std::nullopt;
    }
    const auto first = ClampStringIndex(start, text.size());
    const auto last  = ClampStringIndex(end, text.size());
    if (last < first) {
        return std::nullopt;
    }
    return StringSearchRange{text.substr(first, last - first), first};
}

}  // namespace Detail

/**
 * @brief Select a byte slice without allocating.
 * @param text Borrowed input, whose storage must outlive the result.
 * @param start Inclusive start index, clamped to the input. Negative values count from the end.
 * @param end Exclusive end index, clamped to the input. Negative values count from the end.
 * @return Borrowed slice, empty when the normalized end precedes start.
 */
[[nodiscard]] constexpr std::string_view
Slice(std::string_view text, std::ptrdiff_t start = 0, std::ptrdiff_t end = kStringEnd) noexcept {
    const auto first = Detail::ClampStringIndex(start, text.size());
    const auto last  = Detail::ClampStringIndex(end, text.size());
    return text.substr(first, std::max(first, last) - first);
}

/**
 * @brief Find the first occurrence fully contained within a byte window.
 * @param text Borrowed source bytes.
 * @param needle Byte sequence to match. An empty sequence matches at the window start.
 * @param start Inclusive search index, with negative values relative to the end.
 * @param end Exclusive search index, with negative values relative to the end.
 * @return Absolute byte offset or std::string_view::npos.
 */
[[nodiscard]] constexpr std::size_t Find(
    std::string_view text,
    std::string_view needle,
    std::ptrdiff_t   start = 0,
    std::ptrdiff_t   end   = kStringEnd) noexcept {
    const auto range = Detail::GetSearchRange(text, start, end);
    if (!range) {
        return std::string_view::npos;
    }
    const auto offset = range->bytes_.find(needle);
    return offset == std::string_view::npos ? offset : range->start_ + offset;
}

/**
 * @brief Find the last occurrence fully contained within a byte window.
 * @param text Borrowed source bytes.
 * @param needle Byte sequence to match. An empty sequence matches at the window end.
 * @param start Inclusive search index, with negative values relative to the end.
 * @param end Exclusive search index, with negative values relative to the end.
 * @return Absolute byte offset or std::string_view::npos.
 */
[[nodiscard]] constexpr std::size_t ReverseFind(
    std::string_view text,
    std::string_view needle,
    std::ptrdiff_t   start = 0,
    std::ptrdiff_t   end   = kStringEnd) noexcept {
    const auto range = Detail::GetSearchRange(text, start, end);
    if (!range) {
        return std::string_view::npos;
    }
    const auto offset = range->bytes_.rfind(needle);
    return offset == std::string_view::npos ? offset : range->start_ + offset;
}

/**
 * @brief Count nonoverlapping matches in a byte window.
 * @param text Borrowed source bytes.
 * @param needle Bytes to match. The empty sequence matches between bytes and at both ends.
 * @param start Inclusive search index, with negative values relative to the end.
 * @param end Exclusive search index, with negative values relative to the end.
 * @return Number of matches or zero when the search window is invalid.
 */
[[nodiscard]] constexpr std::size_t Count(
    std::string_view text,
    std::string_view needle,
    std::ptrdiff_t   start = 0,
    std::ptrdiff_t   end   = kStringEnd) noexcept {
    const auto range = Detail::GetSearchRange(text, start, end);
    if (!range) {
        return 0;
    }
    if (needle.empty()) {
        return range->bytes_.size() + 1;
    }

    // Advance past each complete match to avoid counting overlapping occurrences.
    std::size_t matches = 0;
    auto        offset  = range->bytes_.find(needle);
    while (offset != std::string_view::npos) {
        ++matches;
        offset = range->bytes_.find(needle, offset + needle.size());
    }
    return matches;
}

/**
 * @brief Check whether a selected byte range begins with a prefix.
 * @param text Borrowed source bytes.
 * @param prefix Expected prefix, which may be empty.
 * @param start Inclusive range index, with negative values relative to the end.
 * @param end Exclusive range index, with negative values relative to the end.
 * @return True if the prefix fits and matches at the start of a valid range.
 */
[[nodiscard]] constexpr bool StartsWith(
    std::string_view text,
    std::string_view prefix,
    std::ptrdiff_t   start = 0,
    std::ptrdiff_t   end   = kStringEnd) noexcept {
    const auto range = Detail::GetSearchRange(text, start, end);
    return range && range->bytes_.starts_with(prefix);
}

/**
 * @brief Check whether a selected byte range ends with a suffix.
 * @param text Borrowed source bytes.
 * @param suffix Expected suffix, which may be empty.
 * @param start Inclusive range index, with negative values relative to the end.
 * @param end Exclusive range index, with negative values relative to the end.
 * @return True if the suffix fits and matches at the end of a valid range.
 */
[[nodiscard]] constexpr bool EndsWith(
    std::string_view text,
    std::string_view suffix,
    std::ptrdiff_t   start = 0,
    std::ptrdiff_t   end   = kStringEnd) noexcept {
    const auto range = Detail::GetSearchRange(text, start, end);
    return range && range->bytes_.ends_with(suffix);
}

/**
 * @brief Drop a prefix if it matches exactly.
 * @param text Borrowed bytes that must outlive the resulting view.
 * @param prefix Exact prefix to remove.
 * @return View of the input after the matching prefix, or the full input if absent.
 */
[[nodiscard]] constexpr std::string_view RemovePrefix(
    std::string_view text,
    std::string_view prefix) noexcept {
    if (text.starts_with(prefix)) {
        text.remove_prefix(prefix.size());
    }
    return text;
}

/**
 * @brief Drop a suffix if it matches exactly.
 * @param text Borrowed bytes that must outlive the resulting view.
 * @param suffix Exact suffix to remove.
 * @return View of the input before the matching suffix, or the full input if absent.
 */
[[nodiscard]] constexpr std::string_view RemoveSuffix(
    std::string_view text,
    std::string_view suffix) noexcept {
    if (text.ends_with(suffix)) {
        text.remove_suffix(suffix.size());
    }
    return text;
}

}  // namespace XOS::Common

#endif  // COMMON_STRINGS_SEARCH_H
