/**
 * @file lexical-cxxwrap.h
 * @brief Provides a small owning-error facade while hiding scanner and automaton headers.
 */

#ifndef GLSL_LEXICAL_CXXWRAP_H
#define GLSL_LEXICAL_CXXWRAP_H

#include <cstddef>
#include <cstdint>
#include <string_view>
#include "lex-options.h"
#include "lex-token-view.h"

namespace GLSL {

/**
 * @brief Borrows source and collects compact error records without allocating on valid input.
 *
 * Scanner state is stored inline behind an opaque byte buffer. Only public value headers are
 * exposed. The first four errors use inline storage; larger owned error arrays grow geometrically
 * and are reused across Reset. Caller-provided error storage disables growth entirely. Input
 * text must remain alive and immutable. Error views expire on Reset, storage changes, growth,
 * move or destruction; token offsets continue to refer to their original source.
 */
class LexicalAnalyzer final {
public:

    /**
     * @brief Constructs an empty, allocation-free desktop GLSL 460 scanner.
     * @param options Initial core-language and trivia policy.
     */
    explicit LexicalAnalyzer(LexOptions options = {}) noexcept;

    /**
     * @brief Destroys the inline scanner and releases only owned overflow error storage.
     */
    ~LexicalAnalyzer();

    /**
     * @brief Prevents copying pointers into an object's inline or externally supplied storage.
     * @param other Noncopyable facade.
     */
    LexicalAnalyzer(const LexicalAnalyzer& other) = delete;

    /**
     * @brief Prevents ambiguous copying of error-buffer ownership.
     * @param other Noncopyable facade.
     * @return No result; this operation is deleted.
     */
    LexicalAnalyzer& operator=(const LexicalAnalyzer& other) = delete;

    /**
     * @brief Transfers scanner position and error storage without allocating.
     * @param other Instance reset to an empty, reusable desktop scanner.
     */
    LexicalAnalyzer(LexicalAnalyzer&& other) noexcept;

    /**
     * @brief Releases current owned storage and transfers another instance's complete state.
     * @param other Instance reset to defaults; self-move preserves this object.
     * @return This instance after transfer.
     */
    LexicalAnalyzer& operator=(LexicalAnalyzer&& other) noexcept;

    /**
     * @brief Configures the next Reset or Process, preserving an in-progress cursor.
     * @param options Desired lexical settings; validation occurs when the next input is reset.
     * @return This instance for chaining.
     */
    LexicalAnalyzer& Configure(LexOptions options) noexcept;

    /**
     * @brief Exposes the initial configuration for the next Reset or Process.
     * @return Value copy of the pending scanner settings.
     */
    LexOptions GetOptions() const noexcept {
        return options_;
    }

    /**
     * @brief Selects ESSL 320 or desktop 460 for subsequent inputs.
     * @param enabled Whether to select ESSL.
     * @return This instance; SetVersion can then choose a different supported version.
     */
    LexicalAnalyzer& SetGles(bool enabled = true) noexcept;

    /**
     * @brief Selects an explicit version for subsequent inputs.
     * @param version Supported version, or zero for the selected family's legacy default.
     * @return This instance for chaining.
     */
    LexicalAnalyzer& SetVersion(std::uint16_t version) noexcept;

    /**
     * @brief Controls trivia emission for subsequent inputs.
     * @param enabled Whether comments, whitespace and standalone continuations are returned.
     * @return This instance for chaining.
     */
    LexicalAnalyzer& SetEmitTrivia(bool enabled = true) noexcept;

    /**
     * @brief Reuses state and retained error capacity for a new borrowed input.
     * @param source Source bytes retained by view, never copied.
     */
    void Reset(std::string_view source) noexcept;

    /**
     * @brief Returns one token and records malformed or reserved tokens automatically.
     * @return Next token, including a stable final END_OF_INPUT marker.
     */
    LexToken Next() noexcept;

    /**
     * @brief Writes tokens directly into caller-owned memory and records errors in the same pass.
     * @param tokens Writable records, or null for a no-op.
     * @param capacity Number of writable records.
     * @return Written count, including EOF when it fits; no token array is allocated internally.
     */
    std::size_t Read(LexToken* tokens, std::size_t capacity) noexcept;

