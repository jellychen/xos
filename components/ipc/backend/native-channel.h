/**
 * @file native-channel.h
 * @brief Defines the backend byte stream shared by frame codecs.
 */

#ifndef XOS_IPC_BACKEND_NATIVE_CHANNEL_H
#define XOS_IPC_BACKEND_NATIVE_CHANNEL_H

#include "../channel.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace XOS::Ipc::Detail {

/**
 * @brief Upper bound for small-frame coalescing and buffered reads, in bytes.
 */
inline constexpr std::size_t kSmallFrameSize = 256;

/**
 * @brief Owns a native connection and transfers byte prefixes.
 */
class NativeChannel {
public:

    /**
     * @brief Releases the platform connection.
     */
    virtual ~NativeChannel() = default;

    /**
     * @brief Reads bytes from a bounded lookahead buffer or directly from the transport.
     * @param target Nonempty destination for this prefix.
     * @param deadline Absolute time limit for the transfer.
     * @param readingHeader True while reading the frame length.
     * @return Received byte count, zero on end of stream, or an error.
     */
    [[nodiscard]] Result<std::size_t>
    ReadBuffered(std::span<std::uint8_t> target, Common::Deadline deadline, bool readingHeader) {
        if (read_offset_ == read_size_) {
            if (!readingHeader || !prefer_lookahead_) {
                return Read(target, deadline);
            }
            const auto loaded = Read(lookahead_, deadline);
            if (!loaded || loaded.GetValue() == 0) {
                return loaded;
            }
            read_offset_ = 0;
            read_size_   = loaded.GetValue();
        } else if (deadline.IsExpired()) {
            return Result<std::size_t>::Failure(std::make_error_code(std::errc::timed_out));
        }

        // A native read can contain a body and the beginning of a later frame.
        const auto count = std::min(target.size(), read_size_ - read_offset_);
        std::memcpy(target.data(), lookahead_.data() + read_offset_, count);
        read_offset_ += count;
        return Result<std::size_t>::Success(count);
    }

    /**
     * @brief Adjusts lookahead for the next message on this connection.
     * @param payloadSize Length of the last complete payload in bytes.
     */
    void ObserveFrameSize(std::size_t payloadSize) noexcept {
        // Read the header directly on large-message streams to keep the payload out of staging.
        prefer_lookahead_ = payloadSize <= kSmallFrameSize - sizeof(std::uint32_t);
    }

    /**
     * @brief Reads a prefix of a nonempty writable span.
     * @param target Buffer borrowed until the operation completes.
     * @param deadline Absolute deadline for the transfer.
     * @return Positive byte count, zero on end of stream, or an error.
     */
    [[nodiscard]] virtual Result<std::size_t> Read(
        std::span<std::uint8_t> target,
        Common::Deadline        deadline) = 0;

    /**
     * @brief Writes from two ordered spans, at least one of which is nonempty.
     * @param prefix Remaining frame header, borrowed until the operation completes.
     * @param body Remaining payload, borrowed until the operation completes.
     * @param deadline Absolute deadline for the transfer.
     * @return Positive byte count or an error.
     */
    [[nodiscard]] virtual Result<std::size_t> Write(
        std::span<const std::uint8_t> prefix,
        std::span<const std::uint8_t> body,
        Common::Deadline              deadline) = 0;

private:

    /**
     * @brief Small-frame read ahead. Only the interval [read_offset_, read_size_) holds data.
     */
    std::array<std::uint8_t, kSmallFrameSize> lookahead_;
    std::size_t                               read_offset_ = 0;
    std::size_t                               read_size_   = 0;

    /**
     * @brief Whether to fetch available body bytes together with the next header.
     */
    bool prefer_lookahead_ = true;
};

/**
 * @brief Opens a native connection.
 * @param endpoint Target address.
 * @param deadline Absolute deadline for the attempt.
 * @return Owned connection or an error.
 */
[[nodiscard]] Result<std::unique_ptr<NativeChannel>> ConnectNative(
    const Endpoint&  endpoint,
    Common::Deadline deadline);

/**
 * @brief Waits before another connection attempt on a supported target.
 * @param retryAt Absolute monotonic time of the next attempt.
 */
void WaitBeforeConnectRetry(Common::Deadline retryAt);

}  // namespace XOS::Ipc::Detail

#endif  // XOS_IPC_BACKEND_NATIVE_CHANNEL_H
