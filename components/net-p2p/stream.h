/**
 * @file stream.h
 * @brief Declares the public QUIC stream interface.
 */

#ifndef XOS_NET_P2P_STREAM_H
#define XOS_NET_P2P_STREAM_H

#include "progress.h"
#include "stop-token.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace XOS::NetP2p {

namespace Detail {
class StreamState;
}

/**
 * @brief Owns one nonblocking QUIC stream.
 * @details Use on the owning endpoint's event-loop thread. A moved-from stream
 * may be destroyed or assigned. Keep the endpoint alive and drive its events
 * while transferring data.
 */
class Stream {
public:

    /**
     * @brief Transfers ownership of the stream.
     * @param other Stream to move from.
     */
    Stream(Stream&& other) noexcept;

    /**
     * @brief Replaces this stream with a stream owned by another handle.
     * @param other Stream to move from.
     * @return This stream handle.
     */
    Stream& operator=(Stream&& other) noexcept;

    /**
     * @brief Releases the stream and abandons any unfinished directions.
     */
    ~Stream();

    /**
     * @brief Returns the QUIC stream identifier.
     * @return The stream identifier within the connection.
     */
    [[nodiscard]] std::uint64_t Id() const noexcept;

    /**
     * @brief Copies currently available bytes into a nonempty buffer.
     * @param output Writable destination.
     * @param received Number of bytes copied, set to zero on pending or EOF.
     * @return Ready, pending, or orderly end of stream.
     * @throws std::invalid_argument If the buffer is empty.
     * @throws std::runtime_error If the read direction fails or is unavailable.
     */
    [[nodiscard]] Progress Read(std::span<std::byte> output, std::size_t& received);

    /**
     * @brief Queues bytes subject to QUIC flow control.
     * @param data Bytes to queue. On pending, retry with the same bytes and size.
     * @param written Bytes consumed from the prefix of data, or zero on pending.
     * @return Ready or pending.
     * @throws std::runtime_error If the write direction fails or is unavailable.
     */
    [[nodiscard]] Progress Write(std::span<const std::byte> data, std::size_t& written);

    /**
     * @brief Queues the orderly end of the sending direction after buffered data.
     * @pre Complete any pending Write call first.
     * @throws std::runtime_error If the write direction cannot be concluded.
     */
    void Finish();

    /**
     * @brief Resets the send direction with a QUIC application error.
     * @param code Error code in the 62-bit QUIC varint range.
     * @throws std::invalid_argument If the code is outside the QUIC range.
     * @throws std::runtime_error If the send direction cannot be reset.
     */
    void Reset(std::uint64_t code);

    /**
     * @brief Waits for bytes or a receive-side FIN.
     * @param output Nonempty writable destination.
     * @param received Number of bytes read, or zero on timeout or EOF.
     * @param timeout Maximum wait in milliseconds.
     * @param stop Optional cancellation token.
     * @return Ready, pending on timeout, or orderly end of stream.
     * @throws std::invalid_argument If the buffer is empty or timeout is negative.
     * @throws std::runtime_error If the read direction fails.
     * @throws std::system_error On cancellation or socket errors.
     */
    [[nodiscard]] Progress ReadFor(
        std::span<std::byte>      output,
        std::size_t&              received,
        std::chrono::milliseconds timeout = std::chrono::seconds(5),
        StopToken                 stop    = {});

    /**
     * @brief Waits until the transport can queue a prefix of the supplied bytes.
     * @param data Input bytes. On pending, retry with the same bytes and size.
     * @param written Number of bytes consumed, or zero on timeout.
     * @param timeout Maximum wait in milliseconds.
     * @param stop Optional cancellation token.
     * @return Ready or pending on timeout.
     * @throws std::invalid_argument If timeout is negative.
     * @throws std::runtime_error If the write direction fails.
     * @throws std::system_error On cancellation or socket errors.
     */
    [[nodiscard]] Progress WriteFor(
        std::span<const std::byte> data,
        std::size_t&               written,
        std::chrono::milliseconds  timeout = std::chrono::seconds(5),
        StopToken                  stop    = {});

    /**
     * @brief Queues the entire input under one shared timeout.
     * @param data Bytes to queue.
     * @param written Total bytes queued from this call's input prefix. If the
     * result is pending, resume with the remaining span from this same input.
     * @param timeout Total time to wait in milliseconds.
     * @param stop Optional cancellation token.
     * @return Ready when all bytes have been queued, or pending on timeout.
     * @throws std::invalid_argument If timeout is negative.
     * @throws std::runtime_error If stream writing fails.
     * @throws std::system_error If canceled or the socket fails.
     */
    [[nodiscard]] Progress WriteAllFor(
        std::span<const std::byte> data,
        std::size_t&               written,
        std::chrono::milliseconds  timeout = std::chrono::seconds(5),
        StopToken                  stop    = {});

    /**
     * @brief Appends bytes through the peer's FIN under one shared timeout.
     * @param output Destination. Call again with the same vector to preserve a partial result.
     * @param limit Limit in bytes for output including bytes already in it.
     * @param timeout Total time to wait in milliseconds.
     * @param stop Optional cancellation token.
     * @return End of stream on orderly completion, or pending on timeout.
     * @throws std::length_error If the limit is already exceeded or the peer sends excess data.
     * @throws std::invalid_argument If timeout is negative.
     * @throws std::runtime_error If stream reading fails.
     * @throws std::system_error If canceled or the socket fails.
     */
    [[nodiscard]] Progress ReadToEndFor(
        std::vector<std::byte>&   output,
        std::size_t               limit,
        std::chrono::milliseconds timeout = std::chrono::seconds(5),
        StopToken                 stop    = {});

private:

    friend class Connection;

    /**
     * @brief Wraps an owned QUIC stream and its connection.
     * @param state Stream implementation.
     */
    explicit Stream(std::unique_ptr<Detail::StreamState>&& state) noexcept;

    /**
     * @brief Owns the implementation and retains its parent connection.
     */
    std::unique_ptr<Detail::StreamState> state_;
};

}  // namespace XOS::NetP2p

#endif
