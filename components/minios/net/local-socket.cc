/**
 * @file local-socket.cc
 * @brief Page-backed local streams, datagrams, sequenced packets and pathname listeners.
 */

#include "net/local-socket.h"

#include "abi/poll.h"
#if defined(MINIOS_FOREGROUND_USER)
#include "kernel/ram-fs.h"
#include "kernel/page-pool.h"
#else
#include "fs/file-system.h"
#include "fs/node.h"
#include "process/epoll.h"
#include "process/io-wait.h"
#endif
#include "net/local-message.h"
#include "user/include/sys/un.h"
#include "net/socket.h"
#include "net/socket-options.h"
#include "process/pipe-buffer.h"
#include "process/pipe.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

/**
 * @brief Logical receive capacity. Aligned record lengths never straddle a page.
 */
constexpr size_t kCapacity = PipeBuffer::kDefault;
constexpr size_t kHeader   = sizeof(uint32_t);
constexpr size_t kMask     = kCapacity - 1;

/**
 * @brief One owned receive ring and a weak link broken on final peer close.
 */
struct LocalEndpoint : SocketDescription {
    /**
     * @brief Opposite endpoint while it has a descriptor, including aliases after fork.
     */
    LocalEndpoint* peer_;

    /**
     * @brief Pending connections are owned by their listener until accept succeeds.
     */
    LocalEndpoint* first_;

    /**
     * @brief Tail of the pending connection queue.
     */
    LocalEndpoint* last_;

    /**
     * @brief Next endpoint awaiting acceptance.
     */
    LocalEndpoint* next_;

    /**
     * @brief Number of connections waiting for acceptance.
     */
    unsigned pending_;

    /**
     * @brief Maximum pending connections admitted by the listener.
     */
    unsigned backlog_;

    /**
     * @brief Only the binding endpoint pins the inode, accepted names are snapshots.
     */
    unsigned inode_;

    /**
     * @brief Bound local address including its family.
     */
    sockaddr_un local_;

    /**
     * @brief Address of the connected peer.
     */
    sockaddr_un remote_;

    /**
     * @brief Valid bytes in the local address.
     */
    unsigned local_size_ = sizeof(sa_family_t);

    /**
     * @brief Valid bytes in the peer address.
     */
    unsigned remote_size_ = sizeof(sa_family_t);

    /**
     * @brief Whether a peer connection has been established.
     */
    bool connected_;

    /**
     * @brief Absolute byte cursor and ancillary records independent of ring wrap.
     */
    uint64_t sequence_;

    /**
     * @brief Descriptor transfers ordered by receive position.
     */
    LocalMessage rights_;

#if !defined(MINIOS_FOREGROUND_USER)
    /**
     * @brief Direct waiters managed by the per-resource scheduler.
     */
    WaitQueue waiters_;
#endif

    /**
     * @brief Storage for incoming payload and record framing.
     */
    PipeBuffer input_;

    /**
     * @brief First readable offset and occupied bytes, including record padding.
     */
    size_t head_;

    /**
     * @brief Bytes occupied in the input buffer including framing.
     */
    size_t used_;

    /**
     * @brief Socket type and independently closed directions.
     */
    unsigned type_;

    /**
     * @brief Whether further local reads have been shut down.
     */
    bool read_closed_;

    /**
     * @brief Whether further local writes have been shut down.
     */
    bool write_closed_;

    /**
     * @brief Checks for end of input once queued data is drained.
     * @return True if no more writes can arrive.
     */
    [[nodiscard]] bool Eof() const noexcept {
        return read_closed_ || !peer_ || peer_->write_closed_;
    }

    /**
     * @brief Checks the connection before attempting to publish more bytes.
     * @return True if the other endpoint can still receive.
     */
    [[nodiscard]] bool CanSend() const noexcept {
        return !write_closed_ && peer_ && !peer_->read_closed_;
    }

    /**
     * @brief Reads the amount available without consuming data.
     * @return Stream length or the payload of the first record.
     */
    [[nodiscard]] size_t Pending() noexcept {
        if (type_ == kStream || !used_) {
            return used_;
        }
        uint32_t size;
        __builtin_memcpy(&size, input_.At(head_), sizeof(size));
        return size;
    }
};

