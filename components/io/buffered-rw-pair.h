/**
 * @file buffered-rw-pair.h
 * @brief Pairs separate buffered input and output streams.
 */

#ifndef NXR_IO_BUFFERED_RW_PAIR_H
#define NXR_IO_BUFFERED_RW_PAIR_H

#include "buffered.h"

namespace XOS::IO {

/**
 * @brief Two independently owned binary endpoints exposed as one sequential stream.
 */
class BufferedRWPair final : public BufferedIOBase {
public:

    /**
     * @brief Create the input and output wrappers.
     * @param reader Owned readable endpoint.
     * @param writer Owned writable endpoint.
     * @param capacity Positive capacity of each buffer, in bytes.
     * @throws std::invalid_argument On incompatible endpoints or capacity.
     */
    BufferedRWPair(
        std::unique_ptr<BinaryIOBase> reader,
        std::unique_ptr<BinaryIOBase> writer,
        std::size_t                   capacity = kDefaultBufferSize)
        : reader_(std::move(reader), capacity), writer_(std::move(writer), capacity) {
    }

    /**
     * @brief Report read access.
     * @return True while the pair can read.
     */
    [[nodiscard]] bool IsReadable() const noexcept override {
        return reader_.IsReadable();
    }

    /**
     * @brief Report write access.
     * @return True while the pair can write.
     */
    [[nodiscard]] bool IsWritable() const noexcept override {
        return writer_.IsWritable();
    }

    /**
     * @brief Test either endpoint for terminal operation.
     * @return True for a terminal endpoint, or an error.
     */
    [[nodiscard]] Result<bool> IsTTY() const override {
        const auto writer = writer_.IsTTY();
        return !writer || writer.GetValue() ? writer : reader_.IsTTY();
    }

    /**
     * @brief Inspect currently available read-ahead.
     * @return Available bytes or a read error.
     */
    [[nodiscard]] Result<Bytes> Peek() override {
        return reader_.Peek();
    }

    /**
     * @brief Read from the input endpoint.
     * @param output Borrowed destination.
     * @return Progress and terminal status.
     */
    [[nodiscard]] Transfer ReadInto(std::span<std::byte> output) override {
        return reader_.ReadInto(output);
    }

    /**
     * @brief Read with at most one raw read.
     * @param output Borrowed destination.
     * @return Progress and terminal status.
     */
    [[nodiscard]] Transfer Read1Into(std::span<std::byte> output) override {
        return reader_.Read1Into(output);
    }

    /**
     * @brief Read a binary line from the input endpoint.
     * @param size Maximum line size.
     * @return Line bytes or an error.
     */
    [[nodiscard]] Result<Bytes> ReadLine(std::size_t size = kReadAll) override {
        return reader_.ReadLine(size);
    }

    /**
     * @brief Write to the output endpoint.
     * @param input Borrowed source.
     * @return Progress and terminal status.
     */
    [[nodiscard]] Transfer Write(std::span<const std::byte> input) override {
        return writer_.Write(input);
    }

    /**
     * @brief Flush queued output.
     * @return Empty status or a terminal error.
     */
    [[nodiscard]] std::error_code Flush() override {
        return writer_.Flush();
    }

    /**
     * @brief Close both endpoints, even if the writer reports an error.
     * @return First close error or an empty status.
     */
    [[nodiscard]] std::error_code Close() override {
        const auto writeError = writer_.Close();
        const auto readError  = reader_.Close();
        MarkClosed();
        return writeError ? writeError : readError;
    }

private:

    /**
     * @brief Owns and buffers the independent input.
     */
    BufferedReader reader_;

    /**
     * @brief Owns and buffers the independent output.
     */
    BufferedWriter writer_;
};

}  // namespace XOS::IO

#endif  // NXR_IO_BUFFERED_RW_PAIR_H
