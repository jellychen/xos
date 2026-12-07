/**
 * @file text-io-wrapper.h
 * @brief Declares a buffered native text stream over binary I/O.
 */

#ifndef NXR_IO_TEXT_IO_WRAPPER_H
#define NXR_IO_TEXT_IO_WRAPPER_H

#include "binary-io-base.h"
#include "decoded-point.h"
#include "text-io-base.h"

#include <array>
#include <memory>

namespace XOS::IO {

/**
 * @brief An owning adapter for incremental Unicode conversion, newline handling, and text cookies.
 */
class TextIOWrapper final : public TextIOBase {
public:

    /**
     * @brief Own a live binary stream and select its text conversion policy.
     * @param buffer Owned binary stream.
     * @param options Encoding, newline, and buffering configuration.
     * @throws std::invalid_argument If the stream is missing or closed.
     */
    explicit TextIOWrapper(std::unique_ptr<BinaryIOBase> buffer, TextOptions options = {});

    /**
     * @brief Flush and close the binary stream on destruction.
     */
    ~TextIOWrapper() override;

    /**
     * @brief Query read capability.
     * @return True if the wrapped stream is readable.
     */
    [[nodiscard]] bool IsReadable() const noexcept override;

    /**
     * @brief Query write capability.
     * @return True if the wrapped stream is writable.
     */
    [[nodiscard]] bool IsWritable() const noexcept override;

    /**
     * @brief Query seek capability.
     * @return True if the wrapped stream can seek.
     */
    [[nodiscard]] bool IsSeekable() const noexcept override;

    /**
     * @brief Query the wrapped terminal status.
     * @return Terminal status or a stream error.
     */
    [[nodiscard]] Result<bool> IsTTY() const override;

    /**
     * @brief Borrow the wrapped descriptor.
     * @return Descriptor or a stream error.
     */
    [[nodiscard]] Result<int> GetDescriptor() const override;

    /**
     * @brief Borrow the underlying binary stream.
     * @return Stream valid until detach or destruction. Avoid changing its cursor independently.
     */
    [[nodiscard]] BinaryIOBase* GetBuffer() noexcept;

    /**
     * @brief Flush and transfer the underlying stream at its current physical position.
     * @return Owned binary stream, or a failure with ownership retained.
     */
    [[nodiscard]] Result<std::unique_ptr<BinaryIOBase>> Detach();

    /**
     * @brief Query the active text policies.
     * @return Encoding, newline, and buffering configuration.
     */
    [[nodiscard]] TextOptions GetOptions() const noexcept;

    /**
     * @brief Reconfigure buffering and conversion policies after flushing output.
     * @param options Replacement settings. Encoding and newline cannot change after a read
     *                unless the stream is rewound.
     * @return Empty status or a flush or configuration error.
     */
    [[nodiscard]] std::error_code Reconfigure(TextOptions options);

    /**
     * @brief Read decoded characters.
     * @param size Maximum code points.
     * @return Owned text or a stream error.
     */
    [[nodiscard]] Result<std::u32string> Read(std::size_t size = kReadAll) override;

    /**
     * @brief Read decoded characters through a line terminator.
     * @param size Maximum code points.
     * @return Owned line or a stream error.
     */
    [[nodiscard]] Result<std::u32string> ReadLine(std::size_t size = kReadAll) override;

    /**
     * @brief Encode Unicode and write or buffer it.
     * @param text Borrowed source code points.
     * @return Source code points accepted and terminal status.
     */
    [[nodiscard]] Transfer Write(std::u32string_view text) override;

    /**
     * @brief Query newline spellings observed in universal mode.
     * @return Observed spellings since the most recent seek or reconfiguration.
     */
    [[nodiscard]] NewlineKind GetNewlines() const noexcept override;

    /**
     * @brief Flush queued encoded bytes and the underlying binary layer.
     * @return Empty status or a terminal error.
     */
    [[nodiscard]] std::error_code Flush() override;

    /**
     * @brief Flush and close the binary stream.
     * @return Empty status or the first encountered error.
     */
    [[nodiscard]] std::error_code Close() override;

