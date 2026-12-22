/**
 * @file transport.cc
 * @brief Multicast group setup and bounded I/O for Winsock and POSIX.
 */

#if defined(__APPLE__) && !defined(__APPLE_USE_RFC_3542) && !defined(__APPLE_USE_RFC_2292)
#define __APPLE_USE_RFC_3542
#endif

#include "transport.h"
#include "io-wakeup.h"
#include "network-error.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <system_error>
#include <utility>

#ifndef XOS_LANHELLO_WINSOCK
#include <arpa/inet.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#endif

namespace XOS::LanHello::Detail {
namespace {

/**
 * @brief mDNS port, packet size allowance, and receive budget per ready socket.
 */
constexpr unsigned    kPort         = 5353;
constexpr std::size_t kPacketLimit  = 9000;
constexpr unsigned    kReceiveBatch = 8;

#ifdef XOS_LANHELLO_WINSOCK
using AddressLength  = int;

/**
 * @brief Keeps Winsock initialized for all of this module's sockets.
 */
class Winsock final {
public:

    /**
     * @brief Acquire a reference to Winsock 2.2.
     * @throws std::system_error If Winsock cannot initialize.
     */
    Winsock() {
        WSADATA    data{};
        const auto status = WSAStartup(MAKEWORD(2, 2), &data);
        if (status != 0) {
            throw std::system_error(NetworkError(status), "LanHello: WSAStartup");
        }
    }

