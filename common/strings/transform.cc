/**
 * @file transform.cc
 * @brief Implements bounded string construction without copying input pieces.
 */

#include "transform.h"
#include "../numerics/checked-math.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::Common {
namespace {

/**
 * @brief Add to an output size before allocating.
 * @param length Current byte total.
 * @param added Extra bytes.
 * @return Representable output length.
 * @throws std::length_error If the byte count would overflow size_t.
 */
std::size_t AddLength(std::size_t length, std::size_t added) {
    const auto total = CheckedAdd(length, added);
    if (!total) {
        throw std::length_error("String output is too large");
    }
    return *total;
}

/**
 * @brief Count nonoverlapping replacements up to a caller limit.
 * @param text Borrowed source bytes.
 * @param needle Matching sequence, which may be empty.
 * @param limit Maximum number of occurrences to count.
 * @return Number of matching replacement sites.
 */
std::size_t
CountReplacements(std::string_view text, std::string_view needle, std::size_t limit) noexcept {
    if (needle.empty()) {
        return std::min(limit, text.size() + 1);
    }
    // Stop counting once the required allocation size is known.
    std::size_t matches = 0;
    std::size_t start   = 0;
    while (matches < limit) {
        const auto offset = text.find(needle, start);
        if (offset == std::string_view::npos) {
            break;
        }
        start = offset + needle.size();
        ++matches;
    }
    return matches;
}

/**
 * @brief Accumulate a result length and copy each piece directly to its final string.
 * @tparam Text Borrowed piece type.
 * @param parts Ordered pieces.
 * @param separator Bytes to append between pieces.
 * @return Owned joined string.
 * @throws std::length_error If the result exceeds string capacity.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
template <class Text>
std::string JoinParts(std::span<const Text> parts, std::string_view separator) {
    if (parts.empty()) {
        return {};
    }
    const auto separators = CheckedMultiply(separator.size(), parts.size() - 1);
    if (!separators) {
        throw std::length_error("String output is too large");
    }

    // Precompute the exact combined length, including separators for empty pieces.
    auto length = *separators;
    for (const auto& part : parts) {
        length = AddLength(length, part.size());
    }
    std::string output;
    output.reserve(length);
    output.append(parts.front());
    for (const auto& part : parts.subspan(1)) {
        output.append(separator);
        output.append(part);
    }
    return output;
}

/**
 * @brief Visit source bytes together with the width of each replacement tab.
 * @tparam Emit Callable accepting the current byte and its expanded width.
 * @param text Borrowed source bytes.
 * @param tabSize Tab interval in bytes, zero when removing tabs.
 * @param emit Callback used for sizing or writing the result.
 * @throws Any exception emitted by the callback.
 */
template <class Emit>
void VisitExpanded(std::string_view text, std::size_t tabSize, Emit emit) {
    // Track only the offset within a tab interval to avoid an unbounded column counter.
    std::size_t column = 0;
    for (const char byte : text) {
        if (byte == '\t') {
            emit(byte, tabSize - column);
            column = 0;
        } else {
            emit(byte, 1);
            if (byte == '\r' || byte == '\n' || tabSize == 0 || column == tabSize - 1) {
                column = 0;
            } else {
                ++column;
            }
        }
    }
}

/**
 * @brief Expand an isolated tab by copying the unchanged prefix and suffix in bulk.
 * @param prefix Input preceding the only tab.
 * @param suffix Input following the tab.
 * @param tabSize Tab interval in bytes, zero when removing the tab.
 * @return Expanded string.
 */
std::string ExpandSingleTab(std::string_view prefix, std::string_view suffix, std::size_t tabSize) {
    std::size_t spaces = 0;
    if (tabSize != 0) {
        const auto lineBreak = prefix.find_last_of("\r\n");
        const auto column    = prefix.size() - (lineBreak == prefix.npos ? 0 : lineBreak + 1);
        spaces               = tabSize - column % tabSize;
    }
    std::string output;
    output.reserve(AddLength(prefix.size() + suffix.size(), spaces));
    output.append(prefix);
    output.append(spaces, ' ');
    output.append(suffix);
    return output;
}

}  // namespace

