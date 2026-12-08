/**
 * @file channel.h
 * @brief Exchanges length-prefixed messages over one local IPC connection.
 */

#ifndef XOS_IPC_CHANNEL_H
#define XOS_IPC_CHANNEL_H

#include "endpoint.h"
#include "result.h"

#include "common/time/deadline.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Ipc {
namespace Detail {
class IoDeadline;
class NativeChannel;
struct PendingRequest;
}
class Listener;
class TextServer;

/**
 * @brief Maximum application payload size in bytes. An empty payload is legal.
 */
inline constexpr std::size_t kMaxMessageSize = 64 * 1024;

/**
 * @brief Default time limit for convenience operations.
 */
inline constexpr auto kDefaultTimeout = std::chrono::seconds(5);

/**
 * @brief Owns one bidirectional local IPC stream.
 * @details Externally serialize all operations on each channel, including Close and destruction.
 *          Separate channel objects can be used on different threads.
 */
class Channel final {
public:

    /**
     * @brief Transfers ownership of the connection.
     * @param other Source channel, left closed.
     */
    Channel(Channel&& other) noexcept;

    /**
     * @brief Closes the current connection and takes ownership from another channel.
     * @param other Source channel, left closed when distinct.
     * @return This channel.
     */
    Channel& operator=(Channel&& other) noexcept;

    /**
     * @brief Closes the connection and releases all resources.
     */
    ~Channel();

    /**
     * @brief Connects to a local listener for the current user scope.
     * @param endpoint Address published by the listener.
     * @param deadline Absolute time limit for the attempt.
     * @return Connected channel, or an error such as no_such_file_or_directory,
     *         connection_refused, resource_unavailable_try_again, timed_out, or
     *         operation_not_supported. Callers may retry transient failures.
     */
    [[nodiscard]] static Result<Channel> Connect(
        const Endpoint&  endpoint,
        Common::Deadline deadline);

    /**
     * @brief Waits for a local listener that is starting, busy or restarting.
     * @param endpoint Address published by the listener.
     * @param deadline Absolute time limit shared by all connection attempts.
     * @return Connected channel, timed_out if the listener was not ready in time, or the first
     *         nonretryable error. Unsupported targets report operation_not_supported immediately.
     */
    [[nodiscard]] static Result<Channel> ConnectWhenReady(
        const Endpoint&  endpoint,
        Common::Deadline deadline = Common::Deadline::After(kDefaultTimeout));

    /**
     * @brief Checks whether this object still owns an open local connection.
     * @return True while the channel can be used. Peer liveness is observed by I/O.
     */
    [[nodiscard]] bool IsOpen() const noexcept;

    /**
     * @brief Sends a complete message under one time limit.
     * @param message Bytes borrowed until this call returns.
     * @param deadline Absolute time limit for the full frame.
     * @return Success once written to the transport, or an error. Oversized messages are
     *         rejected before writing. A deadline already expired at entry leaves the channel
     *         open. Transport failures close the channel.
     */
    [[nodiscard]] Result<void> Send(
        std::span<const std::uint8_t> message,
        Common::Deadline              deadline);

    /**
     * @brief Receives one complete message under one time limit.
     * @param deadline Absolute time limit for the full frame.
     * @return Owned payload or an error. A closed peer reports connection_reset, even at a
     *         message boundary. A deadline already expired at entry leaves the channel open.
     *         Once I/O starts, a receive error closes the channel.
     * @throws std::bad_alloc If the frame cannot be allocated. The connection is closed.
     */
    [[nodiscard]] Result<std::vector<std::uint8_t>> Receive(Common::Deadline deadline);

    /**
     * @brief Receives one complete message into reusable storage.
     * @param buffer Caller-owned storage. Replaced on success and cleared on error.
     * @param deadline Absolute time limit for the full frame.
     * @return Success when buffer contains the entire message, otherwise an error with the same
     *         channel lifetime semantics as Receive.
     * @throws std::bad_alloc If the buffer must grow and cannot allocate. The channel is closed
     *         and the buffer is cleared.
     */
    [[nodiscard]] Result<void> ReceiveInto(
        std::vector<std::uint8_t>& buffer,
        Common::Deadline           deadline);

    /**
     * @brief Sends a text message as bytes without adding a terminator or changing its encoding.
     * @param text Bytes to send, including any embedded NUL bytes.
     * @param deadline Time limit for the frame.
     * @return Same success, errors and channel lifetime as Send.
     */
    [[nodiscard]] Result<void> SendText(
        std::string_view text,
        Common::Deadline deadline = Common::Deadline::After(kDefaultTimeout));

    /**
     * @brief Receives the next message directly into a string.
     * @param deadline Time limit for the frame.
     * @return Original bytes in an owned string, or the same errors as Receive.
     * @throws std::bad_alloc If the message cannot be allocated. The connection is closed.
     */
    [[nodiscard]] Result<std::string> ReceiveText(
        Common::Deadline deadline = Common::Deadline::After(kDefaultTimeout));

    /**
     * @brief Receives text directly into reusable string storage.
     * @param buffer Caller-owned storage. Replaced on success and cleared on error.
     * @param deadline Time limit for the frame.
     * @return Same success, errors and channel lifetime as ReceiveInto.
     * @throws std::bad_alloc If the buffer must grow and cannot allocate. The connection closes.
     */
    [[nodiscard]] Result<void> ReceiveTextInto(
        std::string&     buffer,
        Common::Deadline deadline = Common::Deadline::After(kDefaultTimeout));

    /**
     * @brief Releases local resources. Use an application acknowledgment to confirm consumption.
     */
    void Close() noexcept;

private:

    friend class Listener;
    friend class TextServer;
    friend struct Detail::PendingRequest;

    /**
     * @brief Waits for a connection within a cancelable budget.
     * @param endpoint Listener address.
     * @param deadline Time limit and optional shutdown flag.
     * @return Connected channel or the reason waiting ended.
     */
    [[nodiscard]] static Result<Channel> ConnectWhenReadyWithDeadline(
        const Endpoint&    endpoint,
        Detail::IoDeadline deadline);

    /**
     * @brief Writes a complete frame within a cancelable budget.
     * @param message Borrowed payload.
     * @param deadline Time limit and optional shutdown flag.
     * @return Success or a transport, deadline or cancellation error.
     */
    [[nodiscard]] Result<void> SendFrame(
        std::span<const std::uint8_t> message,
        Detail::IoDeadline            deadline);

    /**
     * @brief Reads a text frame into reusable storage within a cancelable budget.
     * @param buffer Receiver storage, cleared on failure.
     * @param deadline Time limit and optional shutdown flag.
     * @return Success or a transport, deadline or cancellation error.
     */
    [[nodiscard]] Result<void> ReceiveTextWithDeadline(
        std::string&       buffer,
        Detail::IoDeadline deadline);

    /**
     * @brief Reads a frame directly into an owning byte or character buffer.
     * @param buffer Caller-owned storage, cleared on error.
     * @param deadline Time limit for both the header and the payload.
     * @return Success after the complete frame has been read.
     */
    template <class Buffer>
    [[nodiscard]] Result<void> ReadFrame(Buffer& buffer, Detail::IoDeadline deadline);

    /**
     * @brief Adopts a connected backend.
     * @param native Exclusive ownership of the stream.
     */
    explicit Channel(std::unique_ptr<Detail::NativeChannel> native) noexcept;

    /**
     * @brief Connection owner, empty after Close or a fatal I/O error.
     */
    std::unique_ptr<Detail::NativeChannel> native_;
};

}  // namespace XOS::Ipc

#endif  // XOS_IPC_CHANNEL_H
