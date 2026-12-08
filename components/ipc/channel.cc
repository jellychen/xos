/**
 * @file channel.cc
 * @brief Implements the portable record format and channel lifetime.
 */

#include "channel.h"

#include "backend/native-channel.h"

#include <common/functional/scope-exit.h>
#include <common/memory/byte-reader.h>
#include <common/memory/byte-writer.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <utility>

namespace XOS::Ipc {
namespace {

/**
 * @brief Serializes a payload size using a fixed four-byte big-endian prefix.
 */
using FrameHeader = std::array<std::uint8_t, sizeof(std::uint32_t)>;

/**
 * @brief Reads exactly one span through a native byte stream.
 * @param stream Borrowed connection.
 * @param bytes Remaining bytes in the header or body.
 * @param deadline Absolute time limit for the full frame.
 * @param readingHeader True while reading the frame length.
 * @return Success after the full span or an error after timeout or end of stream.
 */
Result<void> ReadAll(
    Detail::NativeChannel&  stream,
    std::span<std::uint8_t> bytes,
    Detail::IoDeadline      deadline,
    bool                    readingHeader) {
    while (!bytes.empty()) {
        const auto result = stream.ReadBuffered(bytes, deadline, readingHeader);
        if (!result) {
            return Result<void>::Failure(result.GetError());
        }
        const auto count = result.GetValue();
        if (count == 0) {
            return Result<void>::Failure(std::make_error_code(std::errc::connection_reset));
        }
        bytes = bytes.subspan(count);
    }
    return Result<void>::Success();
}

}  // namespace

/**
 * @brief Takes ownership of an open stream.
 * @param native Backend connection.
 */
Channel::Channel(std::unique_ptr<Detail::NativeChannel> native) noexcept
    : native_(std::move(native)) {
}

/**
 * @brief Transfers the open stream.
 * @param other Source channel.
 */
Channel::Channel(Channel&& other) noexcept = default;

/**
 * @brief Replaces the open stream.
 * @param other Source channel.
 * @return This channel.
 */
Channel& Channel::operator=(Channel&& other) noexcept = default;

/**
 * @brief Releases any open stream.
 */
Channel::~Channel() = default;

/**
 * @brief Opens the selected platform backend.
 * @param endpoint Address to connect to.
 * @param deadline Time limit for connecting.
 * @return Connected channel or a backend error.
 */
Result<Channel> Channel::Connect(const Endpoint& endpoint, Common::Deadline deadline) {
    auto result = Detail::ConnectNative(endpoint, deadline);
    if (!result) {
        return Result<Channel>::Failure(result.GetError());
    }
    return Result<Channel>::Success(Channel(std::move(result).GetValue()));
}

/**
 * @brief Retries only the native connection, with bounded backoff.
 * @param endpoint Address that may be temporarily unavailable.
 * @param deadline Shared time limit for attempts and waits.
 * @return Connected channel, timeout, or a terminal connection error.
 */
Result<Channel> Channel::ConnectWhenReady(const Endpoint& endpoint, Common::Deadline deadline) {
    return ConnectWhenReadyWithDeadline(endpoint, deadline);
}

/**
 * @brief Retries connection failures while the operation may still proceed.
 * @param endpoint Address that may be temporarily unavailable.
 * @param deadline Shared time limit and optional shutdown flag.
 * @return Connected channel or an error.
 */
Result<Channel> Channel::ConnectWhenReadyWithDeadline(
    const Endpoint&    endpoint,
    Detail::IoDeadline deadline) {
    using namespace std::chrono_literals;
    auto delay = 2ms;
    for (;;) {
        auto connection = Detail::ConnectNative(endpoint, deadline);
        if (connection) {
            return Result<Channel>::Success(Channel(std::move(connection).GetValue()));
        }
        if (!IsRetryableConnectError(connection.GetError())) {
            return Result<Channel>::Failure(connection.GetError());
        }
        const auto now = Common::Deadline::Clock::now();
        if (const auto error = deadline.Error()) {
            return Result<Channel>::Failure(error);
        }
        const auto retryAt = Common::Deadline::After(delay, now).GetTimePoint();
        Detail::WaitBeforeConnectRetry(
            Common::Deadline(std::min(retryAt, deadline.Deadline().GetTimePoint())));
        delay = std::min(delay * 2, 32ms);
    }
}

/**
 * @brief Tests whether there is a local connection to use.
 * @return True if the channel still owns its native stream.
 */
bool Channel::IsOpen() const noexcept {
    return static_cast<bool>(native_);
}

/**
 * @brief Writes the size prefix followed by the message body.
 * @param message Borrowed payload.
 * @param deadline Time limit for both header and body.
 * @return Success or an error. A failed transfer closes the connection.
 */
Result<void> Channel::Send(std::span<const std::uint8_t> message, Common::Deadline deadline) {
    return SendFrame(message, deadline);
}

/**
 * @brief Writes a size-prefixed frame under an optional shutdown signal.
 * @param message Borrowed payload.
 * @param deadline Time limit and optional shutdown flag.
 * @return Success once written, or an error.
 */
Result<void> Channel::SendFrame(
    std::span<const std::uint8_t> message,
    Detail::IoDeadline            deadline) {
    if (!native_) {
        return Result<void>::Failure(std::make_error_code(std::errc::not_connected));
    }
    if (message.size() > kMaxMessageSize) {
        return Result<void>::Failure(std::make_error_code(std::errc::message_size));
    }

    if (const auto error = deadline.Error()) {
        return Result<void>::Failure(error);
    }

    FrameHeader header{};
    Common::ByteWriter(header).WriteBig(static_cast<std::uint32_t>(message.size()));
    std::span<const std::uint8_t> prefix(header);
    while (!prefix.empty() || !message.empty()) {
        const auto written = native_->Write(prefix, message, deadline);
        if (!written || written.GetValue() == 0) {
            Close();
            return Result<void>::Failure(
                written ? std::make_error_code(std::errc::connection_reset) : written.GetError());
        }

        // A partial native write may end within the header or after entering the payload.
        const auto count       = written.GetValue();
        const auto headerCount = std::min(count, prefix.size());
        prefix                 = prefix.subspan(headerCount);
        message                = message.subspan(count - headerCount);
    }
    return Result<void>::Success();
}

/**
 * @brief Reads and validates one message before restoring the connection owner.
 * @param deadline Time limit for both header and body.
 * @return Owned message or an error. Scope exit closes a failed transfer.
 */
Result<std::vector<std::uint8_t>> Channel::Receive(Common::Deadline deadline) {
    using MessageResult = Result<std::vector<std::uint8_t>>;
    std::vector<std::uint8_t> message;
    if (auto result = ReceiveInto(message, deadline); !result) {
        return MessageResult::Failure(result.GetError());
    }
    return MessageResult::Success(std::move(message));
}

/**
 * @brief Reads a complete frame, reusing the caller's existing storage when possible.
 * @param buffer Caller-owned message storage, cleared on failure.
 * @param deadline Time limit shared by both header and payload.
 * @return Success or an error. A failed transfer closes the connection.
 */
Result<void> Channel::ReceiveInto(std::vector<std::uint8_t>& buffer, Common::Deadline deadline) {
    return ReadFrame(buffer, deadline);
}

/**
 * @brief Sends the supplied text as one unchanged payload.
 * @param text Borrowed bytes.
 * @param deadline Time limit for the frame.
 * @return Same status and channel lifetime as Send.
 */
Result<void> Channel::SendText(std::string_view text, Common::Deadline deadline) {
    return Send(
        std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()), deadline);
}

