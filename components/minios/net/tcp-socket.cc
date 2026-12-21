/**
 * @file tcp-socket.cc
 * @brief TCP file descriptors and checked POSIX stream operations.
 */

#include "net/tcp-socket.h"

#include "abi/poll.h"
#include "kernel/frame-allocator.h"
#include "net/socket-address.h"
#include "net/internet-message.h"
#include "net/socket.h"
#include "net/tcp-segment.h"
#include "net/tcp.h"
#include "process/pipe.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

/**
 * @brief Process-local file descriptor referencing a single TCP transport connection.
 */
struct StreamDescriptor : SocketDescription {
    /**
     * @brief Owned TCP control block.
     */
    TcpStream* tcp_;
};

constinit KernelObjectPool<StreamDescriptor> g_descriptors;

/**
 * @brief Releases the transport after its last descriptor closes.
 * @param description Stream file description with no remaining references.
 */
void ReleaseStream(OpenDescription& description) noexcept {
    auto& handle = static_cast<StreamDescriptor&>(description);
    if (handle.tcp_) {
        CloseTcp(*handle.tcp_);
    }
    g_descriptors.Destroy(handle);
}

/**
 * @brief Opens a blank TCP stream and reserves the lowest file descriptor.
 * @param process Owning process.
 * @param args Socket protocol and type arguments.
 * @return File descriptor or a negative error.
 */
int OpenStream(Process& process, const uint64_t* args) noexcept {
    if ((args[0] != kInet && args[0] != kInet6) || (args[2] != 0 && args[2] != kTcp)) {
        return -kUnsupported;
    }
    StreamDescriptor* descriptor = g_descriptors.Create();
    if (descriptor == nullptr) {
        return -kNoMemory;
    }

    const unsigned status                      = kReadWrite | (args[1] & kOpenNonblock);
    static_cast<OpenDescription&>(*descriptor) = {DescriptorKind::STREAM, 0, ReleaseStream, status};
    const int fd = ClaimDescriptor(process, *descriptor, InheritanceFlags(args[1]));
    if (fd < 0) {
        g_descriptors.Destroy(*descriptor);
        return fd;
    }
    TcpStream* stream = OpenTcp(args[0] == kInet6);
    if (stream == nullptr) {
        process.descriptors_.Reset(fd);
        return -kNoMemory;
    }

    descriptor->tcp_ = stream;
    return fd;
}

/**
 * @brief Checks the borrowed sockaddr before binding or connecting the stream.
 * @param process Caller and its user address space.
 * @param stream Caller-owned stream.
 * @param args Syscall argument registers.
 * @param connect True for a remote destination, false for a local bind.
 * @param nonblocking True to report a pending connection to user space.
 * @return Zero, the internal wait marker, or a negative error.
 */
int AddressOperation(
    Process&        process,
    TcpStream&      stream,
    const uint64_t* args,
    bool            connect,
    bool            nonblocking) noexcept {
    Endpoint  address{};
    const int status = ReadEndpoint(
        process.space_, args[1], args[2], address, GetTcpLocal(stream).ipv6_, !connect);
    if (status != 0) {
        return status;
    }
    if (!connect) {
        return BindTcp(stream, address);
    }

    const int result = ConnectTcp(stream, address, nonblocking);
    return result == -kInProgress && !nonblocking ? kWaitForIo : result;
}

/**
 * @brief Gives a pending connection a descriptor after validating the peer-address output.
 * @param process Caller and future child descriptor owner.
 * @param listener Listening stream.
 * @param args Accept arguments, including the optional peer address.
 * @param nonblocking True to return EAGAIN when no child is ready.
 * @param flags Requested status and inheritance flags for the new descriptor.
 * @return Accepted descriptor, wait marker or negative error.
 */
int Accept(
    Process&        process,
    TcpStream&      listener,
    const uint64_t* args,
    bool            nonblocking,
    uint64_t        flags) noexcept {
    if (flags & ~kSocketCreationFlags) {
        return -kInvalid;
    }
    TcpStream* child  = nullptr;
    const int  status = PeekTcpAccept(listener, child);
    if (status != 0) {
        return status == -kAgain && !nonblocking ? kWaitForIo : status;
    }
    StreamDescriptor* descriptor = g_descriptors.Create();
    if (descriptor == nullptr) {
        return -kNoMemory;
    }
    static_cast<OpenDescription&>(*descriptor) = {
        DescriptorKind::STREAM,
        0,
        ReleaseStream,
        static_cast<unsigned>(kReadWrite | (flags & kOpenNonblock))};
    const int fd = ClaimDescriptor(process, *descriptor, InheritanceFlags(flags));
    if (fd < 0) {
        g_descriptors.Destroy(*descriptor);
        return fd;
    }
    if (!WriteEndpoint(process.space_, GetTcpPeer(*child), args[1], args[2])) {
        process.descriptors_.Reset(fd);
        return -kFault;
    }

    const auto& source = static_cast<const StreamDescriptor&>(*process.descriptors_[args[0]].Get());
    descriptor->receive_timeout_ = source.receive_timeout_;
    descriptor->send_timeout_    = source.send_timeout_;
    AdoptTcp(*child);
    descriptor->tcp_ = child;
    return fd;
}