    /**
     * @brief Restore a text cursor or seek to the beginning or end.
     * @param offset Cookie from Tell for BEGIN or zero for any supported origin.
     * @param origin Text seek origin.
     * @return Opaque cursor or an error.
     */
    [[nodiscard]] Result<std::int64_t> Seek(
        std::int64_t offset,
        SeekOrigin   origin = SeekOrigin::BEGIN) override;

    /**
     * @brief Capture an opaque text cursor after flushing writes.
     * @return Cookie suitable for Seek or an error.
     */
    [[nodiscard]] Result<std::int64_t> Tell() override;

    /**
     * @brief Resize the underlying byte stream after synchronizing the logical cursor.
     * @param size New length in bytes, or the current raw byte position.
     * @return Resulting byte length or an error.
     */
    [[nodiscard]] Result<std::int64_t> Truncate(std::optional<std::int64_t> size = {}) override;

private:

    /**
     * @brief Decode text until the requested limit or line boundary.
     * @param size Maximum output characters.
     * @param line Whether to stop at a newline.
     * @return Owned text or an error.
     */
    [[nodiscard]] Result<std::u32string> ReadText(std::size_t size, bool line);

    /**
     * @brief Inspect a code point without consuming source bytes.
     * @param skip Bytes to skip after the current read cursor, at most one code unit sequence.
     * @return Decoded scalar, EOF, or error.
     */
    [[nodiscard]] Result<Detail::DecodedPoint> DecodeAt(std::size_t skip);

    /**
     * @brief Inspect and consume the configured leading byte-order mark.
     * @return Empty status or a read or encoding error.
     */
    [[nodiscard]] std::error_code ResolveSignature();

    /**
     * @brief Fill the read staging buffer without discarding unread bytes.
     * @return Empty status or a deferred read error.
     */
    [[nodiscard]] std::error_code FillRead();

    /**
     * @brief Set signature and byte-order state for a newly configured codec.
     * @param atStart Whether the binary cursor is at the beginning.
     */
    void ConfigureEncoding(bool atStart) noexcept;

    /**
     * @brief Append the signature before the first accepted character write.
     */
    void StageSignature();

    /**
     * @brief Drain encoded output to the wrapped binary stream.
     * @return Empty status or a terminal write error.
     */
    [[nodiscard]] std::error_code Drain();

    /**
     * @brief Reposition the binary stream to the first unread byte before changing it.
     * @return Empty status or an error.
     */
    [[nodiscard]] std::error_code RewindRead();

    /**
     * @brief Clear cached decode state after a successful reposition.
     */
    void ResetRead() noexcept;

    /**
     * @brief Owns the binary layer until detach.
     */
    std::unique_ptr<BinaryIOBase> buffer_;

    /**
     * @brief Current conversion and buffering settings.
     */
    TextOptions options_;

    /**
     * @brief Active stateless codecs after selecting the read and write byte order.
     */
    Encoding read_encoding_  = Encoding::UTF8;
    Encoding write_encoding_ = Encoding::UTF8;

    /**
     * @brief Byte staging for decoder lookahead and encoded output.
     */
    std::array<std::byte, 8192> read_buffer_{};
    Bytes                       write_buffer_;

    /**
     * @brief Current unread range in the byte staging buffer.
     */
    std::size_t read_start_ = 0;
    std::size_t read_end_   = 0;

    /**
     * @brief A wrapped read can return bytes followed by a terminal status.
     */
    std::error_code read_error_;

    /**
     * @brief Line spellings seen in universal mode.
     */
    NewlineKind newlines_ = NewlineKind::NONE;

    /**
     * @brief Whether text has already been read under the active conversion settings.
     */
    bool read_started_ = false;

    /**
     * @brief Whether the codec still needs to process its leading signature.
     */
    bool read_signature_  = false;
    bool write_signature_ = false;

    /**
     * @brief Whether the next character finishes a preserved two-character line ending.
     */
    bool crlf_tail_ = false;

    /**
     * @brief Whether the current read has reached the underlying EOF.
     */
    bool at_end_ = false;
};

}  // namespace XOS::IO

#endif  // NXR_IO_TEXT_IO_WRAPPER_H
