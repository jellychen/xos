/**
 * @file posix-device.cc
 * @brief Implements complete-packet POSIX I/O with bounded poll waits.
 */

#if defined(__linux__) && !defined(__ANDROID__) && !defined(__OHOS__) && \
    !defined(XOS_NET_PROXY_POLL)
#define XOS_NET_PROXY_HAVE_MMSG
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#endif

#include "posix-device.h"

#include "network-backend.h"
#include "virtual-network.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <climits>
#include <utility>

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>

#if defined(XOS_NET_PROXY_HAVE_MMSG)
#include <linux/if_tun.h>
#include <net/if.h>
#include <sys/ioctl.h>
#endif

namespace XOS::NetProxy {

/**
 * @brief Report that this backend accepts ownership of host packet descriptors.
 * @return True even when direct interface creation requires a host.
 */
bool VirtualNetwork::SupportsDescriptor() noexcept {
    return true;
}

}  // namespace XOS::NetProxy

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
#if defined(XOS_NET_PROXY_POLL) || !defined(MSG_TRUNC)
    /*
     * Legacy socket ABIs may omit msg_flags. Receive one extra byte in a separate
     * segment so a misleading IP length cannot hide a truncated datagram.
     */
    char                 overflow;
    std::array<iovec, 2> segments{
        {{reinterpret_cast<char*>(buffer.data()), buffer.size()}, {&overflow, 1}}
    };
    msghdr message{};
    message.msg_iov      = segments.data();
    message.msg_iovlen   = 2;
    const auto size      = recvmsg(descriptor, &message, 0);
    const bool truncated = size > 0 && static_cast<std::size_t>(size) > buffer.size();
#else
    iovec  segment{reinterpret_cast<char*>(buffer.data()), buffer.size()};
    msghdr message{};
    message.msg_iov      = &segment;
    message.msg_iovlen   = 1;
    const auto size      = recvmsg(descriptor, &message, 0);
    const bool truncated = size >= 0 && (message.msg_flags & MSG_TRUNC) != 0;
#endif
    if (truncated) {
        errno = EMSGSIZE;
        return -1;
    }
    return size;
}

/**
 * @brief Read one unframed TUN packet with room to detect bytes beyond the caller's capacity.
 * @param descriptor Nonblocking packet descriptor.
 * @param buffer Borrowed packet destination.
 * @return Bytes read or a native error. Truncation reports EMSGSIZE.
 */