/**
 * @brief Copies writable stream bytes from checked caller memory.
 * @param process Caller and user memory owner.
 * @param stream Connected stream.
 * @param args Write or send arguments.
 * @param flags Applicable send flags.
 * @return Number of staged bytes, wait marker or a negated error.
 */
int Send(
    Process&               process,
    TcpStream&             stream,
    const uint64_t*        args,
    uint64_t               flags,
    const InternetMessage* message = nullptr) noexcept {
    if ((flags & ~static_cast<uint64_t>(kDontWait | kNoSignal)) != 0) {
        return -kUnsupported;
    }

    const int count = TcpSendSpace(stream, args[2]);
    if (count <= 0) {
        return count == -kAgain && (flags & kDontWait) == 0 ? kWaitForIo : count;
    }
    uint8_t buffer[kTcpMss];
    if (message ? !message->Gather(process.space_, buffer, count)
                : !process.space_.Read(buffer, args[1], count)) {
        return -kFault;
    }
    WriteTcp(stream, buffer, count);
    return count;
}

/**
 * @brief Reads and consumes only the validated portion of the receive stream.
 * @param process Caller and output buffer owner.
 * @param stream Connected stream.
 * @param args Read or recv arguments.
 * @param flags Applicable receive flags.
 * @return Bytes received, EOF, wait marker or negative error.
 */
int Receive(
    Process&         process,
    TcpStream&       stream,
    const uint64_t*  args,
    uint64_t         flags,
    InternetMessage* message  = nullptr,
    size_t*          progress = nullptr,
    bool             source   = false) noexcept {
    if ((flags & ~static_cast<uint64_t>(kDontWait | kPeek | kWaitAll)) != 0) {
        return -kUnsupported;
    }

    const size_t offset = progress ? *progress : 0;
    if (offset > args[2] || offset > UINTPTR_MAX - args[1]) {
        return -kFault;
    }

    const size_t remaining = args[2] - offset;

    /*
     * One full receive window allows PEEK to span multiple TCP segments.
     */
    uint8_t      buffer[kPageSize];
    const size_t limit = remaining < sizeof(buffer) ? remaining : sizeof(buffer);
    const int    count = TcpReceiveSize(stream, limit);
    if (count < 0) {
        return count == -kAgain && (flags & kDontWait) == 0 ? kWaitForIo : count;
    }

    const size_t bytes = static_cast<size_t>(count);
    const bool   more  = progress && !(flags & kDontWait) && bytes && bytes < remaining;
    if (more && (flags & kPeek) && bytes < limit &&
        !(TcpEvents(stream, kPollReadMask) & (kPollPeerClosed | kPollError | kPollHangup))) {
        return kWaitForIo;
    }
    if (source && !offset && !WriteEndpoint(process.space_, GetTcpPeer(stream), args[4], args[5])) {
        return -kFault;
    }
    if (message && offset) {
        message->vectors_.Skip(message->header_.msg_iovlen, offset);
    }
    PeekTcp(stream, buffer, bytes);
    if (message ? !message->Deliver(process.space_, buffer, bytes, nullptr)
                : bytes && !process.space_.Write(args[1] + offset, buffer, bytes)) {
        return -kFault;
    }
    if (bytes && !(flags & kPeek)) {
        ConsumeTcp(stream, bytes);
        if (more) {
            *progress += bytes;
            return kWaitForIo;
        }
    }
    return count;
}

/**
 * @brief Sets SO_REUSEADDR from a validated integer option.
 * @param process Caller with the option value in user memory.
 * @param stream Caller-owned stream.
 * @param args Socket option arguments.
 * @return Zero or a negative ABI error.
 */
int SetOption(Process& process, TcpStream& stream, const uint64_t* args) noexcept {
    if (args[1] != kSocketLevel || args[2] != kReuseAddress) {
        return -kNoProtocolOption;
    }
    int enabled;
    if (args[4] < sizeof(enabled)) {
        return -kInvalid;
    }
    if (!process.space_.Read(&enabled, args[3], sizeof(enabled))) {
        return -kFault;
    }
    SetTcpReuseAddress(stream, enabled != 0);
    return 0;
}

/**
 * @brief Reads an integer socket option and consumes SO_ERROR only after a successful copy.
 * @param process Caller and output memory owner.
 * @param stream Valid TCP stream.
 * @param args Socket option level, identifier and output locations.
 * @return Zero or a negative ABI error.
 */
