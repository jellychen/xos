/**
 * @file message-queue.cc
 * @brief Serialized priority queues with independent descriptions and one-shot signals.
 */

#include "process/message-queue.h"

#if MINIOS_MODULE_mqueue
#include "abi/file.h"
#include "abi/poll.h"
#include "abi/signal.h"
#include "kernel/frame-allocator.h"
#include "kernel/text.h"
#include "process/message-record.h"
#include "process/message-handle.h"
#include "process/queue-notification.h"
#include "process/descriptor-table.h"
#include "user/include/mqueue.h"
#include "user/include/limits.h"

#if defined(MINIOS_FOREGROUND_USER)
#include "process/foreground/resources.h"
#include "process/foreground/address-space.h"
#endif
#if !defined(MINIOS_FOREGROUND_USER)
#include "process/wait-deadline.h"
#include "process/epoll.h"
#include "process/io-wait.h"
#include "process/pipe.h"
#include "process/task.h"
#include "process/thread.h"
#endif

namespace XOS::MiniOS::Detail {

/**
 * @brief One name in a mount view. Unlink detaches the name before dropping its reference.
 */
struct NamedObject {
    /**
     * @brief Terminated name used for namespace lookup.
     */
    char name_[64];

    /**
     * @brief Root restricting visibility of the name.
     */
    unsigned root_;

    /**
     * @brief Process identifier charged for queue creation.
     */
    unsigned creator_;

    /**
     * @brief Next queue charged to the same creator.
     */
    NamedObject* next_charged_;

    /**
     * @brief Next object in the namespace lookup chain.
     */
    NamedObject* next_;

    /**
     * @brief Open descriptions retaining the queue.
     */
    MessageHandle* handles_;

    /**
     * @brief Highest priority message waiting for delivery.
     */
    Message* first_;

    /**
     * @brief Last record for constant-time insertion at equal or lower priority.
     */
    Message* last_;

    /**
     * @brief Owner read and write bits applied to independent reopens.
     */
    unsigned mode_;

    /**
     * @brief Maximum number of queued messages.
     */
    unsigned limit_;

    /**
     * @brief Maximum bytes permitted in one message.
     */
    unsigned bytes_;

    /**
     * @brief Number of messages currently buffered.
     */
    unsigned count_;

#if !defined(MINIOS_FOREGROUND_USER)
    /**
     * @brief Threads blocked on queue capacity or data.
     */
    WaitQueue waiters_;
#endif
    /**
     * @brief Process registered for one-shot arrival notification.
     */
    MessageOwner* subscriber_;

    /**
     * @brief Descriptor associated with the notification registration.
     */
    unsigned subscription_fd_;

    /**
     * @brief Signal number requested by the subscriber.
     */
    unsigned signal_;

