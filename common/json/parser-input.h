/**
 * @file parser-input.h
 * @brief Tracks a borrowed JSON input position while the SAX parser consumes bytes.
 */

#ifndef COMMON_JSON_PARSER_INPUT_H
#define COMMON_JSON_PARSER_INPUT_H

#include <cstddef>
#include <iterator>
#include <string_view>

namespace XOS::Common::Detail {

/**
 * @brief Single-pass input iterator sharing a byte offset with the SAX adapter.
 */
struct JsonInputIterator {
    using iterator_category = std::input_iterator_tag;
    using value_type        = char;
    using difference_type   = std::ptrdiff_t;
    using pointer           = void;
    using reference         = char;

    /**
     * @brief Position in the borrowed document and count of consumed bytes.
     */
    std::string_view::const_iterator cursor_;

    /**
     * @brief Borrowed byte counter updated as the parser reads input.
     */
    std::size_t* offset_;

    /**
     * @brief Read one input byte, substituting an invalid control byte for raw NUL.
     * @return Byte for the lexer. The substitution prevents NUL from acting as end of input.
     */
    char operator*() const noexcept {
        const auto byte = *cursor_;
        return byte == '\0' ? '\x01' : byte;
    }

    /**
     * @brief Advance the borrowed cursor and publish its new offset.
     * @return Updated iterator.
     */
    JsonInputIterator& operator++() noexcept {
        ++cursor_;
        ++*offset_;
        return *this;
    }

    /**
     * @brief Advance the iterator and return its previous value.
     * @return Previous cursor position.
     */
    JsonInputIterator operator++(int) noexcept {
        const auto previous = *this;
        ++*this;
        return previous;
    }

    /**
     * @brief Determine whether two cursors have the same position in the same parse.
     * @param other Cursor to compare.
     * @return True when both positions and offset destinations match.
     */
    bool operator==(const JsonInputIterator& other) const noexcept = default;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_JSON_PARSER_INPUT_H