/**
 * @brief Receives directly into string storage without an intermediate byte vector.
 * @param deadline Time limit for the frame.
 * @return Owned text bytes or a transport error.
 */
Result<std::string> Channel::ReceiveText(Common::Deadline deadline) {
    std::string text;
    if (auto result = ReceiveTextInto(text, deadline); !result) {
        return Result<std::string>::Failure(result.GetError());
    }
    return Result<std::string>::Success(std::move(text));
}

/**
 * @brief Reads the next frame into the caller's string without an intermediate buffer.
 * @param buffer Caller-owned storage, cleared on error.
 * @param deadline Time limit shared by the header and payload.
 * @return Success once the whole message has been received.
 */
Result<void> Channel::ReceiveTextInto(std::string& buffer, Common::Deadline deadline) {
    return ReceiveTextWithDeadline(buffer, deadline);
}

/**
 * @brief Reads a string frame under an optional shutdown signal.
 * @param buffer Caller-owned storage, cleared on error.
 * @param deadline Time limit and optional shutdown flag.
 * @return Success or the reason the read failed.
 */
Result<void> Channel::ReceiveTextWithDeadline(std::string& buffer, Detail::IoDeadline deadline) {
    return ReadFrame(buffer, deadline);
}

/**
 * @brief Reads a complete frame into the caller's final buffer.
 * @param buffer Caller-owned vector or string, cleared on error.
 * @param deadline Time limit shared by the header and payload.
 * @return Success or an error. After I/O starts, failure closes the stream.
 */
template <class Buffer>
Result<void> Channel::ReadFrame(Buffer& buffer, Detail::IoDeadline deadline) {
    auto clearBuffer = Common::ScopeExit([&]() noexcept { buffer.clear(); });
    if (!native_) {
        return Result<void>::Failure(std::make_error_code(std::errc::not_connected));
    }

    if (const auto error = deadline.Error()) {
        return Result<void>::Failure(error);
    }

    // Keep the connection local until the complete frame has been consumed, including allocation.
    auto        stream = std::move(native_);
    FrameHeader header{};
    if (auto result = ReadAll(*stream, header, deadline, true); !result) {
        return result;
    }
    const auto size = *Common::ByteReader(header).ReadBig<std::uint32_t>();
    if (size > kMaxMessageSize) {
        return Result<void>::Failure(std::make_error_code(std::errc::message_size));
    }
    buffer.resize(size);
    const auto bytes = std::span(reinterpret_cast<std::uint8_t*>(buffer.data()), buffer.size());
    if (auto result = ReadAll(*stream, bytes, deadline, false); !result) {
        return result;
    }
    stream->ObserveFrameSize(size);
    native_ = std::move(stream);
    clearBuffer.Release();
    return Result<void>::Success();
}

/**
 * @brief Releases the backend stream.
 */
void Channel::Close() noexcept {
    native_.reset();
}

}  // namespace XOS::Ipc
