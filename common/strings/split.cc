/**
 * @file split.cc
 * @brief Implements byte-preserving split and partition operations.
 */

#include "split.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::Common {
namespace {

/**
 * @brief Verify that an exact separator advances by at least one byte.
 * @param separator Delimiter supplied by the caller.
 * @throws std::invalid_argument If the delimiter is empty.
 */
void ValidateSeparator(std::string_view separator) {
    if (separator.empty()) {
        throw std::invalid_argument("String separator must not be empty");
    }
}

/**
 * @brief Return views around an already located delimiter.
 * @param text Borrowed input containing the delimiter.
 * @param offset Byte offset of the match.
 * @param width Number of bytes in the matching separator.
 * @return Borrowed prefix, delimiter and suffix.
 */
std::array<std::string_view, 3>
PartitionAt(std::string_view text, std::size_t offset, std::size_t width) noexcept {
    return {text.substr(0, offset), text.substr(offset, width), text.substr(offset + width)};
}

}  // namespace

/**
 * @brief Split off fields from the left until the requested limit or the end of the input.
 * @param text Borrowed input that owns the returned bytes.
 * @param separator Exact delimiter or no value for whitespace splitting.
 * @param maxSplits Maximum split count.
 * @return Borrowed fields.
 * @throws std::invalid_argument If an exact delimiter is empty.
 * @throws std::bad_alloc If field view storage cannot grow.
 */
std::vector<std::string_view>
Split(std::string_view text, std::optional<std::string_view> separator, std::size_t maxSplits) {
    std::vector<std::string_view> fields;
    if (separator) {
        ValidateSeparator(*separator);
        // Preserve empty fields between adjacent exact separators, including at either end.
        while (fields.size() < maxSplits) {
            const auto offset = text.find(*separator);
            if (offset == std::string_view::npos) {
                break;
            }
            fields.push_back(text.substr(0, offset));
            text.remove_prefix(offset + separator->size());
        }
        fields.push_back(text);
    } else {
        // Trim the leading delimiter run on each iteration and retain any unsplit remainder.
        text = StripLeft(text);
        while (!text.empty() && fields.size() < maxSplits) {
            const auto offset = text.find_first_of(kAsciiWhitespace);
            fields.push_back(text.substr(0, offset));
            if (offset == std::string_view::npos) {
                return fields;
            }
            text = StripLeft(text.substr(offset + 1));
        }
        if (!text.empty()) {
            fields.push_back(text);
        }
    }
    return fields;
}

/**
 * @brief Split off fields from the right and restore their original order.
 * @param text Borrowed input that owns the returned bytes.
 * @param separator Exact delimiter or no value for whitespace splitting.
 * @param maxSplits Maximum split count.
 * @return Borrowed fields.
 * @throws std::invalid_argument If an exact delimiter is empty.
 * @throws std::bad_alloc If field view storage cannot grow.
 */
std::vector<std::string_view> ReverseSplit(
    std::string_view                text,
    std::optional<std::string_view> separator,
    std::size_t                     maxSplits) {
    std::vector<std::string_view> fields;
    if (separator) {
        ValidateSeparator(*separator);
        // Shrink to the prefix after taking a suffix, including for overlapping separators.
        while (fields.size() < maxSplits) {
            const auto offset = text.rfind(*separator);
            if (offset == std::string_view::npos) {
                break;
            }
            fields.push_back(text.substr(offset + separator->size()));
            text = text.substr(0, offset);
        }
        fields.push_back(text);
    } else {
        // Trim repeated delimiters on the right before taking the next field.
        text = StripRight(text);
        while (!text.empty() && fields.size() < maxSplits) {
            const auto offset = text.find_last_of(kAsciiWhitespace);
            if (offset == std::string_view::npos) {
                fields.push_back(text);
                text = {};
                break;
            }
            fields.push_back(text.substr(offset + 1));
            text = StripRight(text.substr(0, offset));
        }
        if (!text.empty()) {
            fields.push_back(text);
        }
    }
    std::reverse(fields.begin(), fields.end());
    return fields;
}

/**
 * @brief Return the three views around the first full delimiter match.
 * @param text Borrowed input bytes.
 * @param separator Nonempty delimiter.
 * @return Prefix, separator and suffix, with text in the prefix when unmatched.
 * @throws std::invalid_argument If the delimiter is empty.
 */
std::array<std::string_view, 3> Partition(std::string_view text, std::string_view separator) {
    ValidateSeparator(separator);
    const auto offset = text.find(separator);
    if (offset == std::string_view::npos) {
        return {text, {}, {}};
    }
    return PartitionAt(text, offset, separator.size());
}

/**
 * @brief Return the three views around the last full delimiter match.
 * @param text Borrowed input bytes.
 * @param separator Nonempty delimiter.
 * @return Prefix, separator and suffix, with text in the suffix when unmatched.
 * @throws std::invalid_argument If the delimiter is empty.
 */
std::array<std::string_view, 3> ReversePartition(
    std::string_view text,
    std::string_view separator) {
    ValidateSeparator(separator);
    const auto offset = text.rfind(separator);
    if (offset == std::string_view::npos) {
        return {std::string_view{}, std::string_view{}, text};
    }
    return PartitionAt(text, offset, separator.size());
}

/**
 * @brief Take one line at a time, interpreting CRLF as a single break.
 * @param text Borrowed input bytes.
 * @param keepEnds Include matched newline bytes in output views.
 * @return Borrowed line views.
 * @throws std::bad_alloc If line view storage cannot grow.
 */
std::vector<std::string_view> SplitLines(std::string_view text, bool keepEnds) {
    std::vector<std::string_view> lines;
    // Consume exactly one ending per line, even if several empty lines are present.
    while (!text.empty()) {
        const auto offset = text.find_first_of("\r\n");
        if (offset == std::string_view::npos) {
            lines.push_back(text);
            break;
        }
        const auto width = text.substr(offset).starts_with("\r\n") ? 2 : 1;
        lines.push_back(text.substr(0, keepEnds ? offset + width : offset));
        text.remove_prefix(offset + width);
    }
    return lines;
}

}  // namespace XOS::Common