    /**
     * @brief Release the Winsock reference.
     */
    ~Winsock() {
        WSACleanup();
    }
};
#else
using PollDescriptor = pollfd;
using AddressLength  = socklen_t;
#endif

/**
 * @brief Retrieve the error from the last operation on this thread.
 * @return Translated socket error.
 */
std::error_code SocketError() noexcept {
#ifdef XOS_LANHELLO_WINSOCK
    return NetworkError(WSAGetLastError());
#else
    return NetworkError(errno);
#endif
}

/**
 * @brief Close a native UDP handle if it was acquired.
 * @param handle Socket handle or the invalid sentinel.
 */
void Close(SocketHandle handle) noexcept {
    if (handle != kInvalidSocket) {
#ifdef XOS_LANHELLO_WINSOCK
        closesocket(handle);
#else
        close(handle);
#endif
    }
}

/**
 * @brief Set a native socket option using platform-specific length and pointer conventions.
 * @param handle Open socket.
 * @param level Protocol level.
 * @param name Socket option name.
 * @param value Native option value.
 * @return True if the kernel accepted the option.
 */
template <typename T>
bool SetOption(SocketHandle handle, int level, int name, const T& value) noexcept {
    return setsockopt(handle, level, name, reinterpret_cast<const char*>(&value), sizeof(value)) ==
           0;
}

/**
 * @brief Bind a socket to the wildcard address on the mDNS port.
 * @param handle Configured socket.
 * @param family AF_INET or AF_INET6.
 * @return True if bind succeeded.
 */
bool Bind(SocketHandle handle, int family) noexcept {
    if (family == AF_INET) {
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port   = htons(kPort);
        return bind(handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0;
    }
    sockaddr_in6 address{};
    address.sin6_family = AF_INET6;
    address.sin6_port   = htons(kPort);
    return bind(handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0;
}

/**
 * @brief Configure a reusable nonblocking mDNS socket and bind it.
 * @param handle Open UDP socket.
 * @param family AF_INET or AF_INET6.
 * @return True if required options and bind succeeded.
 */
bool Configure(SocketHandle handle, int family) noexcept {
    if (!SetOption(handle, SOL_SOCKET, SO_REUSEADDR, 1)) {
        return false;
    }
#if defined(SO_REUSEPORT) && !defined(XOS_LANHELLO_WINSOCK)
    // Some stacks also need SO_REUSEPORT to coexist with their system responder.
    // A kernel without that optional setting can still share multicast through SO_REUSEADDR.
    SetOption(handle, SOL_SOCKET, SO_REUSEPORT, 1);
#endif
#ifdef XOS_LANHELLO_WINSOCK
    u_long nonblocking = 1;
    if (ioctlsocket(handle, FIONBIO, &nonblocking) != 0) {
        return false;
    }
#else
    if (fcntl(handle, F_SETFL, O_NONBLOCK) < 0 || fcntl(handle, F_SETFD, FD_CLOEXEC) < 0) {
        return false;
    }
#endif
    if (family == AF_INET) {
        // POSIX requires byte values for these two IPv4 multicast options on BSD.
#ifdef XOS_LANHELLO_WINSOCK
        using MulticastOption = DWORD;
#else
        using MulticastOption = unsigned char;
#endif
        if (!SetOption(handle, IPPROTO_IP, IP_MULTICAST_TTL, MulticastOption{255}) ||
            !SetOption(handle, IPPROTO_IP, IP_MULTICAST_LOOP, MulticastOption{1})) {
            return false;
        }
#ifdef IP_MULTICAST_ALL
        // Linux otherwise delivers packets for groups joined by unrelated processes.
        SetOption(handle, IPPROTO_IP, IP_MULTICAST_ALL, 0);
#endif
    } else if (
        !SetOption(handle, IPPROTO_IPV6, IPV6_V6ONLY, 1) ||
        !SetOption(handle, IPPROTO_IPV6, IPV6_MULTICAST_HOPS, 255) ||
        !SetOption(handle, IPPROTO_IPV6, IPV6_MULTICAST_LOOP, 1)) {
        return false;
    }
    return Bind(handle, family);
}

/**
 * @brief Construct the IPv6 link-local mDNS multicast address.
 * @return Address ff02::fb in network byte order.
 */
in6_addr Group6() noexcept {
    in6_addr address{};
    address.s6_addr[0]  = 0xff;
    address.s6_addr[1]  = 0x02;
    address.s6_addr[15] = 0xfb;
    return address;
}

/**
 * @brief Send an entire datagram to a numeric endpoint.
 * @param handle Configured UDP socket.
 * @param destination Destination address.
 * @param packet Complete DNS message.
 * @return True if the datagram was sent.
 */
template <typename T>
bool SendTo(SocketHandle handle, const T& destination, std::string_view packet) noexcept {
    return sendto(
               handle,
               packet.data(),
               static_cast<int>(packet.size()),
               0,
               reinterpret_cast<const sockaddr*>(&destination),
               sizeof(destination)) == static_cast<int>(packet.size());
}

}  // namespace

#ifdef XOS_LANHELLO_WINSOCK
/**
 * @brief Initialize Winsock for both multicast and reactor notification sockets.
 * @throws std::system_error If the platform library cannot start.
 */
void EnsureWinsock() {
    static const Winsock kWinsock;
}
#endif

/**
 * @brief Initialize all usable address families independently.
 * @param interfaces Snapshot of eligible links.
 * @return One socket per family that could join at least one link.
 * @throws std::system_error If no IPv4 or IPv6 link is available.
 */
std::vector<Transport> Transport::Open(const std::vector<Interface>& interfaces) {
    std::vector<Transport> sockets;
    static_cast<void>(Restore(sockets, interfaces));
    return sockets;
}

/**
 * @brief Retry missing sockets and memberships while retaining all existing memberships.
 * @param sockets Sockets associated with this interface inventory.
 * @param interfaces Expected local interface addresses.
 * @return True if any link was added.
 * @throws std::system_error If no usable multicast socket remains.
 */
bool Transport::Restore(std::vector<Transport>& sockets, const std::vector<Interface>& interfaces) {
    std::error_code error;
    bool            restored = false;
    for (const auto family : {AF_INET, AF_INET6}) {
        const auto belongs = [family](const Interface& link) {
            return link.address_.ss_family == family;
        };
        if (std::none_of(interfaces.begin(), interfaces.end(), belongs)) {
            continue;
        }
        const auto join = [&](Transport& socket) {
            for (const auto& link : interfaces) {
                if (!belongs(link) ||
                    std::any_of(
                        socket.interfaces_.begin(),
                        socket.interfaces_.end(),
                        [&](const Interface& joined) { return joined.index_ == link.index_; })) {
                    continue;
                }
                if (const auto status = socket.Join(link)) {
                    RecordNetworkFailure(error, status);
                } else {
                    restored = true;
                }
            }
        };
        const auto alive =
            std::find_if(sockets.begin(), sockets.end(), [&](const Transport& socket) {
                return belongs(socket.interfaces_.front());
            });
        if (alive != sockets.end()) {
            join(*alive);
            continue;
        }
        try {
            Transport socket(family);
            join(socket);
            if (!socket.interfaces_.empty()) {
                sockets.push_back(std::move(socket));
            }
        } catch (const std::system_error& failure) {
            RecordNetworkFailure(error, failure.code());
        }
    }
    if (sockets.empty()) {
        throw std::system_error(
            error ? error : std::make_error_code(std::errc::network_unreachable),
            "LanHello: no usable multicast interface");
    }
    return restored;
}

/**
 * @brief Poll for and deliver datagrams, retiring only the sockets that fail.
 * @param sockets Up to one active socket per family. Faulted sockets are removed.
 * @param wait Maximum time to wait in milliseconds, or -1 for no timeout.
 * @param receive Consumer of each datagram, its scope and source address bytes.
 * @param wake Channel for concurrent submissions or cancellation.
 * @return Last socket error from this pass, or zero.
 * @throws std::system_error If polling itself fails other than on interruption.
 */
std::error_code Transport::Receive(
    std::vector<Transport>&                                                  sockets,
    std::chrono::milliseconds                                                wait,
    const std::function<void(std::string_view, unsigned, std::string_view)>& receive,
    const IoWakeup*                                                          wake) {
#ifdef XOS_LANHELLO_WINSOCK
    // The first handle is the auto-reset notification for submissions and shutdown.
    // Socket events are manual-reset and must be cleared by WSAEnumNetworkEvents.
    std::array<HANDLE, 3> handles{};
    DWORD count = 0;
    if (wake) {
        handles[count++] = wake->Handle();
    }
    for (const auto& socket : sockets) {
        handles[count++] = socket.readable_.get();
    }
    const auto timeout = wait.count() < 0 ? INFINITE
        : static_cast<DWORD>(std::min<std::int64_t>(wait.count(), INFINITE - 1));
    if (!count) {
        Sleep(timeout);
        return {};
    }
    const auto ready = WaitForMultipleObjects(count, handles.data(), FALSE, timeout);
    if (ready == WAIT_FAILED) {
        throw std::system_error(
            static_cast<int>(GetLastError()), std::system_category(), "LanHello: socket wait");
    }
    if (ready == WAIT_TIMEOUT) {
        return {};
    }
#else
    std::array<PollDescriptor, 3> descriptors{};
    for (std::size_t i = 0; i < sockets.size(); ++i) {
        descriptors[i].fd     = sockets[i].handle_;
        descriptors[i].events = POLLIN;
    }
    auto descriptorCount = sockets.size();
    if (wake) {
        descriptors[descriptorCount].fd     = wake->Handle();
        descriptors[descriptorCount].events = POLLIN;
        ++descriptorCount;
    }
    const auto ready = poll(
        descriptors.data(), static_cast<nfds_t>(descriptorCount), static_cast<int>(wait.count()));
    if (ready < 0) {
        const auto error = SocketError();
        if (error.value() == EINTR) {
            return {};
        }
        throw std::system_error(error, "LanHello: poll");
    }

    if (wake) {
        const auto events = descriptors[sockets.size()].revents;
        if ((events & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
            throw std::runtime_error("LanHello: reactor wake channel failed");
        }
        if ((events & POLLIN) != 0) {
            wake->Drain();
        }
    }

#endif
    // A fault on one descriptor must not prevent delivery from the other family in this pass.
    std::error_code error;
    for (std::size_t i = 0; i < sockets.size(); ++i) {
#ifdef XOS_LANHELLO_WINSOCK
        WSANETWORKEVENTS events{};
        std::error_code failure;
        if (WSAEnumNetworkEvents(sockets[i].handle_, sockets[i].readable_.get(), &events)) {
            failure = SocketError();
        } else if (events.lNetworkEvents & FD_READ) {
            const auto code = events.iErrorCode[FD_READ_BIT];
            failure = code && code != WSAECONNRESET ? NetworkError(code)
                                                    : sockets[i].ReadReady(POLLIN, receive);
        }
#else
        const auto failure = sockets[i].ReadReady(descriptors[i].revents, receive);
#endif
        if (failure) {
            RecordNetworkFailure(error, failure);
            Close(std::exchange(sockets[i].handle_, kInvalidSocket));
        }
    }
    if (error) {
        std::erase_if(
            sockets, [](const Transport& socket) { return socket.handle_ == kInvalidSocket; });
    }
    return error;
}

/**
 * @brief Process a single readiness event with a bounded amount of socket work.
 * @param events Flags returned by poll.
 * @param receive Consumer of the datagram, its scope and its source.
 * @return Empty for normal, transient, or discarded input. A terminal failure retires the socket.
 */
std::error_code Transport::ReadReady(
    short                                                                    events,
    const std::function<void(std::string_view, unsigned, std::string_view)>& receive) const {
    if ((events & POLLNVAL) != 0) {
        return std::make_error_code(std::errc::bad_file_descriptor);
    }
    if ((events & (POLLERR | POLLHUP)) != 0) {
        int           cause = 0;
        AddressLength size  = sizeof(cause);
        const auto    status =
            getsockopt(handle_, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&cause), &size);
        if (status != 0) {
            return SocketError();
        }
#ifdef XOS_LANHELLO_WINSOCK
        // An ICMP port-unreachable can surface as a reset on a working UDP socket.
        if (cause == WSAECONNRESET && (events & POLLHUP) == 0) {
            return {};
        }
#endif
        return cause != 0 ? NetworkError(cause) : std::make_error_code(std::errc::io_error);
    }
    if ((events & POLLIN) == 0) {
        return {};
    }
    std::array<char, kPacketLimit + 1> bytes;
    // Drain a burst without starving the other socket, deadlines, or cancellation.
    for (unsigned pass = 0; pass < kReceiveBatch; ++pass) {
        sockaddr_storage source{};
        unsigned         scope = 0;
        const auto       count = ReadDatagram(bytes, source, scope);
        if (count < 0) {
            const auto error = SocketError();
#ifdef XOS_LANHELLO_WINSOCK
            if (error.value() == WSAEWOULDBLOCK || error.value() == WSAEINTR ||
                error.value() == WSAEMSGSIZE || error.value() == WSAECONNRESET) {
#else
            if (error.value() == EAGAIN || error.value() == EWOULDBLOCK || error.value() == EINTR ||
                error.value() == EMSGSIZE) {
#endif
                return {};
            }
            return error;
        }

        if (count == 0 || count > static_cast<int>(kPacketLimit)) {
            continue;
        }
        if (source.ss_family != AF_INET && source.ss_family != AF_INET6) {
            continue;
        }
        const bool ipv6 = source.ss_family == AF_INET6;
        const auto port = ipv6 ? reinterpret_cast<const sockaddr_in6&>(source).sin6_port
                               : reinterpret_cast<const sockaddr_in&>(source).sin_port;
        if (port == htons(kPort)) {
            if (ipv6 && scope == 0) {
                // Older providers may only report a zone on the sender address.
                scope = reinterpret_cast<const sockaddr_in6&>(source).sin6_scope_id;
            }
            const auto* address =
                ipv6 ? static_cast<const void*>(
                           &reinterpret_cast<const sockaddr_in6&>(source).sin6_addr)
                     : static_cast<const void*>(
                           &reinterpret_cast<const sockaddr_in&>(source).sin_addr);
            receive(
                {bytes.data(), static_cast<std::size_t>(count)},
                scope,
                {static_cast<const char*>(address), ipv6 ? 16u : 4u});
        }
    }

    return {};
}

/**
 * @brief Transfer the native socket and its membership inventory.
 * @param other Socket owner to empty.
 */
Transport::Transport(Transport&& other) noexcept
    : handle_(std::exchange(other.handle_, kInvalidSocket)),
#ifdef XOS_LANHELLO_WINSOCK
      readable_(std::move(other.readable_)),
      receive_message_(other.receive_message_),
#else
      packet_info_(other.packet_info_),
#endif
      interfaces_(std::move(other.interfaces_)) {
}

/**
 * @brief Release the current socket and take ownership of another transport.
 * @param other Transport to empty.
 * @return This transport.
 */
Transport& Transport::operator=(Transport&& other) noexcept {
    if (this != &other) {
        Close(std::exchange(handle_, std::exchange(other.handle_, kInvalidSocket)));
#ifdef XOS_LANHELLO_WINSOCK
        readable_ = std::move(other.readable_);
        receive_message_ = other.receive_message_;
#else
        packet_info_ = other.packet_info_;
#endif
        interfaces_ = std::move(other.interfaces_);
    }
    return *this;
}

/**
 * @brief Close the socket when its owner goes away.
 */
Transport::~Transport() {
    Close(handle_);
}

/**
 * @brief Access the multicast interfaces associated with this socket.
 * @return Borrowed list of active memberships.
 */
const std::vector<Interface>& Transport::Interfaces() const noexcept {
    return interfaces_;
}

/**
 * @brief Route a datagram to the multicast group on the selected link.
 * @param link Interface joined on this socket.
 * @param packet Packet to send.
 * @return Zero on success or the socket error from selecting the link or sending.
 */
std::error_code Transport::Send(const Interface& link, std::string_view packet) const noexcept {
    if (link.address_.ss_family == AF_INET) {
        sockaddr_in group{};
        group.sin_family      = AF_INET;
        group.sin_port        = htons(kPort);
        group.sin_addr.s_addr = htonl(0xe00000fb);  // 224.0.0.251
        const auto& local     = reinterpret_cast<const sockaddr_in&>(link.address_);
        return SetOption(handle_, IPPROTO_IP, IP_MULTICAST_IF, local.sin_addr) &&
                       SendTo(handle_, group, packet)
                   ? std::error_code{}
                   : SocketError();
    }
    sockaddr_in6 group{};
    group.sin6_family   = AF_INET6;
    group.sin6_port     = htons(kPort);
    group.sin6_addr     = Group6();
    group.sin6_scope_id = link.index_;
    return SetOption(handle_, IPPROTO_IPV6, IPV6_MULTICAST_IF, link.index_) &&
                   SendTo(handle_, group, packet)
               ? std::error_code{}
               : SocketError();
}

/**
 * @brief Open and configure a shared UDP socket for one address family.
 * @param family AF_INET or AF_INET6.
 * @throws std::system_error If opening or configuring fails.
 */
Transport::Transport(int family) {
#ifdef XOS_LANHELLO_WINSOCK
    EnsureWinsock();
    handle_ = WSASocketW(family, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0, WSA_FLAG_NO_HANDLE_INHERIT);
#else
    handle_ = socket(family, SOCK_DGRAM, IPPROTO_UDP);
#endif
    if (handle_ == kInvalidSocket || !Configure(handle_, family)) {
        const auto error = SocketError();
        Close(handle_);
        throw std::system_error(error, "LanHello: configure mDNS socket");
    }

#ifdef XOS_LANHELLO_WINSOCK
    readable_.reset(WSACreateEvent());
    if (!readable_ || WSAEventSelect(handle_, readable_.get(), FD_READ) == SOCKET_ERROR) {
        const auto error = SocketError();
        Close(handle_);
        throw std::system_error(error, "LanHello: register socket event");
    }
#endif
    if (family == AF_INET6) {
#ifdef XOS_LANHELLO_WINSOCK
        if (SetOption(handle_, IPPROTO_IPV6, IPV6_PKTINFO, DWORD{1})) {
            GUID  extension = WSAID_WSARECVMSG;
            DWORD written   = 0;
            if (WSAIoctl(
                    handle_,
                    SIO_GET_EXTENSION_FUNCTION_POINTER,
                    &extension,
                    sizeof(extension),
                    &receive_message_,
                    sizeof(receive_message_),
                    &written,
                    nullptr,
                    nullptr) != 0) {
                receive_message_ = nullptr;
            }
        }
#elif defined(IPV6_RECVPKTINFO) && defined(IPV6_PKTINFO)
        packet_info_ = SetOption(handle_, IPPROTO_IPV6, IPV6_RECVPKTINFO, 1);
#endif
    }
}

/**
 * @brief Read one packet and use ancillary data to identify its IPv6 link.
 * @param buffer Datagram payload storage.
 * @param source Output socket address of the sender.
 * @param scope Output local interface index for an IPv6 packet, if available.
 * @return Number of payload bytes received, or a negative value with a native socket error.
 */
std::ptrdiff_t Transport::ReadDatagram(
    std::span<char>   buffer,
    sockaddr_storage& source,
    unsigned&         scope) const noexcept {
    // A global IPv6 source has no zone in sockaddr_in6. Link-local records in the
    // same response still need the local receiving interface index.
#ifdef XOS_LANHELLO_WINSOCK
    if (receive_message_) {
        alignas(WSACMSGHDR) std::array<char, WSA_CMSG_SPACE(sizeof(IN6_PKTINFO))> control;
        WSABUF payload{static_cast<ULONG>(buffer.size()), buffer.data()};
        WSAMSG message{};
        message.name          = reinterpret_cast<sockaddr*>(&source);
        message.namelen       = sizeof(source);
        message.lpBuffers     = &payload;
        message.dwBufferCount = 1;
        message.Control       = {static_cast<ULONG>(control.size()), control.data()};
        DWORD count           = 0;
        if (receive_message_(handle_, &message, &count, nullptr, nullptr) != 0) {
            return -1;
        }
        // This socket requests only IPv6 packet information and reserves space for one message.
        const auto* item = WSA_CMSG_FIRSTHDR(&message);
        if (item && item->cmsg_level == IPPROTO_IPV6 && item->cmsg_type == IPV6_PKTINFO &&
            item->cmsg_len >= WSA_CMSG_LEN(sizeof(IN6_PKTINFO))) {
            IN6_PKTINFO info{};
            std::memcpy(&info, WSA_CMSG_DATA(item), sizeof(info));
            scope = info.ipi6_ifindex;
        }
        return count;
    }
#elif defined(IPV6_RECVPKTINFO) && defined(IPV6_PKTINFO)
    if (packet_info_) {
        alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(in6_pktinfo))> control;
        iovec  payload{buffer.data(), buffer.size()};
        msghdr message{};
        message.msg_name       = &source;
        message.msg_namelen    = sizeof(source);
        message.msg_iov        = &payload;
        message.msg_iovlen     = 1;
        message.msg_control    = control.data();
        message.msg_controllen = control.size();
        const auto count       = recvmsg(handle_, &message, 0);
        if (count < 0) {
            return count;
        }
        // NetBSD's CMSG_DATA expects the mutable header type returned by CMSG_FIRSTHDR.
        auto* item = CMSG_FIRSTHDR(&message);
        if (item && item->cmsg_level == IPPROTO_IPV6 && item->cmsg_type == IPV6_PKTINFO &&
            item->cmsg_len >= CMSG_LEN(sizeof(in6_pktinfo))) {
            in6_pktinfo info{};
            std::memcpy(&info, CMSG_DATA(item), sizeof(info));
            scope = info.ipi6_ifindex;
        }
        return count;
    }
#else
    static_cast<void>(scope);
#endif

    AddressLength size = sizeof(source);
    return recvfrom(
        handle_,
        buffer.data(),
        static_cast<int>(buffer.size()),
        0,
        reinterpret_cast<sockaddr*>(&source),
        &size);
}

/**
 * @brief Retain only interfaces for which the group join succeeds.
 * @param link Link to subscribe to.
 * @return Zero on success or the native group membership error.
 */
std::error_code Transport::Join(const Interface& link) {
    if (link.address_.ss_family == AF_INET) {
        ip_mreq request{};
        request.imr_multiaddr.s_addr = htonl(0xe00000fb);
        request.imr_interface        = reinterpret_cast<const sockaddr_in&>(link.address_).sin_addr;
        if (!SetOption(handle_, IPPROTO_IP, IP_ADD_MEMBERSHIP, request)) {
            return SocketError();
        }
    } else {
        ipv6_mreq request{};
        request.ipv6mr_multiaddr = Group6();
        request.ipv6mr_interface = link.index_;
        if (!SetOption(handle_, IPPROTO_IPV6, IPV6_JOIN_GROUP, request)) {
            return SocketError();
        }
    }
    interfaces_.push_back(link);
    return {};
}

}  // namespace XOS::LanHello::Detail