/**
 * @brief Each alias group retains one endpoint, independently of the peer.
 */
constinit KernelObjectPool<LocalEndpoint> g_endpoints;
#if defined(MINIOS_FOREGROUND_USER)
/*
 * RAM node numbers begin at two, including nodes reserved after unlink.
 */
constexpr unsigned kInodeCount = kPageCount + 2;
#endif
constinit LocalEndpoint* g_bound[kInodeCount]{};

/**
 * @brief Counts bytes occupied by one message in the circular buffer.
 * @param length Payload length bounded by receive capacity.
 * @return Header plus payload rounded up to the next header boundary.
 */
size_t RecordBytes(size_t length) noexcept {
    return kHeader + ((length + kHeader - 1) & ~(kHeader - 1));
}

/**
 * @brief Refreshes edge observers before waking direct and multiplexed waiters.
 * @param socket LocalEndpoint whose state changed.
 * @param posted Newly produced events, zero for consumption only.
 */
void Publish(LocalEndpoint& socket, uint16_t posted) noexcept {
#if defined(MINIOS_FOREGROUND_USER)
    static_cast<void>(socket);
    if (posted) {
        WakeSocketWaiters();
    }
#else
    NotifyReadiness(socket, posted);
    if (posted) {
        WakeIoWaiters(socket.waiters_);
        WakeIoWaiters(MultiplexedIoWaitQueue());
    }
#endif
}

/**
 * @brief Rechecks pending connects after backlog or listener changes.
 */
void WakeConnections() noexcept {
#if defined(MINIOS_FOREGROUND_USER)
    WakeSocketWaiters();
#else
    WakeIoWaiters(MultiplexedIoWaitQueue());
#endif
}

/**
 * @brief Leaves queued input on the surviving peer intact for reads before EOF.
 * @param file Last alias of a local endpoint.
 */
void Release(OpenDescription& file) noexcept {
    auto& socket = static_cast<LocalEndpoint&>(file);
    if (socket.inode_) {
        g_bound[socket.inode_] = nullptr;
        ReleaseSocketNode(socket.inode_);
    }
    if (socket.backlog_) {
        while (socket.first_) {
            auto* child   = socket.first_;
            socket.first_ = child->next_;
            Release(*child);
        }
        WakeConnections();
    }
    if (socket.peer_) {
        socket.peer_->peer_ = nullptr;
        Publish(*socket.peer_, kPollHangup | kPollReadMask | kPollPeerClosed | kPollWriteMask);
    }
#if !defined(MINIOS_FOREGROUND_USER)
    WakeIoWaiters(socket.waiters_);
#endif
    socket.input_.Release();
    g_endpoints.Destroy(socket);
}

/**
 * @brief Copies a possibly truncated socket address and its full length.
 * @param name Stored address.
 * @param size Address length including family.
 * @param space Caller address space.
 * @param address User sockaddr location.
 * @param length Pointer to the input capacity and returned full size.
 * @return Zero or a negative errno.
 */
int WriteName(
    const sockaddr_un& name,
    uint32_t           size,
    AddressSpace&      space,
    uintptr_t          address,
    uintptr_t          length) noexcept {
    uint32_t capacity;
    if (!space.Read(&capacity, length, sizeof(capacity))) {
        return -kFault;
    }

    const uint32_t count = capacity < size ? capacity : size;
    if (!space.PrepareWrite(address, count) || !space.PrepareWrite(length, sizeof(size))) {
        return -kFault;
    }
    static_cast<void>(space.WriteDirect(address, &name, count));
    static_cast<void>(space.WriteDirect(length, &size, sizeof(size)));
    return 0;
}

/**
 * @brief Allocates an endpoint without publishing a descriptor.
 * @param type Transport and optional creation flags.
 * @return Owned endpoint or null.
 */
LocalEndpoint* NewEndpoint(unsigned type) noexcept {
    auto* socket = g_endpoints.Create();
    if (socket) {
        socket->kind_             = DescriptorKind::LOCAL_SOCKET;
        socket->status_           = kReadWrite | (type & kOpenNonblock);
        socket->type_             = type & ~kSocketCreationFlags;
        socket->release_          = Release;
        socket->local_.sun_family = socket->remote_.sun_family = kUnix;
    }
    return socket;
}

