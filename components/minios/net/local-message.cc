/**
 * @file local-message.cc
 * @brief Atomic local descriptor passing over streams and record sockets.
 */

#include "net/local-message.h"

#include "net/local-socket.h"
#include "net/socket.h"
#include "kernel/frame-allocator.h"

namespace XOS::MiniOS::Detail {

using namespace Abi;

static_assert(sizeof(msghdr) == sizeof(uintptr_t) * 7);
static_assert(sizeof(cmsghdr) == sizeof(size_t) + 2 * sizeof(int));

/**
 * @brief Private alias held from send until consumption, discard or final close.
 */
struct LocalRight {
    /**
     * @brief Retained resource and next alias in receive order.
     */
    Descriptor slot_;

    /**
     * @brief Next pending descriptor transfer.
     */
    LocalRight* next_;

    /**
     * @brief Half-open ring sequence range of the associated send.
     */
    uint64_t start_;

    /**
     * @brief Exclusive stream position after the associated payload.
     */
    uint64_t end_;

    /**
     * @brief Pins a description independently of its sending descriptor number.
     * @param file Borrowed description to pin.
     */
    void Retain(OpenDescription& file) noexcept {
        slot_.Attach(file, 0);
    }

    /**
     * @brief Runs the ordinary final-close hooks on abandoned rights.
     */
    ~LocalRight() noexcept {
        slot_.Reset();
    }
};

namespace {

constinit KernelObjectPool<LocalRight> g_rights;
constexpr size_t                       kMaxRights = 253;
}

/**
 * @brief Releases queued references on rollback, discard or endpoint close.
 */
LocalMessage::~LocalMessage() noexcept {
    while (first_) {
        auto* current = first_;
        first_        = current->next_;
        g_rights.Destroy(*current);
    }
}

/**
 * @brief Copies complete control records and stages references for rollback.
 * @param process Owner of the source descriptors.
 * @return Zero or a negative error.
 */
int LocalMessage::Import(Process& process) noexcept {
    uintptr_t cursor = reinterpret_cast<uintptr_t>(header_.msg_control);
    size_t    left   = header_.msg_controllen;
    if (left && (left < CMSG_LEN(0) || left > UINTPTR_MAX - cursor)) {
        return -kInvalid;
    }
    unsigned total = 0;
    while (left >= CMSG_LEN(0)) {
        cmsghdr control;
        if (!process.space_.Read(&control, cursor, sizeof(control))) {
            return -kFault;
        }
        if (control.cmsg_len < CMSG_LEN(0) || control.cmsg_len > left ||
            control.cmsg_level != kSocketLevel || control.cmsg_type != SCM_RIGHTS ||
            (control.cmsg_len - CMSG_LEN(0)) % sizeof(int)) {
            return -kInvalid;
        }

        const size_t count = (control.cmsg_len - CMSG_LEN(0)) / sizeof(int);
        if (count > kMaxRights - total) {
            return -kInvalid;
        }
        total += count;
        for (unsigned i = 0; i < count; ++i) {
            int fd;
            if (!process.space_.Read(&fd, cursor + CMSG_LEN(i * sizeof(fd)), sizeof(fd))) {
                return -kFault;
            }

            auto* slot = ResolveDescriptor(process, fd);
            if (!slot) {
                return -kBadDescriptor;
            }

            /*
             * Local endpoints can recursively own queued rights. Reject cycles
             * until the transport has a collector for unreachable socket graphs.
             */
            if (slot->Get()->kind_ == DescriptorKind::LOCAL_SOCKET) {
                return -kUnsupported;
            }

            auto* item = g_rights.Create();
            if (!item) {
                return -kNoMemory;
            }
            item->Retain(*slot->Get());
            if (last_) {
                last_->next_ = item;
            } else {
                first_ = item;
            }
            last_ = item;
        }
        const size_t step = CMSG_ALIGN(control.cmsg_len);
        if (step >= left) {
            break;
        }
        cursor += step;
        left -= step;
    }
    return 0;
}

/**
 * @brief Commits staged rights after the corresponding payload copy succeeds.
 * @param source Sending message.
 * @param start Absolute ring sequence.
 * @param bytes Committed byte count.
 */
void LocalMessage::Append(LocalMessage& source, uint64_t start, size_t bytes) noexcept {
    if (!source.first_) {
        return;
    }
    for (auto* item = source.first_; item; item = item->next_) {
        item->start_ = start;
        item->end_   = start + bytes;
    }
    if (last_) {
        last_->next_ = source.first_;
    } else {
        first_ = source.first_;
    }
    last_         = source.last_;
    source.first_ = source.last_ = nullptr;
}

/**
 * @brief Prevents merging distinct control-bearing sends in one stream read.
 * @param head First unread sequence.
 * @param bytes Payload available.
 * @return Bytes through the next control boundary.
 */
size_t LocalMessage::Prefix(uint64_t head, size_t bytes) const noexcept {
    return first_ && first_->end_ - head < bytes ? first_->end_ - head : bytes;
}

/**
 * @brief Prepares only the bytes that can contain returned descriptors.
 * @param process Receiver.
 * @param end Exclusive end sequence.
 * @param output Optional receive buffers.
 * @return True if the control copy can complete.
 */
bool LocalMessage::Prepare(Process& process, uint64_t end, LocalMessage* output) const noexcept {
    if (!output || !first_ || first_->start_ >= end) {
        return true;
    }
    size_t bytes = 0;
    for (auto* item = first_; item && item->start_ < end; item = item->next_) {
        bytes += sizeof(int);
    }
    const size_t capacity = output->header_.msg_controllen;
    return capacity < CMSG_LEN(sizeof(int)) ||
           process.space_.PrepareWrite(
               reinterpret_cast<uintptr_t>(output->header_.msg_control),
               capacity < CMSG_SPACE(bytes) ? capacity : CMSG_SPACE(bytes));
}

/**
 * @brief Issues new descriptor numbers, dropping excess rights on truncation.
 * @param process Receiver.
 * @param end Exclusive end sequence.
 * @param output Optional destination.
 * @param peek Retain queued references for the next call.
 */
void LocalMessage::Deliver(
    Process&      process,
    uint64_t      end,
    LocalMessage* output,
    bool          peek) noexcept {
    const size_t capacity  = output ? output->header_.msg_controllen : 0;
    const auto   address   = output ? reinterpret_cast<uintptr_t>(output->header_.msg_control) : 0;
    size_t       bytes     = 0;
    bool         truncated = false;
    for (auto* item = first_; item && item->start_ < end;) {
        const int fd = !truncated && capacity >= CMSG_LEN(bytes + sizeof(int))
                           ? ClaimDescriptor(process, *item->slot_.Get(), output->flags_)
                           : -1;
        if (fd >= 0) {
            static_cast<void>(
                process.space_.WriteDirect(address + CMSG_LEN(bytes), &fd, sizeof(fd)));
            bytes += sizeof(fd);
        } else {
            truncated = true;
        }
        auto* current = item;
        item          = item->next_;
        if (!peek) {
            first_ = item;
            if (!first_) {
                last_ = nullptr;
            }
            g_rights.Destroy(*current);
        }
    }
    if (output) {
        output->header_.msg_controllen = 0;
        if (bytes) {
            cmsghdr header;
            __builtin_memset(&header, 0, sizeof(header));
            header.cmsg_len   = static_cast<socklen_t>(CMSG_LEN(bytes));
            header.cmsg_level = kSocketLevel;
            header.cmsg_type  = SCM_RIGHTS;
            static_cast<void>(process.space_.WriteDirect(address, &header, sizeof(header)));
            output->header_.msg_controllen =
                capacity < CMSG_SPACE(bytes) ? capacity : CMSG_SPACE(bytes);
        }
        if (truncated) {
            output->header_.msg_flags |= MSG_CTRUNC;
        }
    }
}

/**
 * @brief Snapshots vector metadata before either transport or descriptor mutations.
 * @param process Caller.
 * @param file Borrowed local endpoint.
 * @param args Descriptor, message address and flags.
 * @param reading True for receive.
 * @param progress Optional cumulative byte count for a blocking stream receive.
 * @return Transfer status or restart marker.
 */
int TransferMessage(
    Process&         process,
    OpenDescription& file,
    const uint64_t*  args,
    bool             reading,
    size_t*          progress) noexcept {
    LocalMessage message;
    auto&        header = message.header_;
    if (!process.space_.Read(&header, args[1], sizeof(header))) {
        return -kFault;
    }
    if (static_cast<unsigned>(header.msg_iovlen) > IoVectors::kLimit) {
        return -kMessageSize;
    }
    IoVectors vectors;
    if (header.msg_iovlen) {
        if (const int error = vectors.Import(
                process.space_, reinterpret_cast<uintptr_t>(header.msg_iov), header.msg_iovlen)) {
            return error;
        }
    }
    size_t length = 0;
    for (int i = 0; i < header.msg_iovlen; ++i) {
        if (vectors[i].size_ > INTPTR_MAX - length) {
            return -kInvalid;
        }
        length += vectors[i].size_;
    }
    if (progress && *progress) {
        if (*progress >= length) {
            return 0;
        }
        vectors.Skip(header.msg_iovlen, *progress);
        length -= *progress;
    }
    uint64_t flags = args[2];
    if (reading) {
        if (!process.space_.PrepareWrite(args[1], sizeof(header))) {
            return -kFault;
        }

        message.flags_ = (flags & MSG_CMSG_CLOEXEC ? kCloseOnExec : 0) |
                         (flags & MSG_CMSG_CLOFORK ? kCloseOnFork : 0);
        flags &= ~static_cast<uint64_t>(MSG_CMSG_CLOEXEC | MSG_CMSG_CLOFORK);
        header.msg_namelen = 0;
        header.msg_flags   = 0;
    } else if (header.msg_name && header.msg_namelen) {
        return -kIsConnected;
    } else if (const int error = message.Import(process)) {
        return error;
    }

    const int result = TransferLocal(
        process, file, vectors, header.msg_iovlen, length, reading, flags, &message, progress);
    if (reading && result >= 0) {
        static_cast<void>(process.space_.WriteDirect(args[1], &header, sizeof(header)));
    }
    return result;
}

}  // namespace XOS::MiniOS::Detail
