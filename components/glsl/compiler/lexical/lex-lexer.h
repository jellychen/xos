/**
 * @file lex-lexer.h
 * @brief Declares a bounded-memory deterministic lexer requiring only the C++17 standard library.
 */

#ifndef GLSL_LEX_LEXER_H
#define GLSL_LEX_LEXER_H

#include <cstddef>
#include <cstdint>
#include <string_view>
#include "lex-options.h"
#include "lex-token.h"

namespace GLSL {

/**
 * @brief Scans borrowed source with deterministic finite automata and no heap allocations.
 *
 * The caller keeps source bytes alive and immutable. Copies hold independent cursor state over
 * the same borrowed source. Tokens store physical byte positions, not remapped #line locations.
 * Retained #version and #extension directives update lexical policy. Macro expansion, include
 * resolution and parser type names belong to other stages.
 */
class Lexer final {
public:

    /**
     * @brief Initializes a cursor over borrowed source; empty input is valid.
     * @param source Readable immutable bytes, retained by view until Reset or destruction.
     * @param options Core language version and trivia/directive handling.
     */
    explicit Lexer(std::string_view source = {}, LexOptions options = {}) noexcept;

    /**
     * @brief Reuses the scanner without allocating or retaining earlier input.
     * @param source New borrowed immutable source.
     * @param options New lexical settings; zero version chooses the language's legacy default.
     */
    void Reset(std::string_view source, LexOptions options = {}) noexcept;

    /**
     * @brief Returns the next token and advances through every nonempty error span.
     * @return Token, configuration/size error once, or a stable zero-length EOF marker.
     */
    LexToken Next() noexcept;

    /**
     * @brief Writes into caller-owned token storage without allocating.
     * @param tokens Writable array, or null for a no-op.
     * @param capacity Maximum number of records to write; zero does not advance the scanner.
     * @return Written count, including EOF when encountered before capacity is exhausted.
     */
    std::size_t Read(LexToken* tokens, std::size_t capacity) noexcept;

    /**
     * @brief Borrows a token's original byte span, preserving any line-continuation bytes.
     * @param token Record whose bounds are checked against the current source.
     * @return Raw source view, or an empty view for invalid bounds.
     */
    std::string_view GetText(const LexToken& token) const noexcept;

    /**
     * @brief Copies a logical spelling, removing original continuations when configured.
     * @param token Token in the current source.
     * @param destination Caller-owned output bytes, or null to query the required length.
     * @param capacity Writable byte capacity; no terminating NUL is appended.
     * @return Required logical byte count, even when capacity is insufficient.
     */
    std::size_t CopySpelling(const LexToken& token, char* destination, std::size_t capacity)
        const noexcept;

    /**
     * @brief Counts lexical errors and reserved-word uses since Reset.
     * @return Observed invalid token count; numeric value-range/type checks belong to the parser.
     */
    std::uint32_t GetErrorCount() const noexcept;

    /**
     * @brief Returns the effective configuration without transferring source ownership.
     * @return Configuration after resolving a zero fallback version.
     */
    LexOptions GetOptions() const noexcept;

    /**
     * @brief Returns the largest supported source byte count for compact coordinates.
     * @return UINT32_MAX minus one, also leaving room for the final physical line number.
     */
    static constexpr std::uint32_t MaxSourceSize() noexcept {
        return UINT32_MAX - 1;
    }

private:

    /**
     * @brief Tests whether the selected version supports original backslash-newline deletion.
     * @return True only when enabled and core-supported by the configured version.
     */
    bool SplicesEnabled() const noexcept;

    /**
     * @brief Computes an original newline pair's physical byte width.
     * @param at Raw byte position.
     * @return Zero, one or two bytes.
     */
    std::uint32_t NewlineWidth(std::uint32_t at) const noexcept;

    /**
     * @brief Reads normalized logical lookahead without mutating physical coordinates.
     * @param ahead Zero-based logical character displacement.
     * @return Unsigned byte, normalized LF, or -1 at EOF.
     */
    int Peek(std::uint32_t ahead = 0) const noexcept;

    /**
     * @brief Removes leading original continuation pairs while retaining physical locations.
     */
    void SkipSplices() noexcept;

    /**
     * @brief Consumes one logical character and updates byte/line coordinates.
     */
    void Advance() noexcept;

    /**
     * @brief Captures the current token start before scanning its original byte span.
     * @param kind Initial kind, replaceable after the accepting state is known.
     * @return Zero-length token at the current cursor.
     */
    LexToken Start(LexTokenKind kind) const noexcept;

    /**
     * @brief Finishes a span and accounts for invalid token kinds.
     * @param token Start record with its accepted kind.
     * @return Record with physical byte length and updated scanner error count.
     */
    LexToken Finish(LexToken token) noexcept;

    /**
     * @brief Runs the identifier DFA and the read-only keyword trie in parallel.
     * @return Identifier, active keyword, reserved word or overlong ESSL identifier.
     */
    LexToken ScanIdentifier() noexcept;

    /**
     * @brief Runs the table-driven numeric DFA without copying or converting a value.
     * @return Integer/float kind, or a malformed/unsupported literal token.
     */
    LexToken ScanNumber() noexcept;

    /**
     * @brief Runs the slash/comment finite-state recognizer.
     * @return Whole line/block comment or an unterminated/invalid comment error.
     */
    LexToken ScanComment() noexcept;

    /**
     * @brief Scans an opaque directive while respecting quoted strings and block comments.
     * @return Directive span or a lexical error; macro/directive semantics are not evaluated.
     */
    LexToken ScanDirective() noexcept;

    /**
     * @brief Consumes an unsupported core-language quote construct for precise recovery.
     * @return Invalid string/character literal span.
     */
    LexToken ScanQuote() noexcept;

    /**
     * @brief Runs the finite operator trie using longest accepted spelling.
     * @param ch Leading logical byte already read by the dispatcher.
     * @return Concrete punctuation/operator or one invalid byte.
     */
    LexToken ScanOperator(int ch) noexcept;

    /**
     * @brief Applies retained version and extension metadata without copying the directive line.
     * @param token Completed directive span in the current source.
     */
    void ApplyDirective(const LexToken& token) noexcept;

    /**
     * @brief Borrowed immutable source bytes.
     */
    std::string_view source_;

    /**
     * @brief Effective language and scanning policy.
     */
    LexOptions options_;

    /**
     * @brief Next raw byte position.
     */
    std::uint32_t offset_ = 0;

    /**
     * @brief One-based physical line.
     */
    std::uint32_t line_ = 1;

    /**
     * @brief Zero-based physical byte offset within the line.
     */
    std::uint32_t line_offset_ = 0;

    /**
     * @brief Count of returned invalid or reserved tokens.
     */
    std::uint32_t error_count_ = 0;

    /**
     * @brief One-shot input validation failure, or EOF when none is pending.
     */
    LexTokenKind pending_error_ = LexTokenKind::END_OF_INPUT;

    /**
     * @brief Single-bit index into the immutable keyword policy for the selected version.
     */
    std::uint16_t version_mask_ = 0;

    /**
     * @brief Whether only eligible whitespace/comments precede an upcoming #.
     */
    bool directive_prefix_ = true;

    /**
     * @brief Whether a rejected input has already produced its one validation token.
     */
    bool finished_ = false;
};
}
#endif
