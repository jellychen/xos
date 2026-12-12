/**
 * @file socket.cc
 * @brief Local UDP demultiplexing and access-checked POSIX socket operations.
 */

#include "net/local-socket.h"
#include "process/pipe.h"

#include "net/socket.h"
#include "net/wire.h"
#include "process/io-wait.h"
#include "process/epoll.h"

#include "abi/poll.h"
#include "kernel/frame-allocator.h"

#include "net/dhcp.h"
#include "net/datagram.h"
#include "net/socket-address.h"
#include "net/tcp-socket.h"

namespace XOS::MiniOS::Detail {
namespace {

using namespace Abi;

// Port buckets hold bound sockets only. Queue storage follows actual ingress.
constexpr unsigned kPortBuckets    = 128;
constexpr unsigned kFirstEphemeral = 49152;
// A slab holds two full datagrams. Even an empty payload consumes one slot.
constexpr int kPacketCharge = kPageSize / 2;
constinit int g_receiveDefault = 4 * kPacketCharge;
constinit int g_receiveMaximum = 1024 * 1024;

/**
 * @brief One process-owned descriptor and its bounded receive queue.
 */
struct Socket : OpenDescription {
    /**
     * @brief Bound address and port, initially zero.
     */
    Endpoint local_;
    /** @brief IPv6 local transport uses its own namespace and accepts only :: and ::1. */
    bool ipv6_;
    /** @brief Shared byte budget and current packet charges, including empty datagrams. */
    int       budget_;
    int       used_;
    Datagram* head_;
    Datagram* tail_;
    /** @brief Next socket in the same port bucket. */
    Socket* next_;
    /** @brief Incoming link, null until explicitly or implicitly bound. */
    Socket** link_;
};

constinit KernelObjectPool<Socket>   g_sockets;
constinit KernelObjectPool<Datagram> g_packets;
constinit Socket*                    g_ports[kPortBuckets]{};
constinit uint16_t                   g_ephemeral = kFirstEphemeral;

/** @brief Returns the first overlapping binding, respecting wildcard addresses. */
Socket* Lookup(Endpoint endpoint, bool ipv6) noexcept {
    for (Socket* it = g_ports[endpoint.port_ % kPortBuckets]; it; it = it->next_) {
        if (it->ipv6_ == ipv6 && it->local_.port_ == endpoint.port_ &&
            (!it->local_.address_ || !endpoint.address_ ||
             it->local_.address_ == endpoint.address_)) {
            return it;
        }
    }
    return nullptr;
}

/** @brief Registers a validated exclusive binding on explicit bind or first send. */
void Register(Socket& socket, Endpoint local) noexcept {
    Socket*& head = g_ports[local.port_ % kPortBuckets];
    socket.local_ = local;
    socket.next_  = head;
    socket.link_  = &head;
    if (head) {
        head->link_ = &socket.next_;
    }
    head = &socket;
}

/** @brief Discards the oldest datagram after successful delivery or final close. */
void Pop(Socket& socket) noexcept {
    Datagram* packet = socket.head_;
    socket.head_     = packet->next_;
    if (!socket.head_) {
        socket.tail_ = nullptr;
    }
    socket.used_ -= kPacketCharge;
    g_packets.Destroy(*packet);
}

/** @brief Drops the port reservation and all unread payloads on last close. */
void ReleaseSocket(OpenDescription& description) noexcept {
    auto& socket = static_cast<Socket&>(description);
    if (socket.link_) {
        *socket.link_ = socket.next_;
        if (socket.next_) {
            socket.next_->link_ = socket.link_;
        }
    }
    while (socket.head_) {
        Pop(socket);
    }
    g_sockets.Destroy(socket);
}

/**
 * @brief Allocates an unoccupied ephemeral UDP port.
 * @return Port number or zero on exhaustion.
 */
uint16_t AllocatePort(bool ipv6) noexcept {
    for (unsigned attempt = 0; attempt <= UINT16_MAX - kFirstEphemeral; ++attempt) {
        const uint16_t candidate = g_ephemeral++;
        if (g_ephemeral < kFirstEphemeral) {
            g_ephemeral = kFirstEphemeral;
        }
        if (!Lookup({0, candidate}, ipv6)) {
            return candidate;
        }
    }
    return 0;
}

/**
 * @brief Creates one UDP descriptor with a fresh queue.
 * @param process Requesting process and descriptor table.
 * @param args Socket domain, type and protocol registers.
 * @return Caller-local descriptor or negated error.
 */
int Open(Process& process, const uint64_t* args) noexcept {
    if ((args[0] != kInet && args[0] != kInet6) || (args[1] & ~kSocketCreationFlags) != kDatagram ||
        (args[2] != 0 && args[2] != Abi::kUdp)) {
        return -kUnsupported;
    }

    Socket* socket = g_sockets.Create();
    if (!socket) {
        return -kNoMemory;
    }
    socket->budget_  = g_receiveDefault;
    socket->ipv6_    = args[0] == kInet6;
    socket->kind_    = DescriptorKind::SOCKET;
    socket->release_ = ReleaseSocket;
    socket->status_  = kReadWrite | (args[1] & kOpenNonblock);
    const int fd =
        ClaimDescriptor(process, *socket, (args[1] & kOpenCloseOnExec) != 0 ? kCloseOnExec : 0);
    if (fd < 0) {
        g_sockets.Destroy(*socket);
    }
    return fd;
}

/**
 * @brief Decodes the full 128-bit address before selecting an IPv6 local route.
 * @details Only wildcard and loopback are representable by this local transport.
 * Other addresses must never fall through to the IPv4 routing table.
 */
int ReadUdpAddress(
    const Socket&       socket,
    const AddressSpace& space,
    uintptr_t           pointer,
    size_t              length,
    Endpoint&           endpoint,
    bool                binding) noexcept {
    if (!socket.ipv6_) {
        return ReadEndpoint(space, pointer, length, endpoint);
    }
    uint8_t bytes[28];
    if (length < sizeof(bytes)) {
        return -kInvalid;
    }
    if (!space.Read(bytes, pointer, sizeof(bytes))) {
        return -kFault;
    }
    if (bytes[0] != kInet6 || bytes[1]) {
        return -kUnsupported;
    }
    bool local = bytes[23] <= 1;
    for (unsigned i = 8; i < 23; ++i) {
        local &= bytes[i] == 0;
    }
    if (!local) {
        return binding ? -kAddressUnavailable : -kNetworkUnreachable;
    }
    endpoint = {binding ? static_cast<uint32_t>(bytes[23]) : 1u, ReadBe16(bytes + 2)};
    return 0;
}

/** @brief Copies a possibly truncated sockaddr while reporting the full ABI byte length. */
bool WriteUdpAddress(
    const Socket& socket,
    AddressSpace& space,
    Endpoint      endpoint,
    uintptr_t     name,
    uintptr_t     length) noexcept {
    if (!name || !socket.ipv6_) {
        return WriteEndpoint(space, endpoint, name, length);
    }
    uint8_t bytes[28]{};
    bytes[0] = kInet6;
    WriteBe16(bytes + 2, endpoint.port_);
    bytes[23]             = endpoint.address_ ? 1 : 0;
    const uint32_t actual = sizeof(bytes);
    uint32_t       capacity;
    if (!space.Read(&capacity, length, sizeof(capacity))) {
        return false;
    }
    const size_t count = capacity < actual ? capacity : actual;
    return space.PrepareWrite(name, count) && space.PrepareWrite(length, sizeof(actual)) &&
           space.WriteDirect(name, bytes, count) &&
           space.WriteDirect(length, &actual, sizeof(actual));
}

/**
 * @brief Binds a socket to a supported local IPv4 address.
 * @param socket Socket owned by the caller.
 * @param process Source of the user sockaddr.
 * @param args Saved bind arguments.
 * @return Zero or negated error.
 */
int Bind(Socket& socket, const Process& process, const uint64_t* args) noexcept {
    Endpoint  local{};
    const int error = ReadUdpAddress(socket, process.space_, args[1], args[2], local, true);
    if (error != 0) {
        return error;
    }
    if (socket.local_.port_ != 0) {
        return -kInvalid;
    }
    if (!socket.ipv6_ && !IsBindable(local.address_)) {
        return -kAddressUnavailable;
    }
    if (local.port_ == 0) {
        local.port_ = AllocatePort(socket.ipv6_);
    }
    if (local.port_ == 0 || (!socket.ipv6_ && local.port_ == kDhcpClientPort) ||
        Lookup(local, socket.ipv6_)) {
        return -kAddressInUse;
    }
    Register(socket, local);
    return 0;
}

/**
 * @brief Validates sendto arguments and transmits a datagram.
 * @param socket Socket owned by the calling process.
 * @param process Address space owning the user input.
 * @param args Saved sendto arguments.
 * @return Number of bytes sent or negated error.
 */
int Send(Socket& socket, const Process& process, const uint64_t* args) noexcept {
    if ((args[3] & ~static_cast<uint64_t>(kDontWait)) != 0) {
        return -kUnsupported;
    }
    if (args[2] > kUdpPayload) {
        return -kMessageSize;
    }
    Endpoint  target{};
    const int error = ReadUdpAddress(socket, process.space_, args[4], args[5], target, false);
    if (error != 0) {
        return error;
    }
    if (target.port_ == 0 || target.address_ == 0) {
        return -kInvalid;
    }
    uint8_t payload[kUdpPayload];
    if (!process.space_.Read(payload, args[1], args[2])) {
        return -kFault;
    }
    if (socket.local_.port_ == 0) {
        const uint16_t port = AllocatePort(socket.ipv6_);
        if (!port) {
            return -kAddressInUse;
        }
        Register(socket, {0, port});
    }
    if (socket.ipv6_) {
        if (DeliverDatagram({1, socket.local_.port_}, target, payload, args[2], true)) {
            WakeIo();
        }
        return static_cast<int>(args[2]);
    }
    return SendDatagram(socket.local_, target, payload, args[2]);
}

/**
 * @brief Receives one packet, waiting on an empty queue unless MSG_DONTWAIT was requested.
 * @param socket Socket receiving the packet.
 * @param process Caller owning the destination memory.
 * @param call Read, recv or recvfrom.
 * @param args Saved arguments for the requested operation.
 * @return Received byte count, a semantic error or kWaitForIo.
 */
int Receive(Socket& socket, Process& process, Syscall call, const uint64_t* args) noexcept {
    const uint64_t flags = call == Syscall::READ ? 0 : args[3];
    if ((flags & ~static_cast<uint64_t>(kDontWait)) != 0) {
        return -kUnsupported;
    }
    if (!socket.head_) {
        return (flags & kDontWait) != 0 || (socket.status_ & kOpenNonblock) != 0 ? -kAgain
                                                                                 : kWaitForIo;
    }

    const Datagram& packet = *socket.head_;
    const size_t    copied = packet.length_ < args[2] ? packet.length_ : args[2];
    if (!process.space_.PrepareWrite(args[1], copied) ||
        (call == Syscall::RECVFROM &&
         !WriteUdpAddress(socket, process.space_, packet.source_, args[4], args[5])) ||
        !process.space_.WriteDirect(args[1], packet.bytes_, copied)) {
        return -kFault;
    }
    Pop(socket);
    NotifyReadiness(socket, 0);
    return static_cast<int>(copied);
}

}  // namespace

/**
 * @brief Commits one dequeue only after scattering the complete requested prefix.
 * @param process User destination owner.
 * @param description Validated datagram socket.
 * @param vectors Stable destination snapshot.
 * @param entries Vector count.
 * @param length Aggregate user capacity.
 * @return Bytes delivered, error or I/O wait marker.
 */
int ReadDatagram(
    Process&         process,
    OpenDescription& description,
    const IoVectors& vectors,
    unsigned         entries,
    size_t           length) noexcept {
    auto& socket = static_cast<Socket&>(description);
    if (!socket.head_) {
        return (socket.status_ & kOpenNonblock) ? -kAgain : kWaitForIo;
    }
    const Datagram& packet = *socket.head_;
    const size_t    copied = packet.length_ < length ? packet.length_ : length;
    if (!ScatterInput(process.space_, vectors, entries, packet.bytes_, copied)) {
        return -kFault;
    }
    Pop(socket);
    NotifyReadiness(socket, 0);
    return static_cast<int>(copied);
}

/**
 * @brief Delivers one datagram to the matching port/address pair.
 * @param source Sender endpoint.
 * @param destination Destination endpoint.
 * @param payload Borrowed data.
 * @param length Number of payload bytes.
 * @return True when a socket had room for the datagram.
 */
bool DeliverDatagram(
    Endpoint       source,
    Endpoint       destination,
    const uint8_t* payload,
    size_t         length,
    bool           ipv6) noexcept {
    if (destination.port_ == 0 || length > kUdpPayload) {
        return false;
    }
    Socket* socket = Lookup(destination, ipv6);
    if (!socket || socket->used_ > socket->budget_ - kPacketCharge) {
        return false;
    }
    Datagram* packet = g_packets.Create();
    if (!packet) {
        return false;
    }
    packet->source_ = source;
    packet->length_ = length;
    for (size_t index = 0; index < length; ++index) {
        packet->bytes_[index] = payload[index];
    }
    if (socket->tail_) {
        socket->tail_->next_ = packet;
    } else {
        socket->head_ = packet;
    }
    socket->tail_ = packet;
    socket->used_ += kPacketCharge;
    NotifyReadiness(*socket, kPollReadMask);
    return true;
}

/**
 * @brief Resolves process-local socket descriptors and calls the corresponding handler.
 * @param process Caller and its address space.
 * @param call Socket operation.
 * @param args Saved syscall arguments.
 * @return Signed ABI result.
 */
int64_t DispatchSocket(Process& process, Syscall call, const uint64_t* args) noexcept {
    if (call == Syscall::SOCKET && args[0] == kUnix) {
        return OpenLocalSocket(process, args);
    }
    if (call != Syscall::SOCKET && GetDescriptor(process, args[0]) == DescriptorKind::LOCAL_SOCKET) {
        return DispatchLocalSocket(process, *process.descriptors_[args[0]].Get(), call, args);
    }
    if ((call == Syscall::SOCKET && (args[1] & ~kSocketCreationFlags) == kStream) ||
        (call != Syscall::SOCKET && GetDescriptor(process, args[0]) == DescriptorKind::STREAM)) {
        const int64_t result = DispatchTcpSocket(process, call, args);
        if (call != Syscall::SOCKET) {
            auto& file = *process.descriptors_[args[0]].Get();
            if (file.Watched()) {
                NotifyReadiness(file, 0);
            }
        }
        return result;
    }
    if (call == Syscall::SOCKET) {
        return Open(process, args);
    }
    if (GetDescriptor(process, args[0]) != DescriptorKind::SOCKET) {
        return -kBadDescriptor;
    }
    auto* socket = static_cast<Socket*>(process.descriptors_[args[0]].Get());
    switch (call) {
    case Syscall::BIND:     return Bind(*socket, process, args);
    case Syscall::SENDTO:   return Send(*socket, process, args);
    case Syscall::SENDFILETO: {
        if (socket->ipv6_) {
            return -kUnsupported;
        }
        if (!args[3] || args[3] > 1024) {
            return -kMessageSize;
        }
        Endpoint target{};
        if (const int error = ReadUdpAddress(*socket, process.space_, args[4], args[5],
                                             target, false)) {
            return error;
        }
        if (!target.address_ || !target.port_) {
            return -kInvalid;
        }
        if (!socket->local_.port_) {
            const uint16_t port = AllocatePort(false);
            if (!port) {
                return -kAddressInUse;
            }
            Register(*socket, {0, port});
        }
        return SendFileDatagram(process, socket->local_, target, args[1], args[2], args[3]);
    }
    case Syscall::READ:
    case Syscall::RECV:
    case Syscall::RECVFROM: return Receive(*socket, process, call, args);
    case Syscall::WRITE:
    case Syscall::SEND:     return -kDestinationRequired;
    case Syscall::GETSOCKNAME:
        return args[1] && WriteUdpAddress(*socket, process.space_, socket->local_, args[1], args[2])
                   ? 0
                   : -kFault;
    case Syscall::GETPEERNAME: return -kNotConnected;
    case Syscall::SETSOCKOPT: {
        if (args[1] != kSocketLevel || args[2] != kReceiveBuffer) {
            return -kNoProtocolOption;
        }
        int bytes;
        if (args[4] < sizeof(bytes)) {
            return -kInvalid;
        }
        if (!process.space_.Read(&bytes, args[3], sizeof(bytes))) {
            return -kFault;
        }
        if (bytes < 0) {
            return -kInvalid;
        }
        // Reserve the same allowance for overhead as for payload. Reducing
        // the budget stops new arrivals without discarding queued datagrams.
        bytes = 2 * (bytes < g_receiveMaximum ? bytes : g_receiveMaximum);
        socket->budget_ = bytes < kPacketCharge ? kPacketCharge : bytes;
        return 0;
    }
    case Syscall::GETSOCKOPT:
        if (args[1] == kSocketLevel && args[2] == kReceiveBuffer) {
            return WriteSocketOption(process.space_, socket->budget_, args[3], args[4]);
        }
        if (args[1] == kSocketLevel && (args[2] == kSocketType || args[2] == kSocketError)) {
            return WriteSocketOption(
                process.space_, args[2] == kSocketType ? kDatagram : 0, args[3], args[4]);
        }
        return -kNoProtocolOption;
    default: return -kUnsupported;
    }
}

/**
 * @brief Reports socket readiness without dequeuing pending input.
 * @param description Valid shared socket description.
 * @param requested Requested readiness bits.
 * @return Readiness of the datagram queue or TCP control block.
 */
uint16_t SocketEvents(OpenDescription& description, uint16_t requested) noexcept {
    if (description.kind_ == DescriptorKind::STREAM) {
        return TcpSocketEvents(description, requested);
    }
    const auto& socket = static_cast<const Socket&>(description);
    return kPollWriteMask | (socket.head_ ? kPollReadMask : 0);
}

int ConfigureReceiveBuffers(
    AddressSpace& space, const char* name, const uint64_t* args) noexcept {
    const auto matches = [name](const char* key) {
        const char* cursor = name;
        while (*key && *cursor == *key) {
            ++cursor;
            ++key;
        }
        return *cursor == *key;
    };
    const bool maximum = matches("net.core.rmem_max");
    if (!maximum && !matches("net.core.rmem_default")) {
        return -kNoEntry;
    }
    int& setting = maximum ? g_receiveMaximum : g_receiveDefault;
    int  value   = setting;
    if ((args[1] && !args[2]) || args[4] != (args[3] ? sizeof(value) : 0)) {
        return -kInvalid;
    }
    if (args[3]) {
        if (!space.Read(&value, args[3], sizeof(value))) {
            return -kFault;
        }
        const int minimum = maximum ? g_receiveDefault : kPacketCharge;
        const int limit   = maximum ? INT32_MAX / 2 : g_receiveMaximum;
        if (value < minimum || value > limit) {
            return -kInvalid;
        }
    }
    // Commit only after returning the previous value. A short buffer or a
    // failed user copy must leave the global setting unchanged.
    if (args[2]) {
        size_t capacity = 0;
        if (args[1] && !space.Read(&capacity, args[2], sizeof(capacity))) {
            return -kFault;
        }
        const size_t required = sizeof(setting);
        if (!space.Write(args[2], &required, sizeof(required))) {
            return -kFault;
        }
        if (args[1] && capacity < required) {
            return -kNoMemory;
        }
        if (args[1] && !space.Write(args[1], &setting, required)) {
            return -kFault;
        }
    }
    setting = value;
    return 0;
}

size_t DatagramLength(const OpenDescription& file) noexcept {
    const auto& socket = static_cast<const Socket&>(file);
    return socket.head_ ? socket.head_->length_ : 0;
}

}  // namespace XOS::MiniOS::Detail