/**
 * @brief Reads one bounded pathname and performs bind or connect.
 * @param process Caller and filesystem view.
 * @param socket Endpoint being named or connected.
 * @param args User address and length in slots one and two.
 * @param bind True to create an inode.
 * @return Zero, negative error or wait marker for a full queue.
 */
int AddressOperation(
    Process&        process,
    LocalEndpoint&  socket,
    const uint64_t* args,
    bool            bind) noexcept {
    sockaddr_un name{};
    if (args[2] <= sizeof(name.sun_family) || args[2] > sizeof(name)) {
        return -kInvalid;
    }
    if (!process.space_.Read(&name, args[1], args[2])) {
        return -kFault;
    }
    if (name.sun_family != kUnix || !name.sun_path[0] || socket.type_ == kDatagram) {
        return -kUnsupported;
    }
    unsigned length = 0;
    while (length < sizeof(name.sun_path) && name.sun_path[length]) {
        ++length;
    }
    if (length == sizeof(name.sun_path)) {
        return -kNameTooLong;
    }
    if (socket.backlog_ || (bind && socket.inode_)) {
        return -kInvalid;
    }
    if (socket.connected_) {
        return -kIsConnected;
    }

    const int node = LocalSocketNode(process, name.sun_path, bind);
    if (node < 0) {
        return node;
    }
    if (bind) {
        socket.local_      = name;
        socket.local_size_ = sizeof(name.sun_family) + length + 1;
        socket.inode_      = node;
        g_bound[node]      = &socket;
        return 0;
    }

    auto* listener = g_bound[node];
    if (!listener || !listener->backlog_ || listener->type_ != socket.type_) {
        return -kConnectionRefused;
    }
    if (listener->pending_ >= listener->backlog_) {
        return socket.status_ & kOpenNonblock ? -kAgain : kWaitForIo;
    }

    auto* child = NewEndpoint(socket.type_);
    if (!child) {
        return -kNoMemory;
    }
    __builtin_memcpy(&child->local_, &listener->local_, sizeof(child->local_));
    __builtin_memcpy(&socket.remote_, &listener->local_, sizeof(socket.remote_));
    child->local_size_ = socket.remote_size_ = listener->local_size_;
    __builtin_memcpy(&child->remote_, &socket.local_, sizeof(child->remote_));
    child->remote_size_     = socket.local_size_;
    child->receive_timeout_ = listener->receive_timeout_;
    child->send_timeout_    = listener->send_timeout_;
    child->connected_ = socket.connected_ = true;
    child->peer_                          = &socket;
    socket.peer_                          = child;
    if (listener->last_) {
        listener->last_->next_ = child;
    } else {
        listener->first_ = child;
    }
    listener->last_ = child;
    ++listener->pending_;
    Publish(*listener, kPollReadMask);
    Publish(socket, kPollWriteMask);
    return 0;
}

/**
 * @brief Accepts a queued endpoint only after all fallible operations.
 * @param process Owner of the new slot.
 * @param listener Named listening socket.
 * @param args Listener and optional output address.
 * @param flags Atomic socket creation flags.
 * @return Descriptor, negative error or wait marker.
 */
int AcceptLocal(
    Process&        process,
    LocalEndpoint&  listener,
    const uint64_t* args,
    uint64_t        flags) noexcept {
    if (!listener.backlog_ || (flags & ~kSocketCreationFlags)) {
        return -kInvalid;
    }

    auto* child = listener.first_;
    if (!child) {
        return listener.status_ & kOpenNonblock ? -kAgain : kWaitForIo;
    }
    if (args[1]) {
        const int error =
            WriteName(child->remote_, child->remote_size_, process.space_, args[1], args[2]);
        if (error) {
            return error;
        }
    }
    const int fd = ClaimDescriptor(process, *child, InheritanceFlags(flags));
    if (fd < 0) {
        return fd;
    }
    child->status_ |= flags & kOpenNonblock;
    listener.first_ = child->next_;
    child->next_    = nullptr;
    if (!--listener.pending_) {
        listener.last_ = nullptr;
    }
    Publish(listener, 0);
    WakeConnections();
    return fd;
}

}  // namespace

