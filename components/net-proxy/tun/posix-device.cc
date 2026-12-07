/**
 * @file posix-device.cc
 * @brief Implements complete-packet POSIX I/O with bounded poll waits.
 */

#include "posix-device.h"

#include "network-backend.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <climits>
#include <utility>

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>

namespace XOS::NetProxy::Detail {
namespace {

/**
 * @brief Suppresses SIGPIPE for individual socket sends on supported systems.
 */
#if defined(MSG_NOSIGNAL)
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

/**
 * @brief Receive a datagram and reject messages truncated by the kernel.
 * @param descriptor Nonblocking packet socket.
 * @param buffer Borrowed packet buffer.
 * @return Bytes received or a native failure. Truncation reports EMSGSIZE.
 */
ssize_t ReceiveDatagram(int descriptor, std::span<std::byte> buffer) noexcept {
    iovec  segment{buffer.data(), buffer.size()};
    msghdr message{};
    message.msg_iov    = &segment;
    message.msg_iovlen = 1;
    const auto size    = recvmsg(descriptor, &message, 0);
    if (size >= 0 && (message.msg_flags & MSG_TRUNC) != 0) {
        errno = EMSGSIZE;
        return -1;
    }
    return size;
}

/**
 * @brief Wait for a descriptor event until a monotonic deadline.
 * @param descriptor Nonblocking packet descriptor.
 * @param events Poll readiness mask.
 * @param deadline Monotonic wait limit.
 * @return Success or a timeout, disconnect, or native error.
 */
std::error_code Wait(int descriptor, short events, Common::Deadline deadline) noexcept {
    pollfd event{descriptor, events, 0};
    for (;;) {
        // Round positive sub-millisecond waits up and keep very long durations representable.
        using namespace std::chrono;
        const auto interval = std::min(
            deadline.Remaining(), duration_cast<Common::Deadline::Duration>(milliseconds(INT_MAX)));
        const auto timeout = static_cast<int>(ceil<milliseconds>(interval).count());
        const int  status  = poll(&event, 1, timeout);
        if (status > 0 && (event.revents & events) != 0) {
            return {};
        }
        if (status > 0) {
            return std::make_error_code(
                (event.revents & POLLNVAL) != 0 ? std::errc::bad_file_descriptor
                                                : std::errc::not_connected);
        }
        if (status < 0 && errno != EINTR) {
            return {errno, std::generic_category()};
        }
        if (deadline.IsExpired()) {
            return std::make_error_code(std::errc::timed_out);
        }
    }
}

}  // namespace

/**
 * @brief Store descriptor ownership and copy its display name.
 * @param descriptor Nonblocking descriptor transferred into this device.
 * @param name Display name.
 * @param packetSocket True for a datagram or sequenced-packet socket.
 * @throws std::bad_alloc If the name cannot be copied.
 */
PosixDevice::PosixDevice(PosixDescriptor&& descriptor, std::string_view name, bool packetSocket)
    : descriptor_(std::move(descriptor)), name_(name), packet_socket_(packetSocket) {
}

/**
 * @brief Return the name copied on construction.
 * @return Borrowed device name.
 */
std::string_view PosixDevice::GetName() const noexcept {
    return name_;
}

/**
 * @brief Read one packet, retrying transient failures until the deadline.
 * @param buffer Destination for IP bytes.
 * @param deadline Latest time to wait for input.
 * @return Bytes read or a native error.
 */
Result<std::size_t> PosixDevice::ReadPacket(
    std::span<std::byte> buffer,
    Common::Deadline     deadline) noexcept {
    for (;;) {
        const auto size = packet_socket_ ? ReceiveDatagram(descriptor_.Get(), buffer)
                                         : read(descriptor_.Get(), buffer.data(), buffer.size());
        if (size > 0) {
            return Result<std::size_t>::Success(static_cast<std::size_t>(size));
        }
        if (size == 0) {
            return Result<std::size_t>::Failure(std::make_error_code(std::errc::not_connected));
        }
        if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            return Result<std::size_t>::Failure(std::error_code(errno, std::generic_category()));
        }
        if (deadline.IsExpired()) {
            return Result<std::size_t>::Failure(std::make_error_code(std::errc::timed_out));
        }
        if (const auto error = Wait(descriptor_.Get(), POLLIN, deadline); error) {
            return Result<std::size_t>::Failure(error);
        }
    }
}