    /**
     * @brief Payload delivered with the notification signal.
     */
    uintptr_t value_;
};

namespace {

using namespace Abi;
constinit NamedObject* g_names = nullptr;

/*
 * An unlinked queue remains charged until the final open handle goes away.
 */
constinit NamedObject* g_charged = nullptr;

constinit KernelObjectPool<NamedObject>   g_objects;
constinit KernelObjectPool<MessageHandle> g_handles;

/*
 * Small payloads share a slab. Larger records still fit in one physical
 * frame, including the list header on the widest supported ABI.
 */
constexpr unsigned kSmallBytes   = 112;
constexpr unsigned kPayloadBytes = 4080;
using SmallRecord                = MessageRecord<kSmallBytes>;
using LargeRecord                = MessageRecord<kPayloadBytes>;
static_assert(sizeof(LargeRecord) <= kPageSize);
constinit KernelObjectPool<SmallRecord> g_records;

/**
 * @brief Reserves storage without making the record visible.
 * @param size Validated byte count.
 * @return Owned record or null on frame exhaustion.
 */
Message* AllocateMessage(unsigned size) noexcept {
    Message* result = nullptr;
    if (size <= kSmallBytes) {
        result = g_records.Create();
    } else if (const uintptr_t frame = ClaimKernelFrame()) {
        result = new (reinterpret_cast<void*>(frame)) LargeRecord;
    }
    if (result) {
        result->size_ = size;
    }
    return result;
}

/**
 * @brief Returns the payload belonging to the allocation class.
 * @param message Live record with a validated size.
 * @return Borrowed buffer valid until the record is released.
 */
char* Payload(Message& message) noexcept {
    return message.size_ <= kSmallBytes ? static_cast<SmallRecord&>(message).bytes_
                                        : static_cast<LargeRecord&>(message).bytes_;
}

/**
 * @brief Releases a received, unpublished or abandoned record.
 * @param message Exclusive record detached from its owner.
 */
void FreeMessage(Message& message) noexcept {
    if (message.size_ <= kSmallBytes) {
        g_records.Destroy(static_cast<SmallRecord&>(message));
    } else {
        ReleaseKernelFrame(reinterpret_cast<uintptr_t>(static_cast<LargeRecord*>(&message)));
    }
}

/**
 * @brief Copies a validated caller range before publishing any side effect.
 * @param process Owner of the user mapping.
 * @param target Kernel destination.
 * @param source User address.
 * @param size Transfer size in bytes.
 * @return False when any page is unreadable.
 */
bool ReadInput(MessageOwner& process, void* target, uintptr_t source, size_t size) noexcept {
#if defined(MINIOS_FOREGROUND_USER)
    static_cast<void>(process);
    return AddressSpace{}.Read(target, source, size);
#else
    return process.space_.Read(target, source, size);
#endif
}

/**
 * @brief Prepares or publishes result bytes without consuming the record.
 * @param process Destination process.
 * @param target User destination.
 * @param source Input bytes or null to validate only.
 * @param size Range length in bytes.
 * @return True when the entire destination can be written.
 */
bool WriteOutput(
    MessageOwner& process,
    uintptr_t     target,
    const void*   source,
    size_t        size) noexcept {
#if defined(MINIOS_FOREGROUND_USER)
    static_cast<void>(process);
    return AddressSpace{}.WriteDirect(target, source, size);
#else
    return source ? process.space_.Write(target, source, size)
                  : process.space_.PrepareWrite(target, size);
#endif
}

/**
 * @brief Reclaims only after unlink and the final independent open.
 * @param object Detached queue whose outstanding handles still retain it.
 */
void Destroy(NamedObject& object) noexcept {
    if (object.handles_) {
        return;
    }
    while (Message* message = object.first_) {
        object.first_ = message->next_;
        FreeMessage(*message);
    }
    if (object.creator_) {
        auto** link = &g_charged;
        while (*link != &object) {
            link = &(*link)->next_charged_;
        }
        *link = object.next_charged_;
    }

    g_objects.Destroy(object);
}

/**
 * @brief Removes the name before releasing its storage.
 * @param link Namespace slot pointing at the detached object.
 */
void Unlink(NamedObject** link) noexcept {
    auto& object    = **link;
    *link           = object.next_;
    object.name_[0] = 0;
    Destroy(object);
}

/**
 * @brief Removes the final alias of a single open description.
 * @param file Description no longer reachable by a descriptor.
 */
void ReleaseQueue(OpenDescription& file) noexcept {
    auto&           handle = static_cast<MessageHandle&>(file);
    auto&           object = *handle.owner_;
    MessageHandle** link   = &object.handles_;
    while (*link != &handle) {
        link = &(*link)->next_;
    }
    *link = handle.next_;
    g_handles.Destroy(handle);
    if (!object.name_[0]) {
        Destroy(object);
    }
}

/**
 * @brief Validates the single-component queue namespace.
 * @param process Caller whose ABI determines the leading slash convention.
 * @param address Name in the caller's address space.
 * @param name Normalized output buffer.
 * @return Zero or negative errno.
 */
int ReadName(MessageOwner& process, uintptr_t address, char (&name)[64]) noexcept {
    /*
     * The compatibility mq syscall ABI strips the leading slash in libc.
     */
#if defined(MINIOS_FOREGROUND_USER)
    constexpr unsigned prefix = 0;
#else
    const unsigned prefix = process.compat_abi_ ? 1 : 0;
#endif
    name[0] = '/';
    for (unsigned i = prefix; i < sizeof(name); ++i) {
        if (!ReadInput(process, name + i, address + (i - prefix), 1)) {
            return -kFault;
        }
        if (!name[i]) {
            return i > 1 ? 0 : -kInvalid;
        }
        if ((name[i] == '/') != (i == 0)) {
            return -kInvalid;
        }
    }
    return -kNameTooLong;
}

/**
 * @brief Allocates one description before installing its first slot.
 * @param process Owner of the new descriptor.
 * @param object Retained queue on success.
 * @param flags Access, inheritance and blocking flags.
 * @return Descriptor number or negative errno with no changes on failure.
 */
int OpenQueue(MessageOwner& process, NamedObject& object, unsigned flags) noexcept {
    auto* handle = g_handles.Create();
    if (!handle) {
        return -kNoMemory;
    }

    handle->kind_          = DescriptorKind::MESSAGE_QUEUE;
    handle->status_        = flags & (3 | kOpenNonblock);
    handle->release_       = ReleaseQueue;
    handle->owner_         = &object;
    const unsigned inherit = kCloseOnExec | InheritanceFlags(flags);
#if defined(MINIOS_FOREGROUND_USER)
    const unsigned index = process.Find(0, false);
    const int      fd    = index >= ForegroundDescriptorLimit()       ? -kFileLimit
                           : process.Install(index, *handle, inherit) ? static_cast<int>(index)
                                                                      : -kNoMemory;
#else
    const int fd = ClaimDescriptor(process, *handle, inherit);
#endif
    if (fd < 0) {
        g_handles.Destroy(*handle);
        return fd;
    }

    handle->next_   = object.handles_;
    object.handles_ = handle;
    return fd;
}

/**
 * @brief Publishes a new name only after its first descriptor succeeds.
 * @param process Owner of the descriptor table and namespace.
 * @param call Open or unlink request.
 * @param args Native name, flags, attributes and creation mode.
 * @return Descriptor number, zero for unlink or negative errno.
 */
intptr_t AccessName(MessageOwner& process, Syscall call, const uintptr_t* args) noexcept {
    char name[64];
    if (int error = ReadName(process, args[0], name)) {
        return error;
    }

    const bool     remove = call == Syscall::MQ_UNLINK;
    const unsigned flags  = args[1];
    if (!remove && (flags & ~(kCreate | kExclusive | kOpenCloseOnExec | kOpenCloseOnFork |
                              kAccessMask | kOpenNonblock) ||
                    (flags & 3) == 3)) {
        return -kInvalid;
    }

#if defined(MINIOS_FOREGROUND_USER)
    constexpr unsigned root = 0;
#else
    const unsigned root = process.mount_root_;
#endif
    auto** link = &g_names;
    while (*link && ((*link)->root_ != root || !MatchesText((*link)->name_, name))) {
        link = &(*link)->next_;
    }
    if (remove) {
        if (!*link) {
            return -kNoEntry;
        }
        Unlink(link);
        return 0;
    }
    NamedObject* object = *link;
    if (object && (flags & kCreate) && (flags & kExclusive)) {
        return -kExists;
    }
    if (object) {
        const unsigned access = flags & kAccessMask;
        const unsigned required =
            (access == kWriteOnly ? 0 : 0400) | (access == kReadOnly ? 0 : 0200);
        if ((object->mode_ & required) != required) {
            return -kAccess;
        }
    }
    if (!object) {
        if (!(flags & kCreate)) {
            return -kNoEntry;
        }
        mq_attr attr{0, 10, 1024, 0};
        if (args[2] && !ReadInput(process, &attr, args[2], sizeof(attr))) {
            return -kFault;
        }
        if (attr.mq_maxmsg <= 0 || attr.mq_maxmsg > 65536 || attr.mq_msgsize <= 0 ||
            attr.mq_msgsize > static_cast<long>(kPayloadBytes)) {
            return -kInvalid;
        }
#if defined(MINIOS_FOREGROUND_USER)
        const auto charge    = ForegroundChargeId();
        rlim_t     remaining = ForegroundLimits().msgqueue_.rlim_cur;
#else
        const auto charge    = process.id_;
        rlim_t     remaining = process.limits_.msgqueue_.rlim_cur;
#endif
        if (remaining != RLIM_INFINITY) {
            for (auto* queue = g_charged; queue; queue = queue->next_charged_) {
                if (queue->creator_ == charge) {
                    const rlim_t bytes = queue->bytes_ * queue->limit_;
                    if (bytes > remaining) {
                        return -kFileLimit;
                    }
                    remaining -= bytes;
                }
            }
            if (static_cast<rlim_t>(attr.mq_maxmsg * attr.mq_msgsize) > remaining) {
                return -kFileLimit;
            }
        }
        object = g_objects.Create();
        if (!object) {
            return -kNoSpace;
        }

        object->root_  = root;
        object->mode_  = args[3] & 0600;
        object->limit_ = attr.mq_maxmsg;
        object->bytes_ = attr.mq_msgsize;
    }
    const int result = OpenQueue(process, *object, flags);
    if (!*link) {
        if (result < 0) {
            Destroy(*object);
        } else {
#if defined(MINIOS_FOREGROUND_USER)
            object->creator_ = ForegroundChargeId();
#else
            object->creator_ = process.id_;
#endif
            object->next_charged_ = g_charged;
            g_charged             = object;

            CopyText(object->name_, name);
            *link = object;
        }
    }
    return result;
}

/**
 * @brief Wakes blocked transfers and descriptor observers after committing a change.
 * @param queue Queue with changed occupancy.
 * @param events Newly available readiness directions.
 */
void NotifyQueue(NamedObject& queue, unsigned events) noexcept {
#if defined(MINIOS_FOREGROUND_USER)
    static_cast<void>(queue);
    static_cast<void>(events);
    WakeMessageWaiters();
#else
    WakeIoWaiters(queue.waiters_);
    WakeIoWaiters(MultiplexedIoWaitQueue());
    for (auto* handle = queue.handles_; handle; handle = handle->next_) {
        if (handle->Watched()) {
            NotifyReadiness(*handle, events);
        }
    }
#endif
}

}  // namespace

/**
 * @brief Samples the queue without dequeuing a record.
 * @param description Live message description.
 * @return Read and write readiness mask.
 */
uint16_t MessageEvents(const OpenDescription& description) noexcept {
    const auto& queue = *static_cast<const MessageHandle&>(description).owner_;
    return (queue.count_ ? Abi::kPollReadMask : 0) |
           (queue.count_ < queue.limit_ ? Abi::kPollWriteMask : 0);
}

#if !defined(MINIOS_FOREGROUND_USER)
/**
 * @brief Finds the per-queue wait list.
 * @param description Open description retained by the descriptor table.
 * @return Queue of parked senders and receivers.
 */
WaitQueue& MessageWaiters(OpenDescription& description) noexcept {
    return static_cast<MessageHandle&>(description).owner_->waiters_;
}

/**
 * @brief Detaches the queue namespace when a mount view is destroyed.
 * @param root Identifier of the discarded namespace.
 */
void RemoveMessageQueues(unsigned root) noexcept {
    for (auto** link = &g_names; *link;) {
        if ((*link)->root_ == root) {
            Unlink(link);
        } else {
            link = &(*link)->next_;
        }
    }
}

#endif

/**
 * @brief Drops a subscription before a descriptor can be reused.
 * @param process Table or process releasing the slot.
 * @param fd Number of the descriptor being removed.
 * @param file Queue whose description remains valid through this hook.
 */
void CloseMessageDescriptor(MessageOwner& process, unsigned fd, OpenDescription& file) noexcept {
    auto& queue = *static_cast<MessageHandle&>(file).owner_;
    if (queue.subscriber_ == &process && queue.subscription_fd_ == fd) {
        queue.subscriber_ = nullptr;
    }
#if defined(MINIOS_FOREGROUND_USER)
    WakeMessageWaiters();
#else
    WakeIoWaiters(queue.waiters_, &process, fd);
#endif
}

/**
 * @brief Validates access, snapshots arguments and commits one operation.
 * @param caller Current descriptor owner or scheduling thread.
 * @param call Native queue selector.
 * @param args Stable array of register values for this dispatch.
 * @return Nonnegative result, wait marker or negative errno.
 */
intptr_t
DispatchMessages(MessageCaller& caller, Abi::Syscall call, const uintptr_t* args) noexcept {
    using namespace Abi;
#if defined(MINIOS_FOREGROUND_USER)
    auto& process = caller;
#else
    auto& process = *caller.process_;
#endif
    if (call == Syscall::MQ_OPEN || call == Syscall::MQ_UNLINK) {
        return AccessName(process, call, args);
    }

#if defined(MINIOS_FOREGROUND_USER)
    auto* slot = process.Contains(args[0]) ? &process[args[0]] : nullptr;
#else
    auto* slot = ResolveDescriptor(process, args[0]);
#endif
    if (!slot || slot->Get()->kind_ != DescriptorKind::MESSAGE_QUEUE) {
        return -kBadDescriptor;
    }

    if (call == Syscall::MQ_CLOSE) {
#if defined(MINIOS_FOREGROUND_USER)
        process.Reset(args[0]);
        return 0;
#else
        return CloseDescriptor(process, args[0]);
#endif
    }

    auto& handle = static_cast<MessageHandle&>(*slot->Get());
    auto& queue  = *handle.owner_;
    if (call == Syscall::MQ_NOTIFY) {
        if (!args[1]) {
            if (queue.subscriber_ == &process) {
                queue.subscriber_ = nullptr;
            }
            return 0;
        }
        QueueNotification event{};
        static_assert(offsetof(sigevent, sigev_notify) == offsetof(QueueNotification, mode_));
        static_assert(offsetof(sigevent, sigev_signo) == offsetof(QueueNotification, number_));
        if (!ReadInput(process, &event, args[1], sizeof(event))) {
            return -kFault;
        }
        if (event.mode_ == SIGEV_THREAD) {
            return -kUnsupported;
        }
        if (event.mode_ != SIGEV_NONE &&
            (event.mode_ != SIGEV_SIGNAL || !event.number_ || event.number_ > kSignalCount)) {
            return -kInvalid;
        }
        if (queue.subscriber_) {
            return -kBusy;
        }

        queue.subscriber_      = &process;
        queue.subscription_fd_ = args[0];
        queue.signal_          = event.mode_ == SIGEV_NONE ? 0 : event.number_;
        queue.value_           = event.value_;
        return 0;
    }
    if (call == Syscall::MQ_ATTR) {
        mq_attr old{
            static_cast<long>(handle.status_ & kOpenNonblock),
            static_cast<long>(queue.limit_),
            static_cast<long>(queue.bytes_),
            static_cast<long>(queue.count_)};
        mq_attr next{};
        if ((args[1] && !ReadInput(process, &next, args[1], sizeof(next))) ||
            (args[2] && !WriteOutput(process, args[2], &old, sizeof(old)))) {
            return -kFault;
        }
        if (args[1]) {
            handle.status_ = (handle.status_ & ~kOpenNonblock) | (next.mq_flags & kOpenNonblock);
        }
        return 0;
    }

    const bool send = call == Syscall::MQ_SEND;
    if ((handle.status_ & 3) == (send ? kReadOnly : kWriteOnly)) {
        return -kBadDescriptor;
    }
    if (send && args[3] >= MQ_PRIO_MAX) {
        return -kInvalid;
    }
    if (send ? args[2] > queue.bytes_ : args[2] < queue.bytes_) {
        return -kMessageSize;
    }
    if (send ? queue.count_ == queue.limit_ : !queue.count_) {
        if (handle.status_ & kOpenNonblock) {
            return -kAgain;
        }

#if defined(MINIOS_FOREGROUND_USER)
        return WaitForMessage(send ? nullptr : &queue, args[4]);
#else
        /*
         * A spurious wake must not restart the timeout or reread user memory.
         */
        if (caller.deadline_) {
            return CounterNow() >= caller.deadline_ ? -kTimedOut : kWaitForIo;
        }
        if (args[4]) {
            if (const int error =
                    WaitDeadline(process.space_, args[4], true, true, caller.deadline_)) {
                return error;
            }
        }
        return kWaitForIo;
#endif
    }

    if (send) {
        auto* message = AllocateMessage(args[2]);
        if (!message) {
            return -kNoMemory;
        }
        if (args[2] && !ReadInput(process, Payload(*message), args[1], args[2])) {
            FreeMessage(*message);
            return -kFault;
        }

        message->priority_ = args[3];
        message->next_     = nullptr;
        if (!queue.last_) {
            queue.first_ = queue.last_ = message;
        } else if (queue.last_->priority_ >= message->priority_) {
            queue.last_->next_ = message;
            queue.last_        = message;
        } else {
            auto** link = &queue.first_;
            while ((*link)->priority_ >= message->priority_) {
                link = &(*link)->next_;
            }
            message->next_ = *link;
            *link          = message;
        }

        ++queue.count_;
        auto* subscriber = queue.count_ == 1 ? queue.subscriber_ : nullptr;
        if (subscriber) {
#if defined(MINIOS_FOREGROUND_USER)
            if (HasMessageReceiver(queue)) {
#else
            if (queue.waiters_.first_) {
#endif
                subscriber = nullptr;
            } else {
                queue.subscriber_ = nullptr;
            }
        }
        NotifyQueue(queue, kPollReadMask);
        if (subscriber && queue.signal_) {
            SignalMessageArrival(caller, *subscriber, queue.signal_, queue.value_);
        }
        return 0;
    }

    auto&      message = *queue.first_;
    const auto size    = message.size_;
    if ((args[3] && !WriteOutput(process, args[3], nullptr, sizeof(unsigned))) ||
        (size && !WriteOutput(process, args[1], Payload(message), size)) ||
        (args[3] && !WriteOutput(process, args[3], &message.priority_, sizeof(unsigned)))) {
        return -kFault;
    }

    queue.first_ = message.next_;
    if (!--queue.count_) {
        queue.last_ = nullptr;
    }
    FreeMessage(message);
    NotifyQueue(queue, kPollWriteMask);
    return size;
}

}  // namespace XOS::MiniOS::Detail

#endif