/**
 * @brief Opens an unbound endpoint for pathname connection or listening.
 * @param process Caller owning the new descriptor.
 * @param args Domain, type and protocol.
 * @return New descriptor or negative error.
 */
int OpenLocalSocket(Process& process, const uint64_t* args) noexcept {
    const auto type = args[1] & ~kSocketCreationFlags;
    if (type != kStream && type != kSequencePacket) {
        return -kSocketTypeUnsupported;
    }
    if (args[2]) {
        return -kProtocolUnsupported;
    }

    auto* socket = NewEndpoint(args[1]);
    if (!socket) {
        return -kNoMemory;
    }

    const int fd = ClaimDescriptor(process, *socket, InheritanceFlags(args[1]));
    if (fd < 0) {
        g_endpoints.Destroy(*socket);
    }
    return fd;
}

/**
 * @brief Creates both endpoints before publishing any user-visible descriptor numbers.
 * @param process Caller retaining its descriptor table and user memory.
 * @param args Socketpair arguments.
 * @return Zero or a negative error after undoing partial installation.
 */
int OpenLocalPair(Process& process, const uint64_t* args) noexcept {
    if (args[0] != kUnix) {
        return -kFamilyUnsupported;
    }

    const uint64_t type = args[1] & ~kSocketCreationFlags;
    if (type != kStream && type != kDatagram && type != kSequencePacket) {
        return -kSocketTypeUnsupported;
    }
    if (args[2]) {
        return -kProtocolUnsupported;
    }
    int pair[2];
    if (!process.space_.PrepareWrite(args[3], sizeof(pair))) {
        return -kFault;
    }
    LocalEndpoint* ends[2];
    const unsigned flags = InheritanceFlags(args[1]);
    for (unsigned i = 0; i < 2; ++i) {
        ends[i] = NewEndpoint(args[1]);
        if (ends[i]) {
            auto& socket      = *ends[i];
            socket.connected_ = true;
            pair[i]           = ClaimDescriptor(process, socket, flags);
            if (pair[i] < 0) {
                g_endpoints.Destroy(socket);
            }
        } else {
            pair[i] = -kNoMemory;
        }
        if (pair[i] < 0) {
            if (i) {
                process.descriptors_.Reset(pair[0]);
            }
            return pair[i];
        }
    }
    ends[0]->peer_ = ends[1];
    ends[1]->peer_ = ends[0];
    static_cast<void>(process.space_.WriteDirect(args[3], pair, sizeof(pair)));
    return 0;
}

/**
 * @brief Copies one logical operation and publishes indices only after successful validation.
 * @param process Owner of user buffers.
 * @param file Local endpoint.
 * @param vectors User scatter/gather ranges.
 * @param entries Range count.
 * @param length Total byte capacity.
 * @param reading True for a receive.
 * @param flags Per-call message flags.
 * @param message Optional ancillary data snapshot.
 * @param progress Cumulative bytes across a blocking stream receive.
 * @return Completed length or an error or restart marker.
 */
