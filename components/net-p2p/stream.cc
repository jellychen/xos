/**
 * @file stream.cc
 * @brief Implements nonblocking QUIC stream I/O and termination.
 */

#include "backend-config.h"

#if defined(XOS_NET_P2P_HAS_QUIC)

#include "stream.h"

#include "listener.h"
#include "session.h"
#include "stream-state.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

#include <openssl/err.h>

namespace XOS::NetP2p {

/**
 * @brief Takes ownership of a stream and its retained session.
 * @param state Private stream state.
 */
Stream::Stream(std::unique_ptr<Detail::StreamState>&& state) noexcept : state_(std::move(state)) {
}

/**
 * @brief Moves the private stream state.
 * @param other Stream to move from.
 */
Stream::Stream(Stream&& other) noexcept = default;

/**
 * @brief Replaces the private stream state.
 * @param other Stream to move from.
 * @return This stream.
 */
Stream& Stream::operator=(Stream&& other) noexcept = default;

/**
 * @brief Releases the stream before releasing its parent connection.
 */
Stream::~Stream() = default;

/**
 * @brief Gets the stream's QUIC identifier.
 * @return The connection-local stream ID.
 */
std::uint64_t Stream::Id() const noexcept {
    return SSL_get_stream_id(state_->handle_.get());
}

/**
 * @brief Reads bytes without blocking on the network.
 * @param output Nonempty destination buffer.
 * @param received Number of bytes received.
 * @return Ready, pending, or orderly end of stream.
 * @throws std::invalid_argument If output is empty.
 * @throws std::runtime_error If the stream cannot be read.
 */
Progress Stream::Read(std::span<std::byte> output, std::size_t& received) {
    Detail::CheckSession(*state_->session_);
    received = 0;
    if (output.empty()) {
        throw std::invalid_argument("QUIC read buffer cannot be empty");
    }

    // Preserve the distinction between receiving a FIN and losing the connection.
    auto* handle = state_->handle_.get();
    ERR_clear_error();
    const int result = SSL_read_ex(handle, output.data(), output.size(), &received);
    return result == 1 ? Progress::READY
                       : Detail::CheckQuicIo(handle, result, "Read QUIC stream", true);
}

/**
 * @brief Queues bytes for reliable delivery without blocking.
 * @param data Input bytes. Retry a pending operation with the same bytes and size.
 * @param written Number of bytes consumed from the input prefix.
 * @return Ready or pending.
 * @throws std::runtime_error If the stream cannot be written.
 */
Progress Stream::Write(std::span<const std::byte> data, std::size_t& written) {
    Detail::CheckSession(*state_->session_);
    written = 0;
    if (data.empty()) {
        return Progress::READY;
    }

    // Partial writes permit the caller to continue with the remaining input.
    auto* handle = state_->handle_.get();
    ERR_clear_error();
    const int result = SSL_write_ex(handle, data.data(), data.size(), &written);
    return result == 1 ? Progress::READY : Detail::CheckQuicIo(handle, result, "Write QUIC stream");
}

/**
 * @brief Appends the orderly end marker to the send direction.
 * @throws std::runtime_error If this stream is unable to send a FIN.
 */
void Stream::Finish() {
    Detail::CheckSession(*state_->session_);
    ERR_clear_error();
    if (SSL_stream_conclude(state_->handle_.get(), 0) != 1) {
        Detail::ThrowQuicError("Finish QUIC stream");
    }
}

/**
 * @brief Resets the outgoing stream direction.
 * @param code Application error code in the QUIC varint range.
 * @throws std::invalid_argument If code is too large.
 * @throws std::runtime_error If the send direction cannot be reset.
 */
void Stream::Reset(std::uint64_t code) {
    Detail::CheckSession(*state_->session_);
    Detail::CheckErrorCode(code);
    const SSL_STREAM_RESET_ARGS args{code};
    ERR_clear_error();
    if (SSL_stream_reset(state_->handle_.get(), &args, sizeof(args)) != 1) {
        Detail::ThrowQuicError("Reset QUIC stream");
    }
}

/**
 * @brief Waits for bytes or a receive-side FIN.
 * @param output Nonempty destination.
 * @param received Number of bytes received.
 * @param timeout Maximum wait in milliseconds.
 * @param stop Optional operation token.
 * @return Ready, pending on timeout, or orderly EOF.
 * @throws std::invalid_argument If the timeout or buffer is invalid.
 * @throws std::runtime_error If reading fails.
 * @throws std::system_error On cancellation or socket errors.
 */
Progress Stream::ReadFor(
    std::span<std::byte>      output,
    std::size_t&              received,
    std::chrono::milliseconds timeout,
    StopToken                 stop) {
    received    = 0;
    auto result = Progress::PENDING;
    Detail::RetryUntil(*state_->session_->listener_, timeout, stop, [&] {
        result = Read(output, received);
        return result != Progress::PENDING;
    });
    return result;
}

/**
 * @brief Waits until the transport can queue bytes.
 * @param data Data to queue.
 * @param written Number of bytes consumed from the input prefix.
 * @param timeout Maximum wait in milliseconds.
 * @param stop Optional operation token.
 * @return Ready or pending on timeout.
 * @throws std::invalid_argument If timeout is negative.
 * @throws std::runtime_error If writing fails.
 * @throws std::system_error On cancellation or socket errors.
 */
Progress Stream::WriteFor(
    std::span<const std::byte> data,
    std::size_t&               written,
    std::chrono::milliseconds  timeout,
    StopToken                  stop) {
    written     = 0;
    auto result = Progress::PENDING;
    Detail::RetryUntil(*state_->session_->listener_, timeout, stop, [&] {
        result = Write(data, written);
        return result != Progress::PENDING;
    });
    return result;
}

/**
 * @brief Queues an entire input using a single operation deadline.
 * @param data Bytes to queue.
 * @param written Receives the total queued prefix size.
 * @param timeout Total time to wait in milliseconds.
 * @param stop Optional operation token.
 * @return Ready when the full input is queued, or pending on timeout.
 * @throws std::invalid_argument If timeout is negative.
 * @throws std::runtime_error If writing fails.
 * @throws std::system_error If canceled or the socket fails.
 */
Progress Stream::WriteAllFor(
    std::span<const std::byte> data,
    std::size_t&               written,
    std::chrono::milliseconds  timeout,
    StopToken                  stop) {
    written             = 0;
    const bool complete = Detail::RetryOperation(*state_->session_->listener_, timeout, stop, [&] {
        std::size_t count = 0;
        if (Write(data.subspan(written), count) == Progress::PENDING) {
            return Detail::RetryAction::WAIT;
        }
        written += count;
        return written == data.size() ? Detail::RetryAction::COMPLETE
                                      : Detail::RetryAction::CONTINUE;
    });
    return complete ? Progress::READY : Progress::PENDING;
}

/**
 * @brief Appends a bounded stream body through the peer's orderly FIN.
 * @param output Vector receiving bytes, retaining any prefix on timeout.
 * @param limit Maximum total vector length for this receive operation.
 * @param timeout Total time to wait in milliseconds.
 * @param stop Optional operation token.
 * @return End of stream when FIN was read, or pending on timeout.
 * @throws std::length_error If the received body exceeds its limit.
 * @throws std::invalid_argument If timeout is negative.
 * @throws std::runtime_error If reading fails.
 * @throws std::system_error If canceled or the socket fails.
 */
Progress Stream::ReadToEndFor(
    std::vector<std::byte>&   output,
    std::size_t               limit,
    std::chrono::milliseconds timeout,
    StopToken                 stop) {
    limit = std::min(limit, output.max_size());
    if (output.size() > limit) {
        throw std::length_error("Existing output exceeds the QUIC stream receive limit");
    }

    // The scratch buffer permits a one-byte probe when the body exactly fills the limit.
    // Reserve before consuming bytes so allocation failure leaves the receive position intact.
    constexpr std::size_t             kChunkSize = 16 * 1024;
    std::array<std::byte, kChunkSize> scratch;
    const bool complete = Detail::RetryOperation(*state_->session_->listener_, timeout, stop, [&] {
        const auto chunk    = std::min(scratch.size(), limit - output.size());
        const auto required = output.size() + chunk;
        if (output.capacity() < required) {
            const auto grown =
                output.capacity() + std::min(output.capacity(), limit - output.capacity());
            output.reserve(std::max(required, grown));
        }
        std::size_t count  = 0;
        const auto  result = Read(std::span(scratch).first(std::max<std::size_t>(1, chunk)), count);
        if (result == Progress::END_OF_STREAM) {
            return Detail::RetryAction::COMPLETE;
        }
        if (result == Progress::PENDING) {
            return Detail::RetryAction::WAIT;
        }
        if (count > chunk) {
            throw std::length_error("QUIC stream receive limit exceeded");
        }
        output.insert(output.end(), scratch.data(), scratch.data() + count);
        return Detail::RetryAction::CONTINUE;
    });
    return complete ? Progress::END_OF_STREAM : Progress::PENDING;
}

}  // namespace XOS::NetP2p

#endif
