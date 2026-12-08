/**
 * @file socket.cc
 * @brief Local UDP demultiplexing and access-checked POSIX socket operations.
 */

#include "process/pipe.h"

#include "net/socket.h"

#include "abi/poll.h"

#include "net/dhcp.h"
#include "net/datagram.h"
#include "net/socket-address.h"
#include "net/tcp-socket.h"

namespace XOS::MiniOS::Detail {
namespace {

using namespace Abi;

// At most sixteen globally live UDP sockets, each with four bounded ingress packets.
constexpr unsigned kSockets = 16;
constexpr unsigned kPackets = 4;

/**
 * @brief One process-owned descriptor and its bounded receive queue.
 */
struct Socket : OpenDescription {
    /**
     * @brief Bound address and port, initially zero.
     */
    Endpoint local_;
    /**
     * @brief Oldest pending datagram index.
     */
    unsigned head_;
    /**
     * @brief Number of queued datagrams.
     */
    unsigned count_;
    /**
     * @brief Device-independent UDP payloads.
     */
    Datagram packets_[kPackets];
};

constinit Socket   g_sockets[kSockets]{};
constinit uint16_t g_ephemeral = 49152;

/**
 * @brief Checks wildcard-aware ownership of a local address.
 * @param endpoint Candidate bind address.
 * @return True when another live socket overlaps the endpoint.
 */
bool InUse(Endpoint endpoint) noexcept {
    for (const Socket& socket : g_sockets) {
        if (socket.references_ != 0 && socket.local_.port_ == endpoint.port_ &&
            (socket.local_.address_ == 0 || endpoint.address_ == 0 ||
             socket.local_.address_ == endpoint.address_)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Allocates an unoccupied ephemeral UDP port.
 * @return Port number or zero on exhaustion.
 */
uint16_t AllocatePort() noexcept {
    for (unsigned attempt = 0; attempt <= kSockets; ++attempt) {
        const uint16_t candidate = g_ephemeral++;
        if (g_ephemeral < 49152) {
            g_ephemeral = 49152;
        }
        if (!InUse({0, candidate})) {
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
    if (args[0] != kInet || (args[1] & ~kSocketCreationFlags) != kDatagram ||
        (args[2] != 0 && args[2] != Abi::kUdp)) {
        return -kUnsupported;
    }

    for (Socket& socket : g_sockets) {
        if (socket.references_ == 0) {
            const unsigned status                 = kReadWrite | (args[1] & kOpenNonblock);
            static_cast<OpenDescription&>(socket) = {DescriptorKind::SOCKET, 0, nullptr, status};
            const int fd                          = ClaimDescriptor(
                process, socket, (args[1] & kOpenCloseOnExec) != 0 ? kCloseOnExec : 0);
            if (fd < 0) {
                return -kFileLimit;
            }
            socket.local_ = {};
            socket.head_  = 0;
            socket.count_ = 0;
            return fd;
        }
    }
    return -kFileLimit;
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
    const int error = ReadEndpoint(process.space_, args[1], args[2], local);
    if (error != 0) {
        return error;
    }
    if (socket.local_.port_ != 0) {
        return -kInvalid;
    }
    if (!IsBindable(local.address_)) {
        return -kAddressUnavailable;
    }
    if (local.port_ == 0) {
        local.port_ = AllocatePort();
    }
    if (local.port_ == 0 || local.port_ == kDhcpClientPort || InUse(local)) {
        return -kAddressInUse;
    }
    socket.local_ = local;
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
    const int error = ReadEndpoint(process.space_, args[4], args[5], target);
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
        socket.local_.port_ = AllocatePort();
        if (socket.local_.port_ == 0) {
            return -kAddressInUse;
        }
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
    if (socket.count_ == 0) {
        return (flags & kDontWait) != 0 || (socket.status_ & kOpenNonblock) != 0 ? -kAgain
                                                                                 : kWaitForIo;
    }

    const Datagram& packet = socket.packets_[socket.head_];
    const size_t    copied = packet.length_ < args[2] ? packet.length_ : args[2];
    if (!process.space_.Allows(args[1], copied, MemoryAccess::READ_WRITE) ||
        (call == Syscall::RECVFROM &&
         !WriteEndpoint(process.space_, packet.source_, args[4], args[5])) ||
        !process.space_.Write(args[1], packet.bytes_, copied)) {
        return -kFault;
    }
    socket.head_ = (socket.head_ + 1) % kPackets;
    --socket.count_;
    return static_cast<int>(copied);
}

}  // namespace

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
    size_t         length) noexcept {
    if (destination.port_ == 0 || length > kUdpPayload) {
        return false;
    }
    for (Socket& socket : g_sockets) {
        if (socket.references_ == 0 || socket.local_.port_ != destination.port_ ||
            (socket.local_.address_ != 0 && socket.local_.address_ != destination.address_) ||
            socket.count_ == kPackets) {
            continue;
        }
        Datagram& packet = socket.packets_[(socket.head_ + socket.count_) % kPackets];
        packet.source_   = source;
        packet.length_   = length;
        for (size_t index = 0; index < length; ++index) {
            packet.bytes_[index] = payload[index];
        }
        ++socket.count_;
        return true;
    }
    return false;
}

/**
 * @brief Resolves process-local socket descriptors and calls the corresponding handler.
 * @param process Caller and its address space.
 * @param call Socket operation.
 * @param args Saved syscall arguments.
 * @return Signed ABI result.
 */
int64_t DispatchSocket(Process& process, Syscall call, const uint64_t* args) noexcept {
    if ((call == Syscall::SOCKET && (args[1] & ~kSocketCreationFlags) == kStream) ||
        (call != Syscall::SOCKET && GetDescriptor(process, args[0]) == DescriptorKind::STREAM)) {
        return DispatchTcpSocket(process, call, args);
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
    case Syscall::READ:
    case Syscall::RECV:
    case Syscall::RECVFROM: return Receive(*socket, process, call, args);
    case Syscall::WRITE:
    case Syscall::SEND:     return -kDestinationRequired;
    case Syscall::GETSOCKNAME:
        return ReadSocketName(process.space_, socket->local_, args[1], args[2]);
    case Syscall::GETPEERNAME: return -kNotConnected;
    case Syscall::GETSOCKOPT:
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
    return kPollWriteMask | (socket.count_ != 0 ? kPollReadMask : 0);
}

}  // namespace XOS::MiniOS::Detail