int TransferLocal(
    Process&         process,
    OpenDescription& file,
    const IoVectors& vectors,
    unsigned         entries,
    size_t           length,
    bool             reading,
    uint64_t         flags,
    LocalMessage*    message,
    size_t*          progress) noexcept {
    auto&          socket = static_cast<LocalEndpoint&>(file);
    const bool     record = socket.type_ != kStream;
    const unsigned supported =
        kDontWait | (reading ? kPeek | kWaitAll | (record ? kTruncated : 0)
                             : kNoSignal | (socket.type_ == kSequencePacket ? MSG_EOR : 0));
    if (flags & ~static_cast<uint64_t>(supported)) {
        return -kUnsupported;
    }

    const int wait = (flags & kDontWait) || (file.status_ & kOpenNonblock) ? -kAgain : kWaitForIo;
    if (!socket.connected_) {
        return -kNotConnected;
    }
    if (!record && !length) {
        if (reading && message) {
            message->header_.msg_controllen = 0;
        }
        return 0;
    }
    if (reading) {
        if (!socket.used_) {
            if (message) {
                message->header_.msg_controllen = 0;
            }
            return socket.Eof() ? 0 : wait;
        }

        const size_t available =
            record ? socket.Pending() : socket.rights_.Prefix(socket.sequence_, socket.used_);
        const size_t count = length < available ? length : available;
        const bool   more  = progress && !record && wait == kWaitForIo && !socket.Eof() &&
                             !socket.rights_.first_ && count < length;
        if (more && (flags & kPeek) && count < kCapacity) {
            return kWaitForIo;
        }

        const size_t   cursor   = (socket.head_ + (record ? kHeader : 0)) & kMask;
        const size_t   consumed = record ? RecordBytes(available) : count;
        const uint64_t end      = socket.sequence_ + consumed;
        if (!socket.rights_.Prepare(process, end, message)) {
            return -kFault;
        }
        if (const int error =
                socket.input_.CopyUser(process.space_, cursor, vectors, entries, count, true)) {
            return error;
        }
        if (record && count < available && message) {
            message->header_.msg_flags |= kTruncated;
        } else if (socket.type_ == kSequencePacket && message) {
            message->header_.msg_flags |= MSG_EOR;
        }
        if (message || socket.rights_.first_) {
            socket.rights_.Deliver(process, end, message, flags & kPeek);
        }
        if (!(flags & kPeek)) {
            socket.sequence_ = end;
            socket.head_     = (socket.head_ + consumed) & kMask;
            socket.used_ -= consumed;
            if (!socket.used_) {
                socket.head_ = 0;
                socket.input_.Release();
            }
            Publish(socket, 0);
            if (socket.peer_) {
                Publish(*socket.peer_, kPollWriteMask);
            }
        }
        if (more && !(flags & kPeek)) {
            *progress += count;
            return kWaitForIo;
        }

        return static_cast<int>((flags & kTruncated) ? available : count);
    }

    if (!socket.CanSend()) {
        return !socket.peer_ && socket.type_ == kDatagram ? -kConnectionRefused : -kBrokenPipe;
    }
    if (record && length > kCapacity - kHeader) {
        return -kMessageSize;
    }
    LocalEndpoint& peer  = *socket.peer_;
    const size_t   room  = kCapacity - peer.used_;
    const size_t   count = length < room ? length : room;
    const size_t   total = record ? RecordBytes(length) : count;
    if (!room || total > room) {
        return wait;
    }

    const size_t tail = (peer.head_ + peer.used_) & kMask;
    if (!peer.input_.ReserveMessage(tail, total)) {
        return -kNoMemory;
    }

    const size_t cursor = (tail + (record ? kHeader : 0)) & kMask;
    if (const int error =
            peer.input_.CopyUser(process.space_, cursor, vectors, entries, count, false)) {
        return error;
    }
    if (record) {
        const uint32_t payload = count;
        __builtin_memcpy(peer.input_.At(tail), &payload, sizeof(payload));
    }
    if (message) {
        peer.rights_.Append(*message, peer.sequence_ + peer.used_, total);
    }
    peer.used_ += total;
    Publish(socket, 0);
    Publish(peer, kPollReadMask);
    return static_cast<int>(count);
}

/**
 * @brief Exchanges a pipe prefix with a local stream, moving aligned pages.
 * @param process Caller for releasing ancillary data on consumption.
 * @param file Connected local stream.
 * @param buffer Pipe ring with stable ownership.
 * @param offset First readable or writable pipe byte.
 * @param limit Maximum transferable bytes after applying pipe bounds.
 * @param toSocket True to send, false to receive.
 * @param nonblock Return EAGAIN instead of waiting.
 * @return Byte count, EOF, negative error or wait marker.
 */