/**
 * @brief Write one packet, retrying transient failures until the deadline.
 * @param packet Borrowed IP packet.
 * @param deadline Latest time to wait for a writable descriptor.
 * @return Success or a native error. A partial write is never retried as a new packet.
 */
Result<void> PosixDevice::WritePacket(
    std::span<const std::byte> packet,
    Common::Deadline           deadline) noexcept {
    for (;;) {
        const auto size = packet_socket_
                              ? send(descriptor_.Get(), packet.data(), packet.size(), kSendFlags)
                              : write(descriptor_.Get(), packet.data(), packet.size());
        if (size >= 0) {
            return static_cast<std::size_t>(size) == packet.size()
                       ? Result<void>::Success()
                       : Result<void>::Failure(std::make_error_code(std::errc::io_error));
        }
        if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            return Result<void>::Failure(std::error_code(errno, std::generic_category()));
        }
        if (deadline.IsExpired()) {
            return Result<void>::Failure(std::make_error_code(std::errc::timed_out));
        }
        if (const auto error = Wait(descriptor_.Get(), POLLOUT, deadline); error) {
            return Result<void>::Failure(error);
        }
    }
}

/**
 * @brief Securely adopt a platform-provided nonblocking packet descriptor.
 * @param descriptor Owned unframed TUN or packet socket descriptor.
 * @param name Name copied into the packet device.
 * @return Owned device or a native error.
 * @throws std::bad_alloc If allocation of the device or its name fails.
 */
Result<std::unique_ptr<PacketDevice>> AdoptVirtualNetworkDescriptor(
    int              descriptor,
    std::string_view name) {
    // Own the descriptor before any operation that can fail.
    PosixDescriptor owned(descriptor);
    using DeviceResult = Result<std::unique_ptr<PacketDevice>>;
    struct stat metadata{};
    if (fstat(descriptor, &metadata) == -1) {
        return DeviceResult::Failure(std::error_code(errno, std::generic_category()));
    }
    const bool packetSocket = S_ISSOCK(metadata.st_mode);
    if (packetSocket) {
        int       type     = 0;
        socklen_t typeSize = sizeof(type);
        if (getsockopt(descriptor, SOL_SOCKET, SO_TYPE, &type, &typeSize) == -1) {
            return DeviceResult::Failure(std::error_code(errno, std::generic_category()));
        }
        if (type != SOCK_DGRAM && type != SOCK_SEQPACKET) {
            return DeviceResult::Failure(std::make_error_code(std::errc::wrong_protocol_type));
        }
        // Set a socket-local option on platforms without a per-send SIGPIPE flag.
#if !defined(MSG_NOSIGNAL) && defined(SO_NOSIGPIPE)
        const int noSignal = 1;
        if (setsockopt(descriptor, SOL_SOCKET, SO_NOSIGPIPE, &noSignal, sizeof(noSignal)) == -1) {
            return DeviceResult::Failure(std::error_code(errno, std::generic_category()));
        }
#elif !defined(MSG_NOSIGNAL)
        if (type == SOCK_SEQPACKET) {
            return DeviceResult::Failure(std::make_error_code(std::errc::operation_not_supported));
        }
#endif
    } else if (!S_ISCHR(metadata.st_mode)) {
        return DeviceResult::Failure(std::make_error_code(std::errc::wrong_protocol_type));
    }
    const int flags           = fcntl(descriptor, F_GETFL);
    const int descriptorFlags = fcntl(descriptor, F_GETFD);
    if (flags == -1 || descriptorFlags == -1 ||
        fcntl(descriptor, F_SETFD, descriptorFlags | FD_CLOEXEC) == -1 ||
        fcntl(descriptor, F_SETFL, flags | O_NONBLOCK) == -1) {
        return DeviceResult::Failure(std::error_code(errno, std::generic_category()));
    }
    return DeviceResult::Success(
        std::make_unique<PosixDevice>(std::move(owned), name, packetSocket));
}

}  // namespace XOS::NetProxy::Detail