int GetOption(Process& process, TcpStream& stream, const uint64_t* args) noexcept {
    if (args[1] != kSocketLevel) {
        return -kNoProtocolOption;
    }

    int value;
    switch (args[2]) {
    case kSocketDomain:      value = GetTcpLocal(stream).ipv6_ ? kInet6 : kInet; break;
    case kSocketProtocol:    value = kTcp; break;
    case kAcceptConnections: value = IsTcpListener(stream); break;
    case kSocketError:       value = PendingTcpError(stream); break;
    case kSocketType:        value = kStream; break;
    case kReuseAddress:      value = TcpReuseAddress(stream) ? 1 : 0; break;
    default:                 return -kNoProtocolOption;
    }
    const int result = WriteSocketOption(process.space_, value, args[3], args[4]);
    if (result == 0 && args[2] == kSocketError) {
        ClearTcpError(stream);
    }
    return result;
}

}  // namespace

/**
 * @brief Resolves and dispatches supported stream operations.
 * @param process Calling process.
 * @param call Socket or file-descriptor syscall.
 * @param args Saved argument registers.
 * @param progress Optional cumulative byte count for a blocking stream receive.
 * @return Signed syscall result.
 */
int64_t
DispatchTcpSocket(Process& process, Syscall call, const uint64_t* args, size_t* progress) noexcept {
    if (call == Syscall::SOCKET) {
        return OpenStream(process, args);
    }
    if (GetDescriptor(process, args[0]) != DescriptorKind::STREAM) {
        return -kBadDescriptor;
    }

    auto*          descriptor = static_cast<StreamDescriptor*>(process.descriptors_[args[0]].Get());
    TcpStream&     stream     = *descriptor->tcp_;
    const bool     nonblocking = (descriptor->status_ & kOpenNonblock) != 0;
    const uint64_t ioFlags     = nonblocking ? kDontWait : 0;
    switch (call) {
    case Syscall::BIND:    return AddressOperation(process, stream, args, false, nonblocking);
    case Syscall::CONNECT: return AddressOperation(process, stream, args, true, nonblocking);
    case Syscall::LISTEN:  return ListenTcp(stream, static_cast<int>(args[1]));
    case Syscall::ACCEPT:
    case Syscall::ACCEPT4:
        return Accept(process, stream, args, nonblocking, call == Syscall::ACCEPT4 ? args[3] : 0);
    case Syscall::SENDMSG:
    case Syscall::RECVMSG: {
        const bool      reading = call == Syscall::RECVMSG;
        InternetMessage message;
        if (int error = message.Import(process.space_, args[1], reading)) {
            return error;
        }

        const uint64_t request[] = {args[0], 0, message.length_};
        const auto     flags     = args[2] | ioFlags;
        return reading ? Receive(process, stream, request, flags, &message, progress)
                       : Send(process, stream, request, flags, &message);
    }
    case Syscall::WRITE: return Send(process, stream, args, ioFlags);
    case Syscall::SEND:  return Send(process, stream, args, args[3] | ioFlags);
    case Syscall::READ:  return Receive(process, stream, args, ioFlags);
    case Syscall::RECV:
    case Syscall::RECVFROM:
        return Receive(
            process, stream, args, args[3] | ioFlags, nullptr, progress, call == Syscall::RECVFROM);
    case Syscall::SETSOCKOPT: return SetOption(process, stream, args);
    case Syscall::GETSOCKOPT: return GetOption(process, stream, args);
    case Syscall::GETSOCKNAME:
        return ReadSocketName(process.space_, GetTcpLocal(stream), args[1], args[2]);
    case Syscall::GETPEERNAME:
        return HasTcpPeer(stream)
                   ? ReadSocketName(process.space_, GetTcpPeer(stream), args[1], args[2])
                   : -kNotConnected;
    case Syscall::SHUTDOWN: return ShutdownTcp(stream, args[1]);
    default:                return -kUnsupported;
    }
}

/**
 * @brief Borrows the TCP stream to inspect its event state.
 * @param description Valid open TCP description.
 * @param requested Requested event bits.
 * @return Currently observable readiness and terminal events.
 */
uint16_t TcpSocketEvents(OpenDescription& description, uint16_t requested) noexcept {
    return TcpEvents(*static_cast<StreamDescriptor&>(description).tcp_, requested);
}

size_t TcpAvailable(OpenDescription& file, bool read) noexcept {
    auto&     stream = *static_cast<StreamDescriptor&>(file).tcp_;
    const int count  = read ? TcpReceiveSize(stream, SIZE_MAX) : TcpSendSpace(stream, SIZE_MAX);
    if (read && count == -kNotConnected) {
        TcpStream* child;
        return PeekTcpAccept(stream, child) == 0 ? 1 : 0;
    }

    return count > 0 ? count : 0;
}

}  // namespace XOS::MiniOS::Detail