    /**
     * @brief Validates a whole source and collects errors without retaining a token array.
     * @param source Borrowed immutable bytes; Reset plus Next/Read provides streaming tokens.
     * @return True when scanning reached EOF with no lexical or error-storage failures.
     */
    bool Process(std::string_view source) noexcept;

    /**
     * @brief Borrows a raw token spelling with original continuation bytes intact.
     * @param token Record relative to the current input.
     * @return Checked raw view, or empty for invalid bounds.
     */
    std::string_view GetText(const LexToken& token) const noexcept;

    /**
     * @brief Copies a logical spelling into caller-provided memory without a temporary string.
     * @param token Source-relative token record.
     * @param destination Writable bytes, or null for a size-only query.
     * @param capacity Writable length; no NUL terminator is appended.
     * @return Required logical byte count, even if capacity is insufficient.
     */
    std::size_t CopySpelling(const LexToken& token, char* destination, std::size_t capacity)
        const noexcept;

    /**
     * @brief Returns all successfully stored error records in recognition order.
     * @return Borrowed view; every record uses the same five fields as a normal token.
     */
    LexTokenView GetErrors() const noexcept;

    /**
     * @brief Counts every lexical error, including those that did not fit in error storage.
     * @return Total error count for the current scan.
     */
    std::uint32_t GetErrorCount() const noexcept;

    /**
     * @brief Reports errors omitted because a caller buffer filled or allocation failed.
     * @return Total errors minus stored records; zero means no diagnostics were dropped.
     */
    std::size_t GetUnstoredErrorCount() const noexcept;

    /**
     * @brief Returns a static message for a stored error without formatting or allocating text.
     * @param index Stored-error index.
     * @return Static diagnostic description, or an empty view for an invalid index.
     */
    std::string_view GetErrorMessage(std::size_t index) const noexcept;

    /**
     * @brief Tests whether owned error-buffer growth failed during the current scan.
     * @return Whether an allocation failure caused records to be omitted.
     */
    bool HasStorageFailure() const noexcept;

    /**
     * @brief Selects caller-owned error memory for subsequent scans without heap growth.
     * @param storage Writable records kept alive until another buffer is selected or destruction.
     * @param capacity Error-record capacity; null or zero explicitly disables record storage.
     * @return This instance; call Reset before scanning the next source.
     */
    LexicalAnalyzer& SetErrorBuffer(LexToken* storage, std::size_t capacity) noexcept;

    /**
     * @brief Returns to inline/geometrically grown owned error storage for subsequent scans.
     * @return This instance with its stored error view cleared; call Reset before scanning.
     */
    LexicalAnalyzer& UseOwnedErrorBuffer() noexcept;

private:

    /**
     * @brief Records one invalid token, using retained capacity before requesting more storage.
     * @param token Error or reserved-word record from the hidden scanner.
     */
    void RecordError(const LexToken& token) noexcept;

    /**
     * @brief Inline scanner representation; compile-time checks in the implementation enforce fit.
     */
    alignas(std::max_align_t) std::byte state_[96];

    /**
     * @brief Configuration applied to the next input.
     */
    LexOptions options_;

    /**
     * @brief First four error records require no allocation.
     */
    LexToken inline_errors_[4];

    /**
     * @brief Active inline, owned-overflow or caller-provided record buffer.
     */
    LexToken* errors_ = inline_errors_;

    /**
     * @brief Successfully stored records in recognition order.
     */
    std::size_t error_size_ = 0;

    /**
     * @brief Writable records in errors_.
     */
    std::size_t error_capacity_ = 4;

    /**
     * @brief Whether errors_ refers to an array owned by this instance.
     */
    bool owns_errors_ = false;

    /**
     * @brief Whether automatic error-buffer growth is disabled by the caller.
     */
    bool external_errors_ = false;

    /**
     * @brief Prevents repeated failed allocation attempts after one growth failure.
     */
    bool storage_failed_ = false;
};

}

#endif