int SpliceLocal(
    Process&         process,
    OpenDescription& file,
    PipeBuffer&      buffer,
    size_t           offset,
    size_t           limit,
    bool             toSocket,
    bool             nonblock) noexcept {
    auto& socket = static_cast<LocalEndpoint&>(file);
    if (socket.type_ != kStream || !socket.connected_) {
        return -kInvalid;
    }

    const int wait = nonblock || (file.status_ & kOpenNonblock) ? -kAgain : kWaitForIo;
    if (toSocket) {
        if (!socket.CanSend()) {
            return -kBrokenPipe;
        }

        auto&        peer  = *socket.peer_;
        const size_t room  = kCapacity - peer.used_;
        const size_t count = limit < room ? limit : room;
        if (!count) {
            return wait;
        }

        const size_t tail = (peer.head_ + peer.used_) & kMask;
        if (!peer.input_.Transfer(buffer, offset, tail, count, true)) {
            return -kNoMemory;
        }
        peer.used_ += count;
        Publish(socket, 0);
        Publish(peer, kPollReadMask);
        return static_cast<int>(count);
    }
    if (!socket.used_) {
        return socket.Eof() ? 0 : wait;
    }
    if (!limit) {
        return wait;
    }

    const size_t available = socket.rights_.Prefix(socket.sequence_, socket.used_);
    const size_t count     = limit < available ? limit : available;
    if (!buffer.Transfer(socket.input_, socket.head_, offset, count, true)) {
        return -kNoMemory;
    }
    socket.sequence_ += count;
    socket.rights_.Deliver(process, socket.sequence_, nullptr, false);
    socket.used_ -= count;
    socket.head_ = (socket.head_ + count) & kMask;
    if (!socket.used_) {
        socket.head_ = 0;
        socket.input_.Release();
    }
    Publish(socket, 0);
    if (socket.peer_) {
        Publish(*socket.peer_, kPollWriteMask);
    }
    return static_cast<int>(count);
}

/**
 * @brief Applies connection operations to an existing local endpoint.
 * @param process Calling process.
 * @param file Borrowed endpoint.
 * @param call Translated operation.
 * @param args Original syscall arguments.
 * @param progress Optional cumulative byte count for a blocking stream receive.
 * @return Byte count, status, negative errno or restart marker.
 */
int DispatchLocalSocket(
    Process&         process,
    OpenDescription& file,
    Syscall          call,
    const uint64_t*  args,
    size_t*          progress) noexcept {
    auto& socket = static_cast<LocalEndpoint&>(file);
    switch (call) {
    case Syscall::BIND:
    case Syscall::CONNECT: return AddressOperation(process, socket, args, call == Syscall::BIND);
    case Syscall::LISTEN:
        if (!socket.inode_ || socket.connected_) {
            return -kInvalid;
        }

        socket.backlog_ =
            args[1] >= kMaxBacklog ? kMaxBacklog + 1 : static_cast<unsigned>(args[1]) + 1;
        Publish(socket, 0);
        WakeConnections();
        return 0;
    case Syscall::ACCEPT:
    case Syscall::ACCEPT4:
        return AcceptLocal(process, socket, args, call == Syscall::ACCEPT4 ? args[3] : 0);
    case Syscall::SENDMSG:
    case Syscall::RECVMSG:
        return TransferMessage(process, file, args, call == Syscall::RECVMSG, progress);
    case Syscall::READ:
    case Syscall::WRITE:
    case Syscall::SEND:
    case Syscall::RECV:
    case Syscall::SENDTO:
    case Syscall::RECVFROM: {
        const bool read =
            call == Syscall::READ || call == Syscall::RECV || call == Syscall::RECVFROM;
        const bool scalar = call == Syscall::READ || call == Syscall::WRITE;
        if (call == Syscall::SENDTO && args[4]) {
            return -kIsConnected;
        }

        const bool     address = call == Syscall::RECVFROM && args[4];
        const uint32_t unnamed = 0;
        if (address && !process.space_.PrepareWrite(args[5], sizeof(unnamed))) {
            return -kFault;
        }

        const size_t offset = progress ? *progress : 0;
        if (offset > args[2] || offset > UINTPTR_MAX - args[1]) {
            return -kFault;
        }

        const IoVectors buffer{
            static_cast<uintptr_t>(args[1]) + offset, static_cast<size_t>(args[2]) - offset};
        const int result = TransferLocal(
            process,
            file,
            buffer,
            1,
            args[2] - offset,
            read,
            scalar ? 0 : args[3],
            nullptr,
            progress);
        if (result >= 0 && address) {
            static_cast<void>(process.space_.WriteDirect(args[5], &unnamed, sizeof(unnamed)));
        }
        return result;
    }
    case Syscall::GETPEERNAME:
        return socket.connected_
                   ? WriteName(
                         socket.remote_, socket.remote_size_, process.space_, args[1], args[2])
                   : -kNotConnected;
    case Syscall::GETSOCKNAME:
        return WriteName(socket.local_, socket.local_size_, process.space_, args[1], args[2]);
    case Syscall::GETSOCKOPT: {
        if (args[1] != kSocketLevel) {
            return -kNoProtocolOption;
        }
        int value;
        switch (args[2]) {
        case kSocketDomain:      value = kUnix; break;
        case kSocketType:        value = socket.type_; break;
        case kAcceptConnections: value = socket.backlog_ != 0; break;
        case kSocketProtocol:
        case kSocketError:       value = 0; break;
        default:                 return -kNoProtocolOption;
        }
        return WriteSocketOption(process.space_, value, args[3], args[4]);
    }
    case Syscall::SHUTDOWN: {
        if (!socket.connected_) {
            return -kNotConnected;
        }
        if (args[1] > 2) {
            return -kInvalid;
        }

        const bool read  = args[1] != 1 && !socket.read_closed_;
        const bool write = args[1] != 0 && !socket.write_closed_;
        if (read || write) {
            socket.read_closed_ |= read;
            socket.write_closed_ |= write;
            constexpr uint16_t eof = kPollReadMask | kPollPeerClosed;
            Publish(socket, (read ? eof : 0) | (write ? kPollWriteMask : 0));
            if (socket.peer_) {
                Publish(*socket.peer_, (write ? eof : 0) | (read ? kPollWriteMask : 0));
            }
        }
        return 0;
    }
    case Syscall::SETSOCKOPT: return -kNoProtocolOption;
    default:                  return -kUnsupported;
    }
}

