/**
 * @file string-io.h
 * @brief Declares an in-memory native Unicode stream.
 */

#ifndef NXR_IO_STRING_IO_H
#define NXR_IO_STRING_IO_H

#include "text-io-base.h"

namespace XOS::IO {

/**
 * @brief Seekable Unicode memory with an independent character cursor.
 */
class StringIO final : public TextIOBase {
public:

    /**
     * @brief Initialize the text buffer and place its cursor at the beginning.
     * @param initial Borrowed initial text.
     * @param newline Line recognition and translation policy.
     */
    explicit StringIO(std::u32string_view initial = {}, Newline newline = Newline::LF);

    /**
     * @brief Check whether the stream is open for reading.
     * @return True until close.
     */
    [[nodiscard]] bool IsReadable() const noexcept override;

    /**
     * @brief Check whether the stream is open for writing.
     * @return True until close.
     */
    [[nodiscard]] bool IsWritable() const noexcept override;

    /**
     * @brief Check whether the stream can seek.
     * @return True until close.
     */
    [[nodiscard]] bool IsSeekable() const noexcept override;

    /**
     * @brief Read available characters.
     * @param size Maximum code points.
     * @return Owned text or a closed-stream error.
     */
    [[nodiscard]] Result<std::u32string> Read(std::size_t size = kReadAll) override;

    /**
     * @brief Read one line with the configured newline rules.
     * @param size Maximum code points.
     * @return Owned line or a closed-stream error.
     */
    [[nodiscard]] Result<std::u32string> ReadLine(std::size_t size = kReadAll) override;

    /**
     * @brief Overwrite or extend the owned character buffer.
     * @param text Borrowed source.
     * @return Source characters consumed and terminal status.
     */
    [[nodiscard]] Transfer Write(std::u32string_view text) override;

    /**
     * @brief Reposition by character index, with zero offsets for relative and end seeks.
     * @param offset Character index or zero for relative and end seeks.
     * @param origin Base for the movement.
     * @return New position or an error.
     */
    [[nodiscard]] Result<std::int64_t> Seek(
        std::int64_t offset,
        SeekOrigin   origin = SeekOrigin::BEGIN) override;

    /**
     * @brief Shorten stored text without moving the cursor.
     * @param size Requested length or the cursor.
     * @return Requested character length or an error.
     */
    [[nodiscard]] Result<std::int64_t> Truncate(std::optional<std::int64_t> size = {}) override;

    /**
     * @brief Copy all stored text.
     * @return Text or a closed-stream error.
     */
    [[nodiscard]] Result<std::u32string> GetValue() const;

    /**
     * @brief Query newline spellings observed when storing text.
     * @return Bit set of observed newline spellings.
     */
    [[nodiscard]] NewlineKind GetNewlines() const noexcept override;

    /**
     * @brief Discard stored text and disarm the stream.
     * @return Empty status.
     */
    [[nodiscard]] std::error_code Close() override;

private:

    /**
     * @brief Stored code points after applying output newline conversion.
     */
    std::u32string text_;

    /**
     * @brief Cursor in code points, possibly beyond the current string length.
     */
    std::int64_t position_ = 0;

    /**
     * @brief Newline policy and observed original spellings.
     */
    Newline     newline_;
    NewlineKind newlines_ = NewlineKind::NONE;
};

}  // namespace XOS::IO

#endif  // NXR_IO_STRING_IO_H
