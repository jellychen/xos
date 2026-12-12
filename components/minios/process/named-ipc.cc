/**
 * @file named-ipc.cc
 * @brief Named shared semaphore frames and descriptor-backed message queues.
 */
#include "process/named-ipc.h"

#include "abi/file.h"
#include "abi/poll.h"
#include "arch/arm64/physical-pages.h"
#include "kernel/frame-allocator.h"
#include "kernel/text.h"
#include "process/epoll.h"
#include "process/io-wait.h"
#include "process/message.h"
#include "process/message-handle.h"
#include "process/pipe.h"
#include "process/task.h"
#include "user/include/mqueue.h"

namespace XOS::MiniOS::Detail {

/** @brief One name in a mount view. Unlink detaches the name before dropping its reference. */
struct NamedObject {
    char name_[64];
    unsigned root_;
    uintptr_t semaphore_;
    NamedObject* next_;
    MessageHandle* handles_;
    Message* first_;
    unsigned limit_;
    unsigned bytes_;
    unsigned count_;
    WaitQueue waiters_;
};

namespace {

using namespace Abi;
constinit NamedObject* g_names = nullptr;
constinit KernelObjectPool<NamedObject> g_objects;
constinit KernelObjectPool<MessageHandle> g_handles;
constinit KernelObjectPool<SemaphoreMapping> g_mappings;

/** @brief Reclaims only after unlink and the final independent open. */
void Destroy(NamedObject& object) noexcept {
    if (object.handles_) {
        return;
    }
    if (object.semaphore_) {
        ReleasePhysicalPage(object.semaphore_);
    }
    while (Message* message = object.first_) {
        object.first_ = message->next_;
        ReleaseKernelFrame(reinterpret_cast<uintptr_t>(message));
    }
    g_objects.Destroy(object);
}

void Unlink(NamedObject** link) noexcept {
    auto& object = **link;
    *link = object.next_;
    object.name_[0] = 0;
    Destroy(object);
}

void ReleaseQueue(OpenDescription& file) noexcept {
    auto& handle = static_cast<MessageHandle&>(file);
    auto& object = *handle.owner_;
    MessageHandle** link = &object.handles_;
    while (*link != &handle) {
        link = &(*link)->next_;
    }
    *link = handle.next_;
    g_handles.Destroy(handle);
    if (!object.name_[0]) {
        Destroy(object);
    }
}

int ReadName(Process& process, uintptr_t address, char (&name)[64]) noexcept {
    // The compatibility mq syscall ABI strips the leading slash in libc.
    const unsigned prefix = process.compat_abi_ ? 1 : 0;
    name[0] = '/';
    for (unsigned i = prefix; i < sizeof(name); ++i) {
        if (!process.space_.Read(name + i, address + (i - prefix), 1)) {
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

/** @brief Maps an existing frame or reuses its live mapping in this process. */
int64_t OpenSemaphore(Process& process, uintptr_t frame) noexcept {
    for (auto* alias = process.semaphores_; alias; alias = alias->next_) {
        if (alias->frame_ == frame && process.space_.SharedByte(alias->address_) == frame) {
            ++alias->references_;
            return alias->address_;
        }
    }
    auto* alias = g_mappings.Create();
    if (!alias) {
        return -kNoMemory;
    }
    const uintptr_t address = process.space_.FindFree(1);
    if (!address || !process.space_.MapSharedFrame(address, frame)) {
        g_mappings.Destroy(*alias);
        return -kNoMemory;
    }
    *alias = {address, frame, 1, process.semaphores_};
    process.semaphores_ = alias;
    return address;
}

int CloseSemaphore(Process& process, uintptr_t address) noexcept {
    for (auto** link = &process.semaphores_; *link; link = &(*link)->next_) {
        auto& alias = **link;
        if (alias.address_ != address || process.space_.SharedByte(address) != alias.frame_) {
            continue;
        }
        if (!--alias.references_) {
            process.space_.Unmap(address, 1);
            *link = alias.next_;
            g_mappings.Destroy(alias);
        }
        return 0;
    }
    return -kInvalid;
}

int OpenQueue(Process& process, NamedObject& object, unsigned flags) noexcept {
    auto* handle = g_handles.Create();
    if (!handle) {
        return -kNoMemory;
    }
    handle->kind_ = DescriptorKind::MESSAGE_QUEUE;
    handle->status_ = flags & (3 | kOpenNonblock);
    handle->release_ = ReleaseQueue;
    handle->owner_ = &object;
    const int fd = ClaimDescriptor(process, *handle, kCloseOnExec);
    if (fd < 0) {
        g_handles.Destroy(*handle);
        return fd;
    }
    handle->next_ = object.handles_;
    object.handles_ = handle;
    return fd;
}

/** @brief Publishes a new name only after its first mapping or descriptor succeeds. */
int64_t AccessName(Process& process, Syscall call, const uint64_t* args) noexcept {
    char name[64];
    if (int error = ReadName(process, args[0], name)) {
        return error;
    }
    const bool sem = call == Syscall::SEM_OPEN || call == Syscall::SEM_UNLINK;
    const bool remove = call == Syscall::SEM_UNLINK || call == Syscall::MQ_UNLINK;
    const unsigned flags = args[1];
    if (!remove && (flags & ~(kCreate | kExclusive | kOpenCloseOnExec |
                              (sem ? 0 : 3 | kOpenNonblock)) || (flags & 3) == 3)) {
        return -kInvalid;
    }
    auto** link = &g_names;
    while (*link && ((*link)->root_ != process.mount_root_ ||
                     !!(*link)->semaphore_ != sem || !MatchesText((*link)->name_, name))) {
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
    if (!object) {
        if (!(flags & kCreate)) {
            return -kNoEntry;
        }
        mq_attr attr{0, 10, 1024, 0};
        if (sem) {
            if (args[2] > INT32_MAX) {
                return -kInvalid;
            }
        } else if (args[2] && !process.space_.Read(&attr, args[2], sizeof(attr))) {
            return -kFault;
        }
        if (attr.mq_maxmsg <= 0 || attr.mq_maxmsg > 65536 ||
            attr.mq_msgsize <= 0 || attr.mq_msgsize > static_cast<long>(sizeof(Message::bytes_))) {
            return -kInvalid;
        }
        object = g_objects.Create();
        if (!object) {
            return -kNoMemory;
        }
        object->root_ = process.mount_root_;
        object->limit_ = attr.mq_maxmsg;
        object->bytes_ = attr.mq_msgsize;
        if (sem) {
            object->semaphore_ = ClaimPhysicalPage();
            if (!object->semaphore_) {
                Destroy(*object);
                return -kNoMemory;
            }
            auto* state = reinterpret_cast<uint64_t*>(object->semaphore_);
            __builtin_memset(state, 0, kPageSize);
            *state = (1ull << 63) | args[2];
        }
    }
    const int64_t result = sem ? OpenSemaphore(process, object->semaphore_) :
                                 OpenQueue(process, *object, flags);
    if (!*link) {
        if (result < 0) {
            Destroy(*object);
        } else {
            CopyText(object->name_, name);
            *link = object;
        }
    }
    return result;
}

void NotifyQueue(NamedObject& queue, unsigned events) noexcept {
    WakeIoWaiters(queue.waiters_);
    WakeIoWaiters(MultiplexedIoWaitQueue());
    for (auto* handle = queue.handles_; handle; handle = handle->next_) {
        if (handle->Watched()) {
            NotifyReadiness(*handle, events);
        }
    }
}

}  // namespace

uint16_t MessageEvents(const OpenDescription& description) noexcept {
    const auto& queue = *static_cast<const MessageHandle&>(description).owner_;
    return (queue.count_ ? Abi::kPollReadMask : 0) |
           (queue.count_ < queue.limit_ ? Abi::kPollWriteMask : 0);
}

WaitQueue& MessageWaiters(OpenDescription& description) noexcept {
    return static_cast<MessageHandle&>(description).owner_->waiters_;
}

void RemoveNamedIpc(unsigned root) noexcept {
    for (auto** link = &g_names; *link;) {
        if ((*link)->root_ == root) {
            Unlink(link);
        } else {
            link = &(*link)->next_;
        }
    }
}

void ForgetSemaphoreMappings(Process& process) noexcept {
    while (auto* alias = process.semaphores_) {
        process.semaphores_ = alias->next_;
        g_mappings.Destroy(*alias);
    }
}

bool CopySemaphoreMappings(Process& child, const Process& source) noexcept {
    for (auto* alias = source.semaphores_; alias; alias = alias->next_) {
        auto* entry = g_mappings.Create();
        if (!entry) {
            ForgetSemaphoreMappings(child);
            return false;
        }
        *entry = *alias;
        entry->next_ = child.semaphores_;
        child.semaphores_ = entry;
    }
    return true;
}

int64_t DispatchNamedIpc(Process& process, Abi::Syscall call, const uint64_t* args) noexcept {
    using namespace Abi;
    if (call == Syscall::SEM_CLOSE) {
        return CloseSemaphore(process, args[0]);
    }
    if (call == Syscall::SEM_OPEN || call == Syscall::SEM_UNLINK ||
        call == Syscall::MQ_OPEN || call == Syscall::MQ_UNLINK) {
        return AccessName(process, call, args);
    }
    auto* slot = ResolveDescriptor(process, args[0]);
    if (!slot || slot->Get()->kind_ != DescriptorKind::MESSAGE_QUEUE) {
        return -kBadDescriptor;
    }
    auto& handle = static_cast<MessageHandle&>(*slot->Get());
    auto& queue = *handle.owner_;
    if (call == Syscall::MQ_ATTR) {
        mq_attr old{handle.status_ & kOpenNonblock, queue.limit_, queue.bytes_, queue.count_};
        mq_attr next{};
        if ((args[1] && !process.space_.Read(&next, args[1], sizeof(next))) ||
            (args[2] && !process.space_.Write(args[2], &old, sizeof(old)))) {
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
    if (send && args[3] >= 32768) {
        return -kInvalid;
    }
    if (send ? args[2] > queue.bytes_ : args[2] < queue.bytes_) {
        return -kMessageSize;
    }
    if (send ? queue.count_ == queue.limit_ : !queue.count_) {
        return handle.status_ & kOpenNonblock ? -kAgain : kWaitForIo;
    }
    if (send) {
        const uintptr_t frame = ClaimKernelFrame();
        if (!frame) {
            return -kNoMemory;
        }
        auto* message = new (reinterpret_cast<void*>(frame)) Message;
        if (args[2] && !process.space_.Read(message->bytes_, args[1], args[2])) {
            ReleaseKernelFrame(frame);
            return -kFault;
        }
        message->size_ = args[2];
        message->priority_ = args[3];
        Message** link = &queue.first_;
        while (*link && (*link)->priority_ >= message->priority_) {
            link = &(*link)->next_;
        }
        message->next_ = *link;
        *link = message;
        ++queue.count_;
        NotifyQueue(queue, kPollReadMask);
        return 0;
    }
    Message& message = *queue.first_;
    if ((message.size_ && !process.space_.Write(args[1], message.bytes_, message.size_)) ||
        (args[3] && !process.space_.Write(args[3], &message.priority_, sizeof(unsigned)))) {
        return -kFault;
    }
    const unsigned size = message.size_;
    queue.first_ = message.next_;
    --queue.count_;
    ReleaseKernelFrame(reinterpret_cast<uintptr_t>(&message));
    NotifyQueue(queue, kPollWriteMask);
    return size;
}

}  // namespace XOS::MiniOS::Detail