/**
 * @brief Computes EOF and backpressure from both halves of the connection.
 * @param file Borrowed endpoint.
 * @return Poll-compatible readiness mask.
 */
uint16_t LocalSocketEvents(OpenDescription& file) noexcept {
    auto& socket = static_cast<LocalEndpoint&>(file);
    if (socket.backlog_) {
        return socket.pending_ ? kPollReadMask : 0;
    }
    if (!socket.connected_) {
        return kPollWriteMask | kPollHangup;
    }
    uint16_t events = socket.used_ ? kPollReadMask : 0;
    if (socket.Eof()) {
        events |= kPollReadMask | kPollPeerClosed;
    }
    if (!socket.CanSend() || LocalAvailable(file, false)) {
        events |= kPollWriteMask;
    }
    if (!socket.peer_ || (socket.Eof() && !socket.CanSend())) {
        events |= kPollHangup;
    }
    return events;
}

/**
 * @brief Reads payload capacity without exposing internal framing.
 * @param file Borrowed endpoint.
 * @param reading True to return the next receive length.
 * @return Available byte count.
 */
size_t LocalAvailable(OpenDescription& file, bool reading) noexcept {
    auto& socket = static_cast<LocalEndpoint&>(file);
    if (reading) {
        return socket.backlog_ ? socket.pending_ : socket.Pending();
    }
    if (!socket.CanSend()) {
        return 0;
    }

    const size_t room = kCapacity - socket.peer_->used_;
    return socket.type_ == kStream ? room : (room > kHeader ? room - kHeader : 0);
}

#if !defined(MINIOS_FOREGROUND_USER)
/**
 * @brief Selects the endpoint queue for blocking I/O and descriptor changes.
 * @param file Open resource.
 * @return LocalEndpoint queue or null.
 */
WaitQueue* LocalWaitQueue(OpenDescription& file) noexcept {
    return file.kind_ == DescriptorKind::LOCAL_SOCKET ? &static_cast<LocalEndpoint&>(file).waiters_
                                                      : nullptr;
}

#endif

}  // namespace XOS::MiniOS::Detail