ssize_t ReceiveTun(int descriptor, std::span<std::byte> buffer) noexcept {
#if defined(XOS_NET_PROXY_HAVE_MMSG)
    // The Linux TUN driver consumes one packet across the entire readv request.
    const auto                 capacity = std::min(buffer.size(), kMaximumPacketSize);
    std::byte                  overflow;
    const std::array<iovec, 2> fragments{
        {{buffer.data(), capacity}, {&overflow, 1}}
    };
    const auto size = buffer.size() > capacity ? read(descriptor, buffer.data(), capacity + 1)
                                               : readv(descriptor, fragments.data(), 2);
    if (size > static_cast<ssize_t>(capacity)) {
        errno = EMSGSIZE;
        return -1;
    }
    return size;
#else
    // Host-provided descriptors can implement scalar reads without scatter/gather support.
    return read(descriptor, buffer.data(), buffer.size());
#endif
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
 * @brief Expose the borrowed descriptor for readiness-driven I/O.
 * @param write Direction to watch.
 * @return Descriptor for both directions.
 */
std::intptr_t PosixDevice::GetReadinessSource(bool write) const noexcept {
    static_cast<void>(write);
    return descriptor_.Get();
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
                                         : ReceiveTun(descriptor_.Get(), buffer);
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
        const auto size = packet_socket_ ? send(
                                               descriptor_.Get(),
                                               reinterpret_cast<const char*>(packet.data()),
                                               packet.size(),
                                               kSendFlags)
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
 * @brief Receive several Linux datagrams with one syscall, preserving per-datagram errors.
 * @param slots Distinct buffers in packet order.
 * @param deadline Maximum wait for readable messages.
 * @return Number of messages consumed or an error when nothing was read.
 */
Result<std::size_t> PosixDevice::ReadPackets(
    std::span<PacketReadSlot> slots,
    Common::Deadline          deadline) noexcept {
#if defined(XOS_NET_PROXY_HAVE_MMSG)
    if (packet_socket_ && slots.size() > 1 && slots.size() <= kMaximumPacketBatchSize) {
        using CountResult = Result<std::size_t>;
        std::array<iovec, kMaximumPacketBatchSize>   buffers;
        std::array<mmsghdr, kMaximumPacketBatchSize> messages;
        for (std::size_t index = 0; index < slots.size(); ++index) {
            buffers[index]  = {slots[index].buffer_.data(), slots[index].buffer_.size()};
            messages[index] = {};
            messages[index].msg_hdr.msg_iov    = &buffers[index];
            messages[index].msg_hdr.msg_iovlen = 1;
        }
        for (;;) {
            const int count = recvmmsg(
                descriptor_.Get(),
                messages.data(),
                static_cast<unsigned>(slots.size()),
                MSG_DONTWAIT,
                nullptr);
            if (count > 0) {
                const auto received = static_cast<std::size_t>(count);
                for (std::size_t index = 0; index < received; ++index) {
                    auto&       slot    = slots[index];
                    const auto& message = messages[index];
                    slot.size_          = message.msg_len;
                    if ((message.msg_hdr.msg_flags & MSG_TRUNC) != 0) {
                        slot.error_ = std::make_error_code(std::errc::message_size);
                    } else if (message.msg_len == 0) {
                        slot.error_ = std::make_error_code(std::errc::not_connected);
                    } else {
                        slot.error_.clear();
                    }
                }
                return CountResult::Success(received);
            }

            const int error = count == 0 ? EAGAIN : errno;
            if (error == ENOSYS) {
                break;
            }
            if (error != EAGAIN && error != EWOULDBLOCK && error != EINTR) {
                return CountResult::Failure(std::error_code(error, std::generic_category()));
            }
            if (deadline.IsExpired()) {
                return CountResult::Failure(std::make_error_code(std::errc::timed_out));
            }
            if (const auto wait = Wait(descriptor_.Get(), POLLIN, deadline); wait) {
                return CountResult::Failure(wait);
            }
        }
    }
#endif
    return PacketDevice::ReadPackets(slots, deadline);
}

/**
 * @brief Submit Linux datagrams with one syscall and report the confirmed prefix.
 * @param packets Borrowed packet views already validated by VirtualNetwork.
 * @param deadline Maximum wait for space if no packet was accepted.
 * @return Confirmed datagram count and any known error.
 */
PacketWriteResult PosixDevice::WritePackets(
    std::span<const PacketView> packets,
    Common::Deadline            deadline) noexcept {
#if defined(XOS_NET_PROXY_HAVE_MMSG)
    if (packet_socket_ && packets.size() > 1 && packets.size() <= kMaximumPacketBatchSize) {
        std::array<iovec, kMaximumPacketBatchSize>   buffers;
        std::array<mmsghdr, kMaximumPacketBatchSize> messages;
        for (std::size_t index = 0; index < packets.size(); ++index) {
            const auto packet = packets[index];
            // The send syscall borrows the memory as read-only through a mutable C pointer.
            buffers[index]  = {const_cast<std::byte*>(packet.data()), packet.size()};
            messages[index] = {};
            messages[index].msg_hdr.msg_iov    = &buffers[index];
            messages[index].msg_hdr.msg_iovlen = 1;
        }
        for (;;) {
            const int count = sendmmsg(
                descriptor_.Get(),
                messages.data(),
                static_cast<unsigned>(packets.size()),
                kSendFlags | MSG_DONTWAIT);
            if (count > 0) {
                const auto sent = static_cast<std::size_t>(count);
                // A positive result only confirms the prefix. The kernel may omit a later error.
                return {sent, {}};
            }

            const int error = count == 0 ? EAGAIN : errno;
            if (error == ENOSYS) {
                break;
            }
            if (error != EAGAIN && error != EWOULDBLOCK && error != EINTR) {
                return {0, std::error_code(error, std::generic_category())};
            }
            if (deadline.IsExpired()) {
                return {0, std::make_error_code(std::errc::timed_out)};
            }
            if (const auto wait = Wait(descriptor_.Get(), POLLOUT, deadline); wait) {
                return {0, wait};
            }
        }
    }
#endif
    return PacketDevice::WritePackets(packets, deadline);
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
        /* Some POSIX socket headers only provide datagram and stream sockets. */
#if defined(SOCK_SEQPACKET)
        const bool sequenced = type == SOCK_SEQPACKET;
#else
        constexpr bool sequenced = false;
#endif
        if (type != SOCK_DGRAM && !sequenced) {
            return DeviceResult::Failure(std::make_error_code(std::errc::wrong_protocol_type));
        }
        // Set a socket-local option on platforms without a per-send SIGPIPE flag.
#if !defined(MSG_NOSIGNAL) && defined(SO_NOSIGPIPE)
        const int noSignal = 1;
        if (setsockopt(descriptor, SOL_SOCKET, SO_NOSIGPIPE, &noSignal, sizeof(noSignal)) == -1) {
            return DeviceResult::Failure(std::error_code(errno, std::generic_category()));
        }
#elif !defined(MSG_NOSIGNAL)
        if (sequenced) {
            return DeviceResult::Failure(std::make_error_code(std::errc::operation_not_supported));
        }
#endif
    } else {
        if (!S_ISCHR(metadata.st_mode)) {
            return DeviceResult::Failure(std::make_error_code(std::errc::wrong_protocol_type));
        }
#if defined(XOS_NET_PROXY_HAVE_MMSG)
        // TUNGETIFF identifies TUN versus TAP and exposes virtio framing. It also reports
        // IFF_NOFILTER, which aliases IFF_NO_PI, so the caller must configure packet-info mode.
        ifreq interface{};
        if (ioctl(descriptor, TUNGETIFF, &interface) == -1) {
            const auto error = errno;
            return DeviceResult::Failure(
                error == ENOTTY ? std::make_error_code(std::errc::wrong_protocol_type)
                                : std::error_code(error, std::generic_category()));
        }
        constexpr int mode = TUN_TYPE_MASK | IFF_VNET_HDR | IFF_DETACH_QUEUE;
        if ((interface.ifr_flags & mode) != IFF_TUN) {
            return DeviceResult::Failure(std::make_error_code(std::errc::wrong_protocol_type));
        }
#endif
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
