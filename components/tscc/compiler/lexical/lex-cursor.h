/**
 * @file lex-cursor.h
 * @brief Bounds-checked UTF-8 scanning primitives shared by lexical productions.
 */

#ifndef TSCC_LEXICAL_LEX_CURSOR_H
#define TSCC_LEXICAL_LEX_CURSOR_H

#include "lex-token.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Borrow an immutable UTF-8 source and track the next unread byte.
 */
class Cursor {
public:

    /**
     * @brief Start scanning at the first source byte.
     * @param source Source buffer borrowed for the cursor lifetime.
     */
    explicit Cursor(std::string_view source) noexcept : source_(source) {
    }

    /**
     * @brief Inspect a relative byte without consuming it.
     * @param ahead Byte lookahead distance.
     * @return Unsigned byte or zero outside the source.
     */
    [[nodiscard]] unsigned char Peek(size_t ahead = 0) const noexcept {
        return ahead < source_.size() - offset_ ? source_[offset_ + ahead] : 0;
    }

    /**
     * @brief Match a single ASCII delimiter.
     * @param expected Nonzero delimiter.
     * @return True after consuming the requested byte.
     */
    bool Take(char expected) noexcept {
        if (Peek() != expected) {
            return false;
        }

        ++offset_;
        return true;
    }

    /**
     * @brief Check the physical input boundary independently of embedded NUL bytes.
     * @return True when all bytes have been consumed.
     */
    [[nodiscard]] bool Done() const noexcept {
        return offset_ == source_.size();
    }

    /**
     * @brief Check all four ECMAScript line terminators.
     * @return True before CR, LF, line separator or paragraph separator.
     */
    [[nodiscard]] bool Line() const noexcept {
        return Peek() == '\r' || Peek() == '\n' ||
               (Peek() == 0xe2 && Peek(1) == 0x80 && (Peek(2) == 0xa8 || Peek(2) == 0xa9));
    }

    /**
     * @brief Read one Unicode scalar without advancing.
     * @param width Receives the number of bytes consumed by this scalar.
     * @return Scalar value or U+FFFD for malformed input.
     */
    [[nodiscard]] char32_t Scalar(size_t& width) const noexcept;

    /**
     * @brief Consume horizontal whitespace including Unicode separators and BOM.
     * @return True when the cursor advanced.
     */
    bool Space() noexcept;

    /**
     * @brief Recognize an ordinary or private identifier, including Unicode escapes.
     * @return A keyword or identifier kind, or Unknown without consumption on failure.
     */
    [[nodiscard]] Kind Word() noexcept;

    /**
     * @brief Consume a numeric production starting with a digit or a decimal point.
     * @return NumericLiteral or BigIntLiteral.
     */
    [[nodiscard]] Kind Number() noexcept;

    /**
     * @brief Consume a string through its terminator or the next unescaped newline.
     * @param attribute Allow newlines in JSX attribute values.
     * @return StringLiteral even for an unfinished recovery token.
     */
    [[nodiscard]] Kind String(bool attribute = false) noexcept;

    /**
     * @brief Compare a quoted property name with an ASCII keyword without allocating.
     * @param text Complete source spelling including its quotes.
     * @param keyword Unquoted keyword.
     * @return Whether the decoded name equals the keyword.
     */
    static bool MatchesKeyword(std::string_view text, std::string_view keyword) noexcept;

    /**
     * @brief Read a template segment including its starting delimiter.
     * @return TemplateHead, TemplateMiddle, TemplateTail or NoSubstitutionTemplateLiteral.
     */
    [[nodiscard]] Kind Template() noexcept;

    /**
     * @brief Compare an unquoted identifier with a decoded ASCII spelling.
     * @param text Original escaped spelling.
     * @param keyword Expected identifier.
     * @return True on equality.
     */
    static bool MatchesIdentifier(std::string_view text, std::string_view keyword) noexcept;

    /**
     * @brief Read a regular expression after excluding comment prefixes.
     * @return RegularExpressionLiteral including the flags.
     */
    [[nodiscard]] Kind RegExp() noexcept;

    /**
     * @brief Original input and byte offset of the next unread character.
     */
    std::string_view source_;
    size_t           offset_ = 0;

    /**
     * @brief The current literal reached a recovery boundary without its closing delimiter.
     */
    bool unterminated_ = false;

    /**
     * @brief Detect a seven-character merge conflict delimiter at a line boundary.
     * @return True when the cursor points at a marker.
     */
    [[nodiscard]] bool ConflictStart() const noexcept;

    /**
     * @brief Advance past the marker line or the discarded side of a conflict.
     */
    void Conflict() noexcept;

private:

    /**
     * @brief Try one identifier code point or Unicode escape.
     * @param first Whether to require an identifier-start character.
     * @param scalar Receives the decoded value when accepted.
     * @return True after consuming a valid character, otherwise leave the cursor unchanged.
     */
    bool IdentifierPart(bool first, char32_t& scalar) noexcept;

    /**
     * @brief Consume digits and numeric separators in a known radix.
     * @param base One of 2, 8, 10 or 16.
     */
    void Digits(unsigned base) noexcept;
};

}

#endif
