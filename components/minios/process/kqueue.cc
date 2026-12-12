/**
 * @file kqueue.cc
 * @brief Descriptor-backed kernel event queues with persistent weak subscriptions.
 */
#include "process/kqueue.h"

#include "abi/file.h"
#include "abi/poll.h"
#include "abi/syscall.h"
#include "arch/arm64/clock.h"
#include "fs/file-system.h"
#include "fs/node.h"
#include "net/tcp-socket.h"
#include "kernel/frame-allocator.h"
#include "net/socket.h"
#include "process/epoll-watch.h"
#include "process/epoll.h"
#include "process/event-wait.h"
#include "process/io-wait.h"
#include "process/kqueue-set.h"
#include "net/local-socket.h"
#include "process/pipe.h"
#include "process/subscription-list.h"
#include "process/task.h"
#include "user/include/sys/event.h"

namespace XOS::MiniOS::Detail {

using Record = struct kevent;
static_assert(sizeof(Record) == 32);

/**
 * @brief User and timer notes have no descriptor target.
 */
struct Knote {
    Record           event_;
    Kqueue*          queue_;
    Process*         owner_;
    OpenDescription* file_;
    /**
     * @brief Intrusive indices for queue membership, target, and optional clock or inode.
     */
    Knote*  member_;
    Knote** member_link_;
    Knote*  observer_;
    Knote** observer_link_;
    Knote*  sampled_;
    Knote** sampled_link_;
    /**
     * @brief FIFO links used only while this note is ready.
     */
    Knote* previous_;
    Knote* next_;
    /**
     * @brief Expiration and recurrence in physical counter ticks.
     */
    uint64_t deadline_;
    uint64_t interval_;
    intptr_t available_;
    uint32_t vnode_mask_;
    uint16_t observed_;
    bool     queued_;
    bool     disabled_;
    bool     triggered_;
};

namespace {
using namespace Abi;
constexpr unsigned                 kDepth = 5;
constinit KernelObjectPool<Kqueue> g_queues;
constinit KernelObjectPool<Knote>  g_notes;
// Direct producers use file->notes_. Only clocks and sources without full notifications need
// sampling.
constinit Knote* g_sampled = nullptr;
// Inode lists and the periodic sampler use disjoint sets of registrations.
static_assert(kInodeCount <= 64);
constinit Knote*   g_vnodes[kInodeCount]{};
constinit uint64_t g_observedVnodes = 0;
constinit unsigned g_consoleSources = 0;

/**
 * @brief Identifies interests which may need a serial receive interrupt.
 */
bool MayReadConsole(const Knote& note) noexcept {
    return note.file_ && note.event_.filter == EVFILT_READ &&
           (note.file_->kind_ == DescriptorKind::CONSOLE_IN ||
            note.file_->kind_ == DescriptorKind::EPOLL);
}

/**
 * @brief Checks whether the target participates in synchronous queue propagation.
 */
bool IsEventQueue(const OpenDescription& file) noexcept {
    return file.kind_ == DescriptorKind::KQUEUE || file.kind_ == DescriptorKind::EPOLL;
}

/**
 * @brief Bounds synchronous notification chains, including alternating queue types.
 */
unsigned
Depth(OpenDescription& file, OpenDescription& forbidden, bool parents, unsigned depth) noexcept {
    if (&file == &forbidden || depth > kDepth) {
        return kDepth + 1;
    }
    unsigned longest = depth;
    auto     visit   = [&](OpenDescription& adjacent) {
        const auto length = Depth(adjacent, forbidden, parents, depth + 1);
        if (length > longest) {
            longest = length;
        }
    };
    if (parents) {
        for (auto* it = file.observers_; it && longest <= kDepth; it = it->observer_) {
            visit(*it->owner_);
        }
        for (auto* it = file.notes_; it && longest <= kDepth; it = it->observer_) {
            visit(*it->queue_);
        }
    } else if (file.kind_ == DescriptorKind::EPOLL) {
        auto& set = static_cast<PollSet&>(file);
        for (auto* it = set.nested_; it && longest <= kDepth; it = it->member_) {
            visit(*it->file_);
        }
        for (auto* it = set.peripherals_; it && longest <= kDepth; it = it->member_) {
            if (IsEventQueue(*it->file_)) {
                visit(*it->file_);
            }
        }
    } else {
        for (auto* it = static_cast<Kqueue&>(file).members_; it && longest <= kDepth;
             it       = it->member_) {
            if (it->file_ && IsEventQueue(*it->file_)) {
                visit(*it->file_);
            }
        }
    }
    return longest;
}

/**
 * @brief Removes a ready note while retaining its source registration.
 */
void Dequeue(Knote& note) noexcept {
    if (!note.queued_) {
        return;
    }
    auto& queue                                             = *note.queue_;
    (note.previous_ ? note.previous_->next_ : queue.first_) = note.next_;
    (note.next_ ? note.next_->previous_ : queue.last_)      = note.previous_;
    note.queued_                                            = false;
    --queue.ready_;
}

/**
 * @brief Coalesces repeated notifications until delivery.
 */
void Enqueue(Knote& note) noexcept {
    if (note.queued_ || note.disabled_) {
        return;
    }
    auto& queue                                       = *note.queue_;
    note.previous_                                    = queue.last_;
    note.next_                                        = nullptr;
    (queue.last_ ? queue.last_->next_ : queue.first_) = &note;
    queue.last_                                       = &note;
    note.queued_                                      = true;
    ++queue.ready_;
}

/**
 * @brief Propagates queue changes after a registration or delivery batch.
 */
void Publish(Kqueue& queue, unsigned previous) noexcept {
    if (queue.ready_ == previous) {
        return;
    }
    if (queue.ready_ > previous) {
        WakeIoWaiters(queue.waiters_);
        WakeIoWaiters(MultiplexedIoWaitQueue());
    }
    NotifyReadiness(queue, queue.ready_ > previous ? kPollReadMask : 0);
}

/**
 * @brief Removes all indices before a note is reused or released.
 */
void Detach(Knote& note) noexcept {
    Dequeue(note);
    UnlinkSubscription<&Knote::member_, &Knote::member_link_>(note);
    if (note.file_) {
        UnlinkSubscription<&Knote::observer_, &Knote::observer_link_>(note);
    }
    if (note.sampled_link_) {
        UnlinkSubscription<&Knote::sampled_, &Knote::sampled_link_>(note);
        if (note.event_.filter == EVFILT_VNODE) {
            const unsigned inode = FileInode(*note.file_);
            if (!g_vnodes[inode]) {
                g_observedVnodes &= ~(uint64_t{1} << inode);
            }
        }
    }
    if (MayReadConsole(note)) {
        --g_consoleSources;
    }
}

/**
 * @brief Releases a registration and its backing storage.
 */
void Erase(Knote& note) noexcept {
    Detach(note);
    g_notes.Destroy(note);
}

/**
 * @brief Closes the last queue alias and detaches all remaining subscriptions.
 */
void Release(OpenDescription& file) noexcept {
    auto& queue = static_cast<Kqueue&>(file);
    while (queue.members_) {
        Erase(*queue.members_);
    }
    WakeIoWaiters(queue.waiters_);
    g_queues.Destroy(queue);
}

/**
 * @brief Returns bytes or ready item count where available, otherwise a readiness indicator.
 */
intptr_t Available(OpenDescription& file, bool read, uint16_t ready) noexcept {
    if (!(ready & (read ? kPollReadMask : kPollWriteMask))) {
        return 0;
    }
    switch (file.kind_) {
    case DescriptorKind::LOCAL_SOCKET: return LocalAvailable(file, read);
    case DescriptorKind::PIPE_READ:
    case DescriptorKind::PIPE_WRITE: return PipeAvailable(file);
    case DescriptorKind::FILE:       return read ? FileRemaining(file) : 1;
    case DescriptorKind::STREAM:     return TcpAvailable(file, read);
    case DescriptorKind::SOCKET:     return read ? DatagramLength(file) : 1;
    case DescriptorKind::EVENT:
    case DescriptorKind::TIMER:      return sizeof(uint64_t);
    case DescriptorKind::KQUEUE:     return static_cast<Kqueue&>(file).ready_;
    case DescriptorKind::EPOLL:      return static_cast<PollSet&>(file).ready_;
    default:                         return 1;
    }
}

/**
 * @brief Tracks edges separately from queued state so a drain rearms EV_CLEAR.
 */
void Sample(Knote& note, uint16_t posted, uint64_t now) noexcept {
    if (note.disabled_) {
        return;
    }
    if (note.event_.filter == EVFILT_VNODE) {
        if (note.event_.fflags) {
            Enqueue(note);
        }
    } else if (note.file_) {
        bool       arm   = false;
        const bool read  = note.event_.filter == EVFILT_READ;
        const auto mask  = read ? kPollReadMask | kPollPeerClosed : kPollWriteMask;
        const auto ready = DescriptionEvents(*note.file_, mask, arm);
        const auto count = Available(*note.file_, read, ready);
        if (!ready) {
            Dequeue(note);
        } else if (
            !(note.event_.flags & EV_CLEAR) || (ready & (~note.observed_ | posted)) ||
            count > note.available_) {
            Enqueue(note);
        }
        note.observed_  = ready;
        note.available_ = count;
    } else if (note.event_.filter == EVFILT_TIMER) {
        if (note.deadline_ && now >= note.deadline_) {
            const uint64_t elapsed = 1 + (now - note.deadline_) / note.interval_;
            const uint64_t room    = INTPTR_MAX - note.event_.data;
            note.event_.data += elapsed > room ? room : elapsed;
            uint64_t elapsedTicks;
            if ((note.event_.flags & EV_ONESHOT) ||
                __builtin_mul_overflow(elapsed, note.interval_, &elapsedTicks) ||
                __builtin_add_overflow(note.deadline_, elapsedTicks, &note.deadline_)) {
                note.deadline_ = 0;
            }
        }
        if (note.event_.data) {
            Enqueue(note);
        }
    } else if (note.triggered_) {
        Enqueue(note);
    }
}

/**
 * @brief Reconciles one source and wakes waiters on changes.
 */
void Refresh(Knote& note, uint16_t posted, uint64_t now) noexcept {
    auto&      queue    = *note.queue_;
    const auto previous = queue.ready_;
    Sample(note, posted, now);
    Publish(queue, previous);
}

/**
 * @brief Rounds sub-tick intervals up and rejects deadlines beyond counter range.
 */
int Interval(const Record& change, uint64_t now, uint64_t& ticks) noexcept {
    unsigned scale;
    switch (change.fflags) {
    case 0:             scale = 1000; break;
    case NOTE_SECONDS:  scale = 1; break;
    case NOTE_USECONDS: scale = 1000000; break;
    case NOTE_NSECONDS: scale = 1000000000; break;
    default:            return -kInvalid;
    }
    if (change.data <= 0) {
        return -kInvalid;
    }
    const uint64_t frequency = CounterInterval(1);
    const uint64_t value     = change.data;
    const uint64_t fraction  = (value % scale * frequency + scale - 1) / scale;
    if (fraction > UINT64_MAX - now || value / scale > (UINT64_MAX - now - fraction) / frequency) {
        return -kOverflow;
    }
    ticks = value / scale * frequency + fraction;
    return 0;
}

/**
 * @brief Applies the user-defined bit operation independently of triggering an event.
 */
void Trigger(Knote& note, uint32_t flags) noexcept {
    const uint32_t bits = flags & NOTE_FFLAGSMASK;
    switch (flags & NOTE_FFCTRLMASK) {
    case NOTE_FFCOPY: note.event_.fflags = bits; break;
    case NOTE_FFAND:  note.event_.fflags &= bits; break;
    case NOTE_FFOR:   note.event_.fflags |= bits; break;
    }
    note.triggered_ |= (flags & NOTE_TRIGGER) != 0;
}

/**
 * @brief Identifies sources without a complete set of direct producer callbacks.
 */
bool NeedsSampling(const OpenDescription* file) noexcept {
    if (!file) {
        return false;
    }
    switch (file->kind_) {
    case DescriptorKind::CONSOLE_IN:
    case DescriptorKind::FILE:
    case DescriptorKind::SOCKET:
    case DescriptorKind::STREAM:
    case DescriptorKind::PTY_MASTER:
    case DescriptorKind::PTY_SLAVE:
    case DescriptorKind::RING:       return true;
    default:                         return false;
    }
}

/**
 * @brief Validates a replacement fully before detaching the previous subscription.
 */
int Change(Process& process, Kqueue& queue, const Record& change) noexcept {
    const unsigned flags = change.flags;
    if ((flags & ~0xffu) || ((flags & EV_ADD) && (flags & EV_DELETE)) ||
        ((flags & EV_DISABLE) && (flags & EV_ENABLE))) {
        return -kInvalid;
    }
    const uint64_t   now      = CounterNow();
    uint64_t         interval = 0;
    OpenDescription* file     = nullptr;
    switch (change.filter) {
    case EVFILT_READ:
    case EVFILT_VNODE:
    case EVFILT_WRITE: {
        auto* slot = ResolveDescriptor(process, change.ident);
        if (!slot) {
            return -kBadDescriptor;
        }
        file = slot->Get();
        if (file == &queue) {
            return -kInvalid;
        }
        if (change.filter == EVFILT_VNODE) {
            if (file->kind_ != DescriptorKind::FILE ||
                (change.fflags & ~(NOTE_WRITE | NOTE_EXTEND | NOTE_DELETE | NOTE_RENAME))) {
                return -kUnsupported;
            }
            break;
        }
        if (change.fflags) {
            return -kUnsupported;
        }
        if ((flags & EV_ADD) && !CanNest(queue, *file)) {
            return -kLinkLoop;
        }
        break;
    }
    case EVFILT_TIMER:
        if (flags & EV_ADD) {
            if (int status = Interval(change, now, interval)) {
                return status;
            }
        }
        break;
    case EVFILT_USER:
        if (change.fflags & ~(NOTE_TRIGGER | NOTE_FFCTRLMASK | NOTE_FFLAGSMASK)) {
            return -kInvalid;
        }
        break;
    default: return -kUnsupported;
    }
    Knote* note = queue.members_;
    while (note && (note->event_.ident != change.ident || note->event_.filter != change.filter)) {
        note = note->member_;
    }
    const auto previous = queue.ready_;
    if (!(flags & EV_ADD)) {
        if (!note || note->file_ != file) {
            return -kNoEntry;
        }
        if (flags & EV_DELETE) {
            Erase(*note);
            Publish(queue, previous);
            return 0;
        }
    } else {
        if (note) {
            Detach(*note);
            *note = {};
        } else {
            note = g_notes.Create();
            if (!note) {
                return -kNoMemory;
            }
        }
        note->event_ = change;
        note->event_.flags &= EV_CLEAR | EV_ONESHOT | EV_DISPATCH;
        note->event_.fflags = 0;
        note->queue_        = &queue;
        note->owner_        = &process;
        note->file_         = file;
        InsertSubscription<&Knote::member_, &Knote::member_link_>(queue.members_, *note);
        if (file) {
            InsertSubscription<&Knote::observer_, &Knote::observer_link_>(file->notes_, *note);
        }
        if (interval) {
            note->event_.flags |= EV_CLEAR;
            note->event_.data = 0;
            note->deadline_   = now + interval;
            note->interval_   = interval;
        }
        if (MayReadConsole(*note)) {
            ++g_consoleSources;
        }
        if (change.filter == EVFILT_VNODE) {
            note->vnode_mask_    = change.fflags;
            const unsigned inode = FileInode(*file);
            if (inode < kInodeCount) {
                // Changes made before registration belong only to earlier observers.
                ObserveFilePages(inode);
                g_observedVnodes |= uint64_t{1} << inode;
                InsertSubscription<&Knote::sampled_, &Knote::sampled_link_>(g_vnodes[inode], *note);
            }
        } else if (interval || NeedsSampling(file)) {
            InsertSubscription<&Knote::sampled_, &Knote::sampled_link_>(g_sampled, *note);
        }
    }
    if (flags & EV_DISABLE) {
        note->disabled_ = true;
        Dequeue(*note);
    } else if (flags & EV_ENABLE) {
        note->disabled_ = false;
        note->observed_ = 0;
    }
    if (change.filter == EVFILT_USER) {
        Trigger(*note, change.fflags);
    }
    Sample(*note, 0, now);
    Publish(queue, previous);
    return 0;
}

/**
 * @brief Returns each ready registration at most once per call, rotating persistent levels.
 */
int Deliver(Process& process, Kqueue& queue, uintptr_t output, unsigned capacity) noexcept {
    const auto previous = queue.ready_;
    unsigned   sent     = 0;
    while (sent < capacity && sent < previous && queue.first_) {
        auto&  note   = *queue.first_;
        Record result = note.event_;
        if (note.file_) {
            result.data = note.available_;
            if (note.observed_ & (kPollHangup | kPollPeerClosed | kPollError)) {
                result.flags |= EV_EOF;
            }
        }
        if (!process.space_.WriteDirect(output + sent * sizeof(Record), &result, sizeof(result))) {
            Publish(queue, previous);
            return sent ? static_cast<int>(sent) : -kFault;
        }
        ++sent;
        Dequeue(note);
        if (result.flags & EV_ONESHOT) {
            Erase(note);
            continue;
        }
        if (result.flags & EV_CLEAR) {
            note.triggered_ = false;
            if (result.filter == EVFILT_VNODE) {
                note.event_.fflags = 0;
            }
            if (result.filter == EVFILT_TIMER) {
                note.event_.data = 0;
            }
        }
        if (result.flags & EV_DISPATCH) {
            note.disabled_ = true;
        } else if (!(result.flags & EV_CLEAR)) {
            Enqueue(note);
        }
    }
    Publish(queue, previous);
    return sent;
}
}  // namespace

/**
 * @brief Checks for loops and excessive depth across both queue types.
 */
bool CanNest(OpenDescription& parent, OpenDescription& child) noexcept {
    return !IsEventQueue(child) ||
           Depth(child, parent, false, 1) + Depth(parent, child, true, 1) <= kDepth;
}

/**
 * @brief Opens a descriptor-backed event queue.
 */
int CreateKqueue(Process& process) noexcept {
    auto* queue = g_queues.Create();
    if (!queue) {
        return -kNoMemory;
    }
    queue->kind_    = DescriptorKind::KQUEUE;
    queue->release_ = Release;
    queue->status_  = kReadWrite;
    const int fd    = ClaimDescriptor(process, *queue);
    if (fd < 0) {
        g_queues.Destroy(*queue);
    }
    return fd;
}

/**
 * @brief Publishes direct producer changes through reverse subscription links.
 */
void NotifyKqueue(OpenDescription& file, uint16_t posted) noexcept {
    for (auto* note = file.notes_; note; note = note->observer_) {
        Refresh(*note, posted, 0);
    }
}

/**
 * @brief Removes weak subscriptions on close, including individual aliases.
 */
void ForgetKqueueSource(OpenDescription& file, Process* owner, unsigned fd) noexcept {
    for (auto* note = file.notes_; note;) {
        auto* next = note->observer_;
        if (!owner || (note->owner_ == owner && note->event_.ident == fd)) {
            auto&      queue    = *note->queue_;
            const auto previous = queue.ready_;
            Erase(*note);
            Publish(queue, previous);
        }
        note = next;
    }
}

uint64_t ObservedVnodes() noexcept {
    return g_observedVnodes;
}

/**
 * @brief Coalesces changes across independent descriptors for the same inode.
 */
void NotifyVnode(unsigned inode, uint32_t changes) noexcept {
    if (inode >= kInodeCount) {
        return;
    }
    for (auto* note = g_vnodes[inode]; note; note = note->sampled_) {
        note->event_.fflags |= changes & note->vnode_mask_;
        Refresh(*note, 0, 0);
    }
}

/**
 * @brief Samples peripheral sources and returns the next active timer deadline.
 */
uint64_t RefreshKqueues() noexcept {
    if (!g_sampled) {
        return 0;
    }
    const auto now      = CounterNow();
    uint64_t   earliest = 0;
    for (auto* note = g_sampled; note; note = note->sampled_) {
        Refresh(*note, 0, now);
        if (!note->queued_ && !note->disabled_ && note->deadline_ &&
            (!earliest || note->deadline_ < earliest)) {
            earliest = note->deadline_;
        }
    }
    return earliest;
}

/**
 * @brief Returns the private queue of sleeping kevent callers.
 */
WaitQueue& KqueueWaitQueue(OpenDescription& file) noexcept {
    return static_cast<Kqueue&>(file).waiters_;
}

/**
 * @brief Returns cached readiness to any descriptor multiplexer.
 */
uint16_t KqueueEvents(OpenDescription& file, bool& armConsole) noexcept {
    auto& queue = static_cast<Kqueue&>(file);
    if (!queue.first_ && g_consoleSources) {
        armConsole = true;
    }
    return queue.first_ ? kPollReadMask : 0;
}

/**
 * @brief Applies a batch once and retrieves ready records across scheduler retries.
 */
int WaitKqueue(Thread& thread, const uint64_t* args, bool retry) noexcept {
    auto& process = *thread.process_;
    auto* slot    = ResolveDescriptor(process, args[0]);
    if (!slot || slot->Get()->kind_ != DescriptorKind::KQUEUE) {
        return slot ? -kInvalid : -kBadDescriptor;
    }
    auto& queue = static_cast<Kqueue&>(*slot->Get());
    if (args[2] > INT32_MAX / sizeof(Record) || args[4] > INT32_MAX / sizeof(Record)) {
        return -kInvalid;
    }
    const unsigned count    = retry ? 0 : args[2];
    const unsigned capacity = args[4];
    if ((count &&
         !process.space_.Allows(args[1], count * sizeof(Record), MemoryAccess::READ_ONLY)) ||
        (capacity && !process.space_.PrepareWrite(args[3], capacity * sizeof(Record)))) {
        return -kFault;
    }
    if (capacity) {
        if (int status = ReadWaitDeadline(thread, args[5])) {
            return status;
        }
    }
    unsigned receipts = 0;
    for (unsigned i = 0; i < count; ++i) {
        Record change;
        if (!process.space_.Read(&change, args[1] + i * sizeof(Record), sizeof(change))) {
            return -kFault;
        }
        if ((change.flags & EV_RECEIPT) && receipts == capacity) {
            return receipts ? static_cast<int>(receipts) : -kInvalid;
        }
        const int status = Change(process, queue, change);
        if (status || (change.flags & EV_RECEIPT)) {
            if (receipts == capacity) {
                return status;
            }
            change.flags = EV_ERROR;
            change.data  = -status;
            if (!process.space_.WriteDirect(
                    args[3] + receipts * sizeof(Record), &change, sizeof(change))) {
                return -kFault;
            }
            ++receipts;
        }
    }
    if (receipts || !capacity) {
        return receipts;
    }
    RefreshKqueues();
    const int sent = Deliver(process, queue, args[3], capacity);
    return !sent && WaitForReadiness(thread, g_consoleSources != 0) ? kWaitForIo : sent;
}

}  // namespace XOS::MiniOS::Detail
