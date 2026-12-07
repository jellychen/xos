/**
 * @file buffered-stream.h
 * @brief Shares buffering and cursor synchronization among one-descriptor streams.
 */

#ifndef NXR_IO_BUFFERED_STREAM_H
#define NXR_IO_BUFFERED_STREAM_H

#include "buffered-io-base.h"

namespace XOS::IO {

/**
 * @brief Owns a binary stream and buffers reads, writes, or both.
 */
class BufferedStream : public BufferedIOBase {
public:

    /**
     * @brief Flush and close the underlying stream on destruction.
     */
    ~BufferedStream() override;

    /**
     * @brief Query configured read capability.
     * @return True for an open reader.
     */
    [[nodiscard]] bool IsReadable() const noexcept override;

    /**
     * @brief Query configured write capability.
     * @return True for an open writer.
     */
    [[nodiscard]] bool IsWritable() const noexcept override;

    /**
     * @brief Query the underlying cursor capability.
     * @return True when the open stream can seek.
     */
    [[nodiscard]] bool IsSeekable() const noexcept override;

    /**
     * @brief Query the underlying terminal status.
     * @return Terminal status or a stream error.
     */
    [[nodiscard]] Result<bool> IsTTY() const override;

    /**
     * @brief Borrow the underlying descriptor.
     * @return Descriptor or a stream error.
     */
    [[nodiscard]] Result<int> GetDescriptor() const override;

    /**
     * @brief Borrow the underlying binary stream.
     * @return Stream valid until detach or destruction, or null.
     */
    [[nodiscard]] BinaryIOBase* GetRaw() noexcept override;

    /**
     * @brief Release the underlying stream at its physical cursor.
     * @return Owned stream, or an error with ownership retained.
     */
    [[nodiscard]] Result<std::unique_ptr<BinaryIOBase>> Detach() override;

    /**
     * @brief Examine buffered bytes without advancing the logical cursor.
     * @return Available bytes or an error. Would-block yields an empty buffer.
     */
    [[nodiscard]] Result<Bytes> Peek() override;

    /**
     * @brief Read until the output fills, EOF, or an error.
     * @param output Borrowed writable storage.
     * @return Count and terminal status.
     */
    [[nodiscard]] Transfer ReadInto(std::span<std::byte> output) override;

    /**
     * @brief Read buffered bytes or make at most one underlying read.
     * @param output Borrowed writable storage.
     * @return Count and terminal status.
     */
    [[nodiscard]] Transfer Read1Into(std::span<std::byte> output) override;

    /**
     * @brief Read through LF using the current read buffer.
     * @param size Maximum bytes, including any line ending.
     * @return Line or an error.
     */
    [[nodiscard]] Result<Bytes> ReadLine(std::size_t size = kReadAll) override;

    /**
     * @brief Buffer bytes and flush when capacity is exceeded.
     * @param input Borrowed source.
     * @return Accepted bytes and error, including partial acceptance on would-block.
     */
    [[nodiscard]] Transfer Write(std::span<const std::byte> input) override;

    /**
     * @brief Drain pending writes and flush the next layer.
     * @return Empty status or an error. Unwritten bytes remain queued on failure.
     */
    [[nodiscard]] std::error_code Flush() override;

    /**
     * @brief Drain pending output and close the underlying stream.
     * @return The first flush or close error, or an empty status.
     */
    [[nodiscard]] std::error_code Close() override;

    /**
     * @brief Seek relative to the logical cursor and discard stale read-ahead after success.
     * @param offset Signed byte distance.
     * @param origin Seek origin.
     * @return New cursor or an error.
     */
    [[nodiscard]] Result<std::int64_t> Seek(
        std::int64_t offset,
        SeekOrigin   origin = SeekOrigin::BEGIN) override;

    /**
     * @brief Query the cursor including unread and pending bytes.
     * @return Logical byte offset or an error.
     */
    [[nodiscard]] Result<std::int64_t> Tell() override;

    /**
     * @brief Flush, rewind unread bytes, and resize the backing stream.
     * @param size New byte length or current logical cursor.
     * @return Resulting length or an error.
     */
    [[nodiscard]] Result<std::int64_t> Truncate(std::optional<std::int64_t> size = {}) override;

protected:

    /**
     * @brief Create a buffer over a compatible stream.
     * @param raw Owned underlying stream.
     * @param capacity Positive read or write buffer capacity in bytes.
     * @param readable Whether to buffer raw reads.
     * @param writable Whether to buffer raw writes.
     * @throws std::invalid_argument If the stream capabilities or capacity are invalid.
     */
    BufferedStream(
        std::unique_ptr<BinaryIOBase> raw,
        std::size_t                   capacity,
        bool                          readable,
        bool                          writable);

private:

    /**
     * @brief Drain the output cache without flushing the next layer.
     * @return Empty status or a terminal write error.
     */
    [[nodiscard]] std::error_code Drain();

    /**
     * @brief Synchronize the binary cursor with consumed read-ahead.
     * @return Empty status or a seek error. Buffered reads survive a failed rewind.
     */
    [[nodiscard]] std::error_code RewindRead();

    /**
     * @brief Clear the read window and its deferred error after repositioning.
     */
    void ClearRead() noexcept;

    /**
     * @brief Populate an empty read window from at most one underlying call.
     */
    void FillRead();

    /**
     * @brief Transfer bytes already available in the read window.
     * @param output Borrowed destination.
     * @return Count copied and any terminal error at the end of the window.
     */
    [[nodiscard]] Transfer ConsumeRead(std::span<std::byte> output);

    /**
     * @brief Owns the wrapped binary stream until detach.
     */
    std::unique_ptr<BinaryIOBase> raw_;

    /**
     * @brief Fixed read window and bounded pending output.
     */
    Bytes read_buffer_;
    Bytes write_buffer_;

    /**
     * @brief Configured read or write capacity in bytes.
     */
    std::size_t capacity_;

    /**
     * @brief First unread byte and one-past-last available byte of the current read window.
     */
    std::size_t read_start_ = 0;
    std::size_t read_end_   = 0;

    /**
     * @brief Error to report after all bytes returned with it have been consumed.
     */
    std::error_code read_error_;

    /**
     * @brief Whether this wrapper exposes each direction.
     */
    bool readable_;
    bool writable_;
};

}  // namespace XOS::IO

#endif  // NXR_IO_BUFFERED_STREAM_H
