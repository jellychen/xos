/**
 * @file socket-transport.cc
 * @brief Shared nonblocking Winsock and POSIX transport.
 */

#include "socket-transport.h"

#include <algorithm>
#include <array>
#include <cstring>

#if !defined(XOS_MEMBERLIST_WINSOCK)
#include <poll.h>
#endif

namespace XOS::Memberlist::Detail {

namespace {

// Upper bounds per poll and on concurrent incoming/outgoing stream descriptors.
constexpr std::size_t kBatch      = 64;
constexpr std::size_t kStreamCap  = 256;
constexpr int         kBufferSize = 65536;
constexpr std::size_t kQueueBytes = 64 * 1024 * 1024;

#if defined(MSG_NOSIGNAL)
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

/**
 * @brief Converts a portable endpoint into a socket address.
 * @param address Endpoint to encode.
 * @param familySize Set to sixteen to map IPv4 onto an IPv6 UDP socket.
 * @param storage Output socket address storage.
 * @return Number of bytes initialized, or zero for incompatible addresses.
 */
SocketLength ToNative(const Address& address, std::uint8_t familySize, sockaddr_storage& storage) {
    if (familySize == 4 && address.size_ == 4) {
        sockaddr_in native{};
        native.sin_family = AF_INET;
        native.sin_port   = htons(address.port_);
        std::memcpy(&native.sin_addr, address.ip_.data(), 4);
        std::memcpy(&storage, &native, sizeof(native));
        return sizeof(native);
    }
    if (familySize == 16 && (address.size_ == 16 || address.size_ == 4)) {
        sockaddr_in6 native{};
        native.sin6_family = AF_INET6;
        native.sin6_port   = htons(address.port_);
        auto* bytes        = reinterpret_cast<std::uint8_t*>(&native.sin6_addr);
        if (address.size_ == 4) {
            bytes[10] = 255;
            bytes[11] = 255;
            std::memcpy(bytes + 12, address.ip_.data(), 4);
        } else {
            std::memcpy(bytes, address.ip_.data(), 16);
        }
        std::memcpy(&storage, &native, sizeof(native));
        return sizeof(native);
    }
    return 0;
}

/**
 * @brief Converts a system endpoint into portable address fields.
 * @param address Native IPv4 or IPv6 socket address.
 * @return Normalized endpoint, or an unspecified family for other addresses.
 */
Address FromNative(const sockaddr* address) {
    Address output;
    if (address->sa_family == AF_INET) {
        const auto* native = reinterpret_cast<const sockaddr_in*>(address);
        output.size_       = 4;
        output.port_       = ntohs(native->sin_port);
        std::memcpy(output.ip_.data(), &native->sin_addr, 4);
    } else if (address->sa_family == AF_INET6) {
        const auto* native = reinterpret_cast<const sockaddr_in6*>(address);
        output.port_       = ntohs(native->sin6_port);
        if (IN6_IS_ADDR_V4MAPPED(&native->sin6_addr)) {
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(&native->sin6_addr);
            output.size_      = 4;
            std::memcpy(output.ip_.data(), bytes + 12, 4);
        } else {
            output.size_ = 16;
            std::memcpy(output.ip_.data(), &native->sin6_addr, 16);
        }
    }
    return output;
}

/**
 * @brief Queries the status of a socket reported writable or failed.
 * @param handle Connecting socket.
 * @return Zero on connection success, otherwise the socket error.
 */
std::error_code CheckConnect(SocketHandle handle) {
    int          error  = 0;
    SocketLength length = sizeof(error);
    if (getsockopt(handle, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length) != 0) {
        return SocketError();
    }
#if defined(XOS_MEMBERLIST_WINSOCK)
    return {error, std::system_category()};
#else
    return {error, std::generic_category()};
#endif
}

#if defined(XOS_MEMBERLIST_WINSOCK)
/**
 * @brief Native Windows readiness event.
 */
using Readiness = WSAPOLLFD;
#else
/**
 * @brief Native POSIX readiness event.
 */
using Readiness = pollfd;
#endif

/**
 * @brief Returns the readiness of a snapshot of native sockets.
 * @param readiness Socket handles and interests, updated with results.
 * @param timeout Milliseconds to wait; zero polls without blocking.
 * @return True if polling produced at least one ready descriptor.
 */
bool PollSockets(std::span<Readiness> readiness, int timeout = 0) {
#if defined(XOS_MEMBERLIST_WINSOCK)
    return WSAPoll(readiness.data(), static_cast<ULONG>(readiness.size()), timeout) > 0;
#else
    return poll(readiness.data(), static_cast<nfds_t>(readiness.size()), timeout) > 0;
#endif
}

/**
 * @brief Creates an unbound and nonblocking socket.
 * @param familySize Network address width in bytes.
 * @param type Native SOCK_DGRAM or SOCK_STREAM.
 * @return Owned socket, potentially invalid on failure.
 */
Socket OpenSocket(std::uint8_t familySize, int type) {
#if defined(XOS_MEMBERLIST_WINSOCK) && defined(WSA_FLAG_NO_HANDLE_INHERIT)
    Socket socketHandle(WSASocketW(
        familySize == 4 ? AF_INET : AF_INET6, type, 0, nullptr, 0,
        WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT));
#else
    Socket socketHandle(socket(familySize == 4 ? AF_INET : AF_INET6, type, 0));
#endif
    if (socketHandle.IsOpen() && !MakeNonBlocking(socketHandle.Get())) {
#if defined(XOS_MEMBERLIST_WINSOCK)
        const auto error = WSAGetLastError();
        socketHandle     = Socket{};
        WSASetLastError(error);
#else
        const auto error = errno;
        socketHandle     = Socket{};
        errno            = error;
#endif
    }
    return socketHandle;
}

/**
 * @brief Opens and binds a nonblocking native socket.
 * @param address Numeric bind endpoint.
 * @param type Native SOCK_DGRAM or SOCK_STREAM.
 * @param error Output socket failure.
 * @return Owned socket, or an empty handle on error.
 */
Socket BindSocket(const Address& address, int type, std::error_code& error) {
    sockaddr_storage storage{};
    const auto       length = ToNative(address, address.size_, storage);
    if (length == 0) {
        error = std::make_error_code(std::errc::address_family_not_supported);
        return Socket{};
    }
    auto socketHandle = OpenSocket(address.size_, type);
    if (!socketHandle.IsOpen()) {
        error = SocketError();
        return Socket{};
    }

    // Allow IPv4-mapped peers on a wildcard IPv6 listener when the OS supports it.
    if (address.size_ == 16) {
        const int ipv6Only = 0;
        setsockopt(
            socketHandle.Get(),
            IPPROTO_IPV6,
            IPV6_V6ONLY,
            reinterpret_cast<const char*>(&ipv6Only),
            sizeof(ipv6Only));
    }
#if defined(XOS_MEMBERLIST_WINSOCK)
    // Windows' SO_REUSEADDR permits unrelated processes to bind this address.
    const int exclusive = 1;
    if (setsockopt(
            socketHandle.Get(),
            SOL_SOCKET,
            SO_EXCLUSIVEADDRUSE,
            reinterpret_cast<const char*>(&exclusive),
            sizeof(exclusive)) != 0) {
        error = SocketError();
        return Socket{};
    }
#else
    if (type == SOCK_STREAM) {
        const int reuse = 1;
        setsockopt(socketHandle.Get(), SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    }
#endif
    if (bind(socketHandle.Get(), reinterpret_cast<const sockaddr*>(&storage), length) != 0) {
        error = SocketError();
        return Socket{};
    }
    return socketHandle;
}

/**
 * @brief Reads the effective address of a bound socket.
 * @param socketHandle Bound UDP or TCP socket.
 * @return Real bind address, including an assigned port.
 */
Address BoundAddress(const Socket& socketHandle) {
    sockaddr_storage storage{};
    SocketLength     length  = sizeof(storage);
    auto*            address = reinterpret_cast<sockaddr*>(&storage);
    if (getsockname(socketHandle.Get(), address, &length) != 0) {
        return {};
    }
    return FromNative(address);
}

}

/**
 * @brief Moves listeners and bind information into the transport.
 * @param udp Bound UDP socket.
 * @param tcp Bound TCP listener.
 * @param wake Bound loopback wake socket.
 * @param wakeAddress Loopback endpoint for wake notifications.
 * @param advertised Published numeric endpoint.
 * @param familySize UDP family width.
 * @param timeout Inbound TCP lifetime.
 */
SocketTransport::SocketTransport(
    Socket&&                  udp,
    Socket&&                  tcp,
    Socket&&                  wake,
    const Address&            wakeAddress,
    const Address&            advertised,
    std::uint8_t              familySize,
    std::chrono::milliseconds timeout)
    : udp_(std::move(udp)),
      tcp_(std::move(tcp)),
      wake_(std::move(wake)),
      wake_address_(wakeAddress),
      advertised_(advertised),
      family_size_(familySize),
      timeout_(timeout) {
}

/**
 * @brief Returns the endpoint this transport exposes to peers.
 * @return Effective advertised address.
 */
Address SocketTransport::LocalAddress() const {
    return advertised_;
}

/**
 * @brief Sends a datagram without waiting for socket writability.
 * @param destination Destination endpoint.
 * @param bytes UDP message.
 * @return Native error on failure.
 */
std::error_code SocketTransport::Send(
    const Address&                destination,
    std::span<const std::uint8_t> bytes) {
    sockaddr_storage storage{};
    const auto       length = ToNative(destination, family_size_, storage);
    if (length == 0) {
        return std::make_error_code(std::errc::address_family_not_supported);
    }
    if (bytes.size() > 65507) {
        return std::make_error_code(std::errc::message_size);
    }
    const auto sent = sendto(
        udp_.Get(),
        reinterpret_cast<const char*>(bytes.data()),
        static_cast<int>(bytes.size()),
        kSendFlags,
        reinterpret_cast<const sockaddr*>(&storage),
        length);
    return sent < 0 ? SocketError() : std::error_code{};
}

/**
 * @brief Starts a nonblocking connect and queues one complete initial frame.
 * @param destination Remote TCP endpoint.
 * @param bytes Serialized frame, transferred into the stream.
 * @param deadline Time to abandon the exchange.
 * @param error Immediate failure to allocate or connect the socket.
 * @return Stream ID, or zero if no stream was created.
 */
StreamId SocketTransport::Dial(
    const Address&    destination,
    Bytes&&           bytes,
    Clock::time_point deadline,
    std::error_code&  error) {
    // Reserve half the capacity for outgoing work, even when accepts are busy.
    if (streams_.size() >= kStreamCap || !CanQueue(bytes.size())) {
        error = std::make_error_code(std::errc::no_buffer_space);
        return 0;
    }
    if (bytes.empty()) {
        error = std::make_error_code(std::errc::invalid_argument);
        return 0;
    }
    sockaddr_storage storage{};
    const auto       length = ToNative(destination, destination.size_, storage);
    if (length == 0) {
        error = std::make_error_code(std::errc::address_family_not_supported);
        return 0;
    }
    auto socketHandle = OpenSocket(destination.size_, SOCK_STREAM);
    if (!socketHandle.IsOpen()) {
        error = SocketError();
        return 0;
    }
    const bool pending =
        connect(socketHandle.Get(), reinterpret_cast<const sockaddr*>(&storage), length) != 0;
    if (pending) {
        error = SocketError();
        if (!IsPending(error)) {
            return 0;
        }
    }
    error.clear();
    const auto stream = next_stream_++;
    streams_.emplace(
        stream,
        SocketStream{
            std::move(socketHandle), destination, std::move(bytes), 0, deadline, pending, false});
    return stream;
}

/**
 * @brief Queues an inbound stream reply and closes the stream after writing.
 * @param stream Transport identifier.
 * @param bytes Owned reply.
 * @return True if a response can be sent.
 */
bool SocketTransport::Reply(StreamId stream, Bytes&& bytes) {
    const auto connection = streams_.find(stream);
    if (connection == streams_.end() || !connection->second.outgoing_.empty() || bytes.empty() ||
        !CanQueue(bytes.size())) {
        return false;
    }
    connection->second.outgoing_          = std::move(bytes);
    connection->second.sent_              = 0;
    connection->second.close_after_write_ = true;
    return true;
}

/**
 * @brief Checks aggregate retained bytes before admitting a whole frame.
 * @param size Number of bytes in the proposed write.
 * @return True if it fits the connection pool's memory limit.
 */
bool SocketTransport::CanQueue(std::size_t size) const {
    for (const auto& [id, stream] : streams_) {
        size += stream.outgoing_.size();
    }
    return size <= kQueueBytes;
}

/**
 * @brief Removes a stream and releases its descriptor.
 * @param stream Transport identifier.
 */
void SocketTransport::Close(StreamId stream) {
    streams_.erase(stream);
}

/**
 * @brief Reads datagrams up to the per-poll work limit.
 * @param events Output events.
 */
void SocketTransport::ReceiveDatagrams(std::vector<Packet>& events) {
    std::array<std::uint8_t, kBufferSize> buffer;
    for (std::size_t index = 0; index < kBatch; ++index) {
        sockaddr_storage from{};
        SocketLength     length   = sizeof(from);
        const auto       received = recvfrom(
            udp_.Get(),
            reinterpret_cast<char*>(buffer.data()),
            buffer.size(),
            0,
            reinterpret_cast<sockaddr*>(&from),
            &length);
        if (received < 0) {
#if defined(XOS_MEMBERLIST_WINSOCK)
            // An ICMP error for a previous send must not delay other peers' queued datagrams.
            if (WSAGetLastError() == WSAECONNRESET) {
                continue;
            }
#endif
            break;
        }
        if (received != 0) {
            events.push_back(
                {PacketKind::DATAGRAM,
                 FromNative(reinterpret_cast<sockaddr*>(&from)),
                 0,
                 Bytes(buffer.begin(), buffer.begin() + received)});
        }
    }
}

/**
 * @brief Accepts TCP peers while leaving room for outbound exchanges.
 * @param now Current poll time.
 */
void SocketTransport::AcceptStreams(Clock::time_point now) {
    for (std::size_t index = 0; index < kBatch && streams_.size() < kStreamCap / 2; ++index) {
        sockaddr_storage from{};
        SocketLength     length = sizeof(from);
        Socket socketHandle(accept(tcp_.Get(), reinterpret_cast<sockaddr*>(&from), &length));
        if (!socketHandle.IsOpen()) {
            break;
        }
        if (MakeNonBlocking(socketHandle.Get())) {
            streams_.emplace(
                next_stream_++,
                SocketStream{
                    std::move(socketHandle),
                    FromNative(reinterpret_cast<sockaddr*>(&from)),
                    {},
                    0,
                    now + timeout_,
                    false,
                    false});
        }
    }
}

/**
 * @brief Advances handshakes, writes, reads and timeouts without blocking.
 * @param now Monotonic time.
 * @return Events generated during this iteration.
 */
std::vector<Packet> SocketTransport::Poll(Clock::time_point now) {
    std::vector<Packet>    events;
    std::vector<Readiness> readiness;
    std::vector<StreamId>  ids;

    // Snapshot existing streams before accepting new sockets.
    readiness.reserve(streams_.size() + 3);
    ids.reserve(streams_.size());
    readiness.push_back({udp_.Get(), POLLIN, 0});
    readiness.push_back({tcp_.Get(), POLLIN, 0});
    readiness.push_back({wake_.Get(), POLLIN, 0});
    for (const auto& [id, state] : streams_) {
        const auto flags =
            state.connecting_ || !state.outgoing_.empty() ? POLLIN | POLLOUT : POLLIN;
        readiness.push_back({state.socket_.Get(), static_cast<short>(flags), 0});
        ids.push_back(id);
    }
    if (PollSockets(readiness)) {
        if ((readiness[0].revents & (POLLIN | POLLERR)) != 0) {
            ReceiveDatagrams(events);
        }
        if ((readiness[1].revents & POLLIN) != 0) {
            AcceptStreams(now);
        }
        if ((readiness[2].revents & POLLIN) != 0) {
            // Coalesce signals from concurrent operations in a bounded drain.
            std::array<char, 16> ignored;
            for (std::size_t index = 0; index < kBatch; ++index) {
                if (recv(wake_.Get(), ignored.data(), ignored.size(), 0) <= 0) {
                    break;
                }
            }
        }
    }

    std::array<std::uint8_t, kBufferSize> buffer;
    for (std::size_t index = 0; index < ids.size(); ++index) {
        const auto id           = ids[index];
        const auto connection   = streams_.find(id);
        auto&      state        = connection->second;
        const auto socketHandle = state.socket_.Get();
        const auto flags        = readiness[index + 3].revents;

        const auto close = [&](const std::error_code& error) {
            events.push_back({PacketKind::CLOSED, state.remote_, id, {}, error});
            streams_.erase(connection);
        };
        if (now >= state.deadline_) {
            close(std::make_error_code(std::errc::timed_out));
            continue;
        }
        if ((flags & POLLNVAL) != 0) {
            close(std::make_error_code(std::errc::bad_file_descriptor));
            continue;
        }
        if (flags == 0) {
            continue;
        }
        if (state.connecting_) {
            if (const auto error = CheckConnect(socketHandle)) {
                close(error);
                continue;
            }
            state.connecting_ = false;
        }

        // Write when ready so the requester never waits on a blocking connect or send.
        if ((flags & POLLOUT) != 0 && !state.outgoing_.empty()) {
            const auto available =
                std::min<std::size_t>(state.outgoing_.size() - state.sent_, kBufferSize);
            const auto sent = send(
                socketHandle,
                reinterpret_cast<const char*>(state.outgoing_.data() + state.sent_),
                static_cast<int>(available),
                kSendFlags);
            if (sent < 0) {
                const auto error = SocketError();
                if (!IsPending(error)) {
                    close(error);
                    continue;
                }
            }
            if (sent > 0) {
                state.sent_ += static_cast<std::size_t>(sent);
            }
            if (state.sent_ == state.outgoing_.size()) {
                events.push_back({PacketKind::WRITTEN, state.remote_, id, {}});
                state.outgoing_ = {};
                state.sent_     = 0;
                if (state.close_after_write_) {
                    close({});
                    continue;
                }
            }
        }
        if ((flags & (POLLIN | POLLHUP | POLLERR)) == 0) {
            continue;
        }

        const auto received =
            recv(socketHandle, reinterpret_cast<char*>(buffer.data()), buffer.size(), 0);
        if (received == 0) {
            close({});
            continue;
        }
        if (received < 0) {
            const auto error = SocketError();
            if (!IsPending(error)) {
                close(error);
                continue;
            }
        }
        if (received > 0) {
            events.push_back(
                {PacketKind::DATA,
                 state.remote_,
                 id,
                 Bytes(buffer.begin(), buffer.begin() + received)});
        }
    }
    return events;
}

/**
 * @brief Lists current descriptors so the worker can wait across all native nodes.
 * @param handles Output socket interests.
 */
void SocketTransport::Collect(std::vector<WaitHandle>& handles) const {
    handles.emplace_back(static_cast<std::uintptr_t>(udp_.Get()), POLLIN);
    handles.emplace_back(static_cast<std::uintptr_t>(tcp_.Get()), POLLIN);
    handles.emplace_back(static_cast<std::uintptr_t>(wake_.Get()), POLLIN);
    for (const auto& [id, stream] : streams_) {
        const short flags =
            stream.connecting_ || !stream.outgoing_.empty() ? POLLIN | POLLOUT : POLLIN;
        handles.emplace_back(static_cast<std::uintptr_t>(stream.socket_.Get()), flags);
    }
}

/**
 * @brief Appends socket interests for a built-in transport.
 * @param transport Transport whose descriptor lifetimes are pinned.
 * @param handles Output readiness set.
 * @return True for a native socket transport.
 */
bool CollectWaitHandles(const Transport& transport, std::vector<WaitHandle>& handles) {
    const auto* native = dynamic_cast<const SocketTransport*>(&transport);
    if (native == nullptr) {
        return false;
    }
    native->Collect(handles);
    return true;
}

/**
 * @brief Waits across the combined readiness set for all live memberlist nodes.
 * @param handles Borrowed set of handles and interests.
 * @param timeout Maximum wait in milliseconds.
 */
void WaitForNetwork(std::span<const WaitHandle> handles, std::chrono::milliseconds timeout) {
    std::vector<Readiness> readiness;
    readiness.reserve(handles.size());
    for (const auto& [handle, events] : handles) {
        readiness.push_back({static_cast<SocketHandle>(handle), events, 0});
    }
    static_cast<void>(PollSockets(readiness, static_cast<int>(timeout.count())));
}

/**
 * @brief Interrupts the descriptor wait by writing one byte to its loopback socket.
 */
void SocketTransport::Wake() noexcept {
    sockaddr_storage storage{};
    const auto       length = ToNative(wake_address_, wake_address_.size_, storage);
    const char       byte   = 1;
    sendto(wake_.Get(), &byte, 1, kSendFlags, reinterpret_cast<const sockaddr*>(&storage), length);
}

}

namespace XOS::Memberlist {

/**
 * @brief Binds UDP and TCP to the same endpoint and determines the advertised endpoint.
 * @param bind Requested bind. Port zero is resolved by the TCP socket.
 * @param advertise Optional advertised IP or port override.
 * @param timeout Accepted stream deadline.
 * @param error Set on failure.
 * @return Native transport or null.
 */
std::unique_ptr<Transport> CreateNativeTransport(
    const Address&            bind,
    const Address&            advertise,
    std::chrono::milliseconds timeout,
    std::error_code&          error) {
    error = Detail::StartSockets();
    if (error) {
        return {};
    }

    // Another subsystem can own UDP on a TCP-assigned ephemeral port. Retry that race.
    for (unsigned attempt = 0; attempt < (bind.port_ == 0 ? 16U : 1U); ++attempt) {
        auto tcp = Detail::BindSocket(bind, SOCK_STREAM, error);
        if (!tcp.IsOpen()) {
            return {};
        }
        const auto bound = Detail::BoundAddress(tcp);
        if (bound.port_ == 0 || listen(tcp.Get(), SOMAXCONN) != 0) {
            error = Detail::SocketError();
            return {};
        }
        auto udp = Detail::BindSocket(bound, SOCK_DGRAM, error);
        if (!udp.IsOpen()) {
            continue;
        }

        auto published = bound;
        if (advertise.size_ != 0) {
            published = advertise;
        } else if (std::all_of(
                       bound.ip_.begin(), bound.ip_.end(), [](auto byte) { return byte == 0; })) {
            published = Detail::FindLocalAddress(bound.size_);
        }
        published.port_     = advertise.port_ != 0 ? advertise.port_ : bound.port_;
        const auto loopback = Address::Parse(bound.size_ == 4 ? "127.0.0.1" : "::1", 0);
        auto       wake     = Detail::BindSocket(loopback, SOCK_DGRAM, error);
        if (!wake.IsOpen()) {
            return {};
        }
        const auto wakeAddress = Detail::BoundAddress(wake);
        if (wakeAddress.port_ == 0) {
            error = Detail::SocketError();
            return {};
        }
        error.clear();
        return std::make_unique<Detail::SocketTransport>(
            std::move(udp),
            std::move(tcp),
            std::move(wake),
            wakeAddress,
            published,
            bound.size_,
            timeout);
    }
    return {};
}

/**
 * @brief Resolves DNS using the host's socket resolver.
 * @param host Numeric address or hostname.
 * @param port Desired endpoint port.
 * @param error Reports DNS or socket startup failure.
 * @return Distinct IPv4 and IPv6 endpoints.
 */
std::vector<Address> Resolve(std::string_view host, std::uint16_t port, std::error_code& error) {
    if (host.empty() || host.find('\0') != std::string_view::npos) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    // A numeric literal works even when DNS is unavailable.
    if (const auto address = Address::Parse(host, port); address.size_ != 0) {
        error.clear();
        return {address};
    }
    error = Detail::StartSockets();
    if (error) {
        return {};
    }

    const std::string hostname(host);
    addrinfo          hints{};
    hints.ai_family   = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* raw     = nullptr;
    if (getaddrinfo(hostname.c_str(), nullptr, &hints, &raw) != 0) {
        error = std::make_error_code(std::errc::host_unreachable);
        return {};
    }

    std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> resolved(raw, freeaddrinfo);
    std::vector<Address>                               results;
    for (const auto* item = raw; item != nullptr; item = item->ai_next) {
        auto address  = Detail::FromNative(item->ai_addr);
        address.port_ = port;
        if (address.size_ != 0 &&
            std::find(results.begin(), results.end(), address) == results.end()) {
            results.push_back(address);
        }
    }
    if (results.empty()) {
        error = std::make_error_code(std::errc::address_not_available);
    }
    return results;
}

}