/**
 * @brief Combine borrowed views without intermediate strings.
 * @param parts Input views ordered as they should appear.
 * @param separator Bytes separating adjacent views.
 * @return Owned concatenation.
 * @throws std::length_error If the result exceeds string capacity.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
std::string Join(std::span<const std::string_view> parts, std::string_view separator) {
    return JoinParts(parts, separator);
}

/**
 * @brief Combine borrowed strings without copying the source containers.
 * @param parts Input strings ordered as they should appear.
 * @param separator Bytes separating adjacent strings.
 * @return Owned concatenation.
 * @throws std::length_error If the result exceeds string capacity.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
std::string Join(std::span<const std::string> parts, std::string_view separator) {
    return JoinParts(parts, separator);
}

/**
 * @brief Count matches, reserve once and copy source segments and replacements.
 * @param text Borrowed source bytes.
 * @param needle Sequence to match.
 * @param replacement Substitution bytes.
 * @param maxReplacements Maximum number of replacements to make.
 * @return Owned transformed string.
 * @throws std::length_error If the output exceeds string capacity.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
std::string Replace(
    std::string_view text,
    std::string_view needle,
    std::string_view replacement,
    std::size_t      maxReplacements) {
    if (maxReplacements == 0 || needle == replacement) {
        return std::string(text);
    }

    // Every matched needle occupies distinct bytes, so the removed length fits in the input.
    const auto matches  = CountReplacements(text, needle, maxReplacements);
    const auto inserted = CheckedMultiply(matches, replacement.size());
    if (!inserted) {
        throw std::length_error("String output is too large");
    }
    std::string output;
    output.reserve(AddLength(text.size() - matches * needle.size(), *inserted));
    if (needle.empty()) {
        // Empty needles match boundaries. Copy one source byte between adjacent insertions.
        for (std::size_t index = 0; index < matches; ++index) {
            output.append(replacement);
            if (!text.empty()) {
                output.push_back(text.front());
                text.remove_prefix(1);
            }
        }
    } else {
        // The sizing pass counted these same nonoverlapping matches.
        for (std::size_t index = 0; index < matches; ++index) {
            const auto offset = text.find(needle);
            output.append(text.substr(0, offset));
            output.append(replacement);
            text.remove_prefix(offset + needle.size());
        }
    }
    output.append(text);
    return output;
}

/**
 * @brief Insert the required number of fill bytes around the input.
 * @param text Borrowed source bytes.
 * @param width Desired minimum byte width.
 * @param alignment Placement of source bytes.
 * @param fill Repeated padding byte.
 * @return Owned padded string.
 * @throws std::length_error If the output exceeds string capacity.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
std::string Pad(std::string_view text, std::size_t width, StringAlignment alignment, char fill) {
    if (width <= text.size()) {
        return std::string(text);
    }
    const auto  padding = width - text.size();
    std::size_t left    = 0;
    if (alignment == StringAlignment::RIGHT) {
        left = padding;
    } else if (alignment == StringAlignment::CENTER) {
        // Match the centered odd-width placement of Python byte strings.
        left = padding / 2 + (padding & width & 1);
    }
    std::string output;
    output.reserve(width);
    output.append(left, fill);
    output.append(text);
    output.append(padding - left, fill);
    return output;
}

/**
 * @brief Add only enough zero bytes to reach the requested width.
 * @param text Borrowed source bytes, which may begin with a sign.
 * @param width Desired minimum byte width.
 * @return Owned padded string with a leading sign in its original position.
 * @throws std::length_error If the output exceeds string capacity.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
std::string ZeroFill(std::string_view text, std::size_t width) {
    if (width <= text.size()) {
        return std::string(text);
    }
    const auto  padding = width - text.size();
    std::string output;
    output.reserve(width);
    if (text.starts_with('+') || text.starts_with('-')) {
        output.push_back(text.front());
        text.remove_prefix(1);
    }
    output.append(padding, '0');
    output.append(text);
    return output;
}

/**
 * @brief Compute the expanded width and write tabs as runs of spaces.
 * @param text Borrowed source bytes.
 * @param tabSize Tab interval in bytes.
 * @return Owned expanded string.
 * @throws std::length_error If the output exceeds string capacity.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
std::string ExpandTabs(std::string_view text, std::size_t tabSize) {
    const auto firstTab = text.find('\t');
    if (firstTab == text.npos) {
        return std::string(text);
    }
    if (firstTab == text.rfind('\t')) {
        return ExpandSingleTab(text.substr(0, firstTab), text.substr(firstTab + 1), tabSize);
    }
    std::size_t length = 0;
    VisitExpanded(
        text, tabSize, [&](char, std::size_t width) { length = AddLength(length, width); });
    std::string output;
    output.reserve(length);
    VisitExpanded(text, tabSize, [&](char byte, std::size_t width) {
        output.append(width, byte == '\t' ? ' ' : byte);
    });
    return output;
}

/**
 * @brief Initialize the byte alphabet and apply mappings in input order.
 * @param from Source bytes.
 * @param to Replacement bytes.
 * @return Reusable table of byte-to-byte mappings.
 * @throws std::invalid_argument If the input counts differ.
 */
ByteTranslationTable MakeTranslationTable(std::string_view from, std::string_view to) {
    if (from.size() != to.size()) {
        throw std::invalid_argument("Translation strings must have equal lengths");
    }
    ByteTranslationTable table;
    // Unspecified bytes map to themselves.
    for (std::size_t index = 0; index < table.size(); ++index) {
        table[index] = static_cast<std::uint8_t>(index);
    }
    for (std::size_t index = 0; index < from.size(); ++index) {
        table[static_cast<std::uint8_t>(from[index])] = static_cast<std::uint8_t>(to[index]);
    }
    return table;
}

/**
 * @brief Copy translated bytes directly to the output while dropping requested inputs.
 * @param text Borrowed source bytes.
 * @param table Borrowed replacement mapping.
 * @param remove Bytes to omit before replacement.
 * @return Owned translated string.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
std::string
Translate(std::string_view text, const ByteTranslationTable& table, std::string_view remove) {
    // A fixed lookup table makes membership independent of the number of removal bytes.
    std::array<bool, 256> omitted{};
    for (const unsigned char byte : remove) {
        omitted[byte] = true;
    }
    std::string output;
    output.reserve(text.size());
    for (const unsigned char byte : text) {
        if (!omitted[byte]) {
            output.push_back(static_cast<char>(table[byte]));
        }
    }
    return output;
}

}  // namespace XOS::Common
