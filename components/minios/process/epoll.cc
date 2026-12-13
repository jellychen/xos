/**
 * @file epoll.cc
 * @brief Open-description observers with per-instance FIFO ready lists.
 */

#include "process/epoll.h"

#include "process/kqueue.h"

#include "process/epoll-watch.h"
#include "abi/file.h"
#include "abi/poll.h"
#include "arch/arm64/clock.h"
#include "kernel/frame-allocator.h"
#include "process/event-wait.h"
#include "net/ipv4.h"
#include "drivers/virtio-net.h"
#include "process/io-wait.h"
#include "process/io-ring.h"
#include "process/pipe.h"
#include "process/ready-queue.h"
#include "process/signal.h"
#include "process/subscription-list.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;
constexpr unsigned kExclusive = 1u << 28;
constexpr unsigned kWakeup    = 1u << 29;
constexpr unsigned kOneShot   = 1u << 30;
constexpr unsigned kEdge      = 1u << 31;
constexpr unsigned kAdd       = 1;
constexpr unsigned kDelete    = 2;
constexpr unsigned kModify    = 3;

/**
 * @brief compatibility AArch64 records include four bytes of padding before the opaque payload.
 */
struct Event {
    /**
     * @brief Readiness bits in the user event record.
     */
    uint32_t mask_;

    /**
     * @brief Alignment gap before the user payload.
     */
    uint32_t padding_;

    /**
     * @brief Opaque payload supplied when registering the watch.
     */
    uint64_t data_;
};

static_assert(sizeof(Event) == 16 && sizeof(epoll_params) == 8);

constinit KernelObjectPool<PollSet> g_sets;
constinit KernelObjectPool<Watch>   g_watches;
constinit Watch*                    g_peripherals = nullptr;

/**
 * @brief Identifies devices whose readiness is refreshed by a shared interrupt path.
 */
bool Peripheral(const OpenDescription& file) noexcept {
    switch (file.kind_) {
    case DescriptorKind::RING:
    case DescriptorKind::KQUEUE:
    case DescriptorKind::CONSOLE_IN:
    case DescriptorKind::PTY_MASTER:
    case DescriptorKind::PTY_SLAVE:
    case DescriptorKind::SOCKET:
    case DescriptorKind::STREAM:     return true;
    default:                         return false;
    }
}

/**
 * @brief Unlinks one queued record in constant time.
 */
void Dequeue(Watch& watch) noexcept {
    if (!watch.queued_) {
        return;
    }
    PollSet& set                                            = *watch.owner_;
    (watch.previous_ ? watch.previous_->next_ : set.first_) = watch.next_;
    (watch.next_ ? watch.next_->previous_ : set.last_)      = watch.previous_;
    watch.next_ = watch.previous_ = nullptr;
    watch.queued_                 = false;
    --set.ready_;
}

/**
 * @brief Coalesces repeated notifications and rotates level-triggered entries fairly.
 */
void Enqueue(Watch& watch) noexcept {
    if (watch.queued_) {
        return;
    }
    PollSet& set                                = *watch.owner_;
    watch.previous_                             = set.last_;
    (set.last_ ? set.last_->next_ : set.first_) = &watch;
    set.last_                                   = &watch;
    watch.queued_                               = true;
    ++set.ready_;
}

/**
 * @brief Reconciles sampled state and explicit producer notifications.
 */
void Update(Watch& watch, uint16_t posted, bool& armConsole, bool allow = true) noexcept {
    if (watch.disabled_) {
        return;
    }

    const uint16_t ready = DescriptionEvents(*watch.file_, watch.mask_, armConsole);
    const bool     edge  = (ready & (~watch.observed_ | posted)) != 0;
    watch.observed_      = ready;
    const bool queued    = watch.queued_;
    if (!ready) {
        Dequeue(watch);
    } else if (allow && (edge || !(watch.mask_ & kEdge))) {
        Enqueue(watch);
    }
    if (watch.queued_ && (!queued || edge)) {
        auto& waiters = watch.owner_->waiters_;
        if (waiters.first_) {
            /*
             * A single consumer owns each delivered edge. Level events can be shared.
             */
            if (watch.mask_ & (kEdge | kOneShot)) {
                SetThreadState(*waiters.first_, ThreadState::RUNNABLE);
            } else {
                WakeIoWaiters(waiters);
            }
        }
    }
    if (watch.owner_->Watched() && (queued != watch.queued_ || (edge && watch.queued_))) {
        NotifyReadiness(*watch.owner_, watch.queued_ ? kPollReadMask : 0);
    }
}

/**
 * @brief Drops membership without holding the target open.
 */
void Erase(Watch& watch) noexcept {
    auto& set = *watch.owner_;
    UnlinkSubscription<&Watch::member_, &Watch::member_link_>(watch);
    UnlinkSubscription<&Watch::observer_, &Watch::observer_link_>(watch);
    if (watch.peripheral_link_) {
        UnlinkSubscription<&Watch::peripheral_, &Watch::peripheral_link_>(watch);
    }
    Dequeue(watch);
    g_watches.Destroy(watch);
    NotifyReadiness(set, 0);
}

/**
 * @brief Releases all interest records on final epoll close.
 */
void Release(OpenDescription& file) noexcept {
    auto& set = static_cast<PollSet&>(file);
    while (set.direct_) {
        Erase(*set.direct_);
    }
    while (set.peripherals_) {
        Erase(*set.peripherals_);
    }
    while (set.nested_) {
        Erase(*set.nested_);
    }
    WakeIoWaiters(set.waiters_);
    g_sets.Destroy(set);
}

/**
 * @brief Adds, rearms or removes an interest keyed by the original fd and description.
 */
int Control(Process& process, PollSet& set, const uint64_t* args) noexcept {
    const unsigned op   = args[1];
    Descriptor*    slot = ResolveDescriptor(process, args[2]);
    if (!slot) {
        return -kBadDescriptor;
    }

    auto* file = slot->Get();
    if (file == &set || (op != kAdd && op != kDelete && op != kModify)) {
        return -kInvalid;
    }
    if (file->kind_ == DescriptorKind::FILE) {
        return -kPermission;
    }
    Event event{};
    if (op != kDelete && !process.space_.Read(&event, args[3], sizeof(event))) {
        return -kFault;
    }
    if ((event.mask_ & kExclusive) && (op != kAdd || file->kind_ == DescriptorKind::EPOLL ||
                                       (event.mask_ & ~(kExclusive | kWakeup | kEdge | kPollRead |
                                                        kPollWrite | kPollError | kPollHangup)))) {
        return -kInvalid;
    }
    Watch* watch = file->observers_;
    while (watch && (watch->owner_ != &set || watch->fd_ != args[2])) {
        watch = watch->observer_;
    }
    if (op == kAdd) {
        if (watch) {
            return -kExists;
        }
        if (!CanNest(set, *file)) {
            return -kLinkLoop;
        }
        watch = g_watches.Create();
        if (!watch) {
            return -kNoMemory;
        }

        watch->owner_ = &set;
        watch->file_  = file;
        watch->fd_    = args[2];
        InsertSubscription<&Watch::observer_, &Watch::observer_link_>(file->observers_, *watch);
        if (Peripheral(*file)) {
            InsertSubscription<&Watch::peripheral_, &Watch::peripheral_link_>(
                g_peripherals, *watch);
            InsertSubscription<&Watch::member_, &Watch::member_link_>(set.peripherals_, *watch);
        } else if (file->kind_ == DescriptorKind::EPOLL) {
            InsertSubscription<&Watch::member_, &Watch::member_link_>(set.nested_, *watch);
        } else {
            InsertSubscription<&Watch::member_, &Watch::member_link_>(set.direct_, *watch);
        }
    } else if (!watch) {
        return -kNoEntry;
    } else if (op == kDelete) {
        Erase(*watch);
        return 0;
    } else if (watch->mask_ & kExclusive) {
        return -kInvalid;
    }

    watch->mask_     = event.mask_;
    watch->data_     = event.data_;
    watch->disabled_ = false;
    watch->observed_ = 0;
    bool arm         = false;
    Update(*watch, 0, arm);
    if (watch->queued_) {
        WakeIoWaiters(MultiplexedIoWaitQueue());
    }
    return 0;
}

/**
 * @brief Polls only sets with network sources and bounds IRQ-masked work to one short burst.
 */
void BusyPoll(PollSet& set, Thread& thread) noexcept {
#if defined(MINIOS_CONFIGURED) && !MINIOS_MODULE_network
    return;
#endif
    const auto& settings = set.parameters_;
    if (!settings.busy_poll_usecs || set.ready_ || !GetEthernetAddress() ||
        DeliverableSignals(thread)) {
        return;
    }
    for (auto* item = set.peripherals_; item; item = item->member_) {
        if (item->disabled_ || (item->file_->kind_ != DescriptorKind::SOCKET &&
                                item->file_->kind_ != DescriptorKind::STREAM)) {
            continue;
        }

        const uint64_t cap    = settings.prefer_busy_poll ? 100 : 50;
        const uint64_t micros = settings.busy_poll_usecs < cap ? settings.busy_poll_usecs : cap;
        const uint64_t limit  = CounterNow() + micros * CounterInterval(1) / 1000000;
        const uint64_t end =
            thread.deadline_ && thread.deadline_ < limit ? thread.deadline_ : limit;
        while (CounterNow() < end && !set.ready_) {
            if (PollNetwork(settings.busy_poll_budget)) {
                WakeIo();
                break;
            }
        }
        break;
    }
}

/**
 * @brief Waits using a restart-stable deadline and copies only ready records.
 */
int Wait(Thread& thread, PollSet& set, const uint64_t* args, bool precise) noexcept {
    const int count = static_cast<int>(args[2]);
    if (count <= 0 || count > static_cast<int>(INT32_MAX / sizeof(Event))) {
        return -kInvalid;
    }

    const bool immediate = !precise && static_cast<int>(args[3]) == 0;
    if (precise) {
        if (int error = ReadWaitDeadline(thread, args[3])) {
            return error;
        }
    } else {
        const int ms = static_cast<int>(args[3]);
        if (ms > 0 && !thread.deadline_ &&
            !ClockDeadline({ms / 1000, ms % 1000 * 1000000}, false, thread.deadline_)) {
            return -kOverflow;
        }
    }
    if (int error = SetTemporarySignalMask(thread, args[4], args[5])) {
        return error;
    }
    bool arm = false;
    if (set.nested_ && g_peripherals) {
        RefreshPeripheralEvents();
    }
    if (set.peripherals_ || set.nested_) {
        EpollEvents(set, arm);
        if (!immediate) {
            BusyPoll(set, thread);
        }
    }
    int      copied    = 0;
    unsigned remaining = set.ready_;
    while (remaining-- && set.first_ && copied < count) {
        Watch& watch = *set.first_;

        /*
         * Direct producers publish all transitions under the same serializer.
         * Devices and nested pollers can also change while sampling other sources.
         */
        const uint16_t ready = (watch.peripheral_link_ || (watch.mask_ & kExclusive) ||
                                watch.file_->kind_ == DescriptorKind::EPOLL)
                                   ? DescriptionEvents(*watch.file_, watch.mask_, arm)
                                   : watch.observed_;
        watch.observed_      = ready;
        if (!ready) {
            Dequeue(watch);
            continue;
        }

        const Event     event{ready, 0, watch.data_};
        const uintptr_t address = args[1] + sizeof(Event) * copied;
        if (address < args[1] || !thread.process_->space_.Write(address, &event, sizeof(event))) {
            return copied ? copied : -kFault;
        }
        ++copied;
        Dequeue(watch);
        if (watch.mask_ & kOneShot) {
            watch.disabled_ = true;
        } else if (!(watch.mask_ & kEdge)) {
            Enqueue(watch);
        }
    }
    if (!set.ready_ && set.Watched()) {
        NotifyReadiness(set, 0);
    }
    if (copied) {
        return copied;
    }

    /*
     * Keep the temporary signal mask installed until an interrupting signal is handled.
     */
    const bool wait = immediate ? DeliverableSignals(thread) != 0 : WaitForReadiness(thread, arm);
    return wait ? kWaitForIo : 0;
}

}  // namespace

int ControlEpollPolling(
    Process&         process,
    OpenDescription& file,
    unsigned         request,
    uintptr_t        address) noexcept {
    auto& params = static_cast<PollSet&>(file).parameters_;
    if (request == EPIOCGPARAMS) {
        return process.space_.Write(address, &params, sizeof(params)) ? 0 : -kFault;
    }
    if (request != EPIOCSPARAMS) {
        return -kNotTty;
    }
    epoll_params input;
    if (!process.space_.Read(&input, address, sizeof(input))) {
        return -kFault;
    }
    if (input.busy_poll_usecs > INT32_MAX || input.prefer_busy_poll > 1 || input.__pad) {
        return -kInvalid;
    }
    if (input.busy_poll_budget > 64) {
        return -kPermission;
    }
    params = input;
    return 0;
}

WaitQueue& EpollWaitQueue(OpenDescription& file) noexcept {
    return static_cast<PollSet&>(file).waiters_;
}

void PublishEpoll(OpenDescription& file, uint16_t events) noexcept {
    if (!file.observers_) {
        return;
    }
    bool   arm      = false;
    Watch* selected = nullptr;
    for (auto* watch = file.observers_; watch; watch = watch->observer_) {
        if (watch->mask_ & kExclusive) {
            if ((!events || (events & (watch->mask_ | kPollAlways))) &&
                (!selected ||
                 (!selected->owner_->waiters_.first_ && watch->owner_->waiters_.first_))) {
                selected = watch;
            }
        } else {
            Update(*watch, events, arm);
        }
    }
    if (selected) {
        for (auto* watch = file.observers_; watch; watch = watch->observer_) {
            if (watch->mask_ & kExclusive) {
                Update(*watch, events, arm, watch == selected);
            }
        }
    }
}

void ForgetEpoll(OpenDescription& file) noexcept {
    while (file.observers_) {
        Erase(*file.observers_);
    }
}

void RefreshPeripheralEvents() noexcept {
    bool arm = false;
    for (auto* watch = g_peripherals; watch; watch = watch->peripheral_) {
        Update(*watch, 0, arm);
    }
}

uint16_t EpollEvents(OpenDescription& file, bool& armConsole) noexcept {
    auto& set = static_cast<PollSet&>(file);
    for (auto* it = set.peripherals_; it; it = it->member_) {
        Update(*it, 0, armConsole);
    }
    if (set.nested_ && g_peripherals && !set.first_) {
        /*
         * An inner console subscription must arm input even when its parent sleeps.
         */
        armConsole = true;
    }
    return set.first_ ? kPollReadMask : 0;
}

int DispatchEpoll(Thread& thread, Syscall call, const uint64_t* args) noexcept {
    Process& process = *thread.process_;
    if (call == Syscall::EPOLL_CREATE) {
        if (args[0] & ~uint64_t{kOpenCloseOnExec}) {
            return -kInvalid;
        }

        auto* set = g_sets.Create();
        if (!set) {
            return -kNoMemory;
        }

        set->kind_    = DescriptorKind::EPOLL;
        set->release_ = Release;
        set->status_  = kReadWrite;
        const int fd  = ClaimDescriptor(process, *set, args[0] ? kCloseOnExec : 0);
        if (fd < 0) {
            g_sets.Destroy(*set);
        }
        return fd;
    }

    auto* slot = ResolveDescriptor(process, args[0]);
    if (!slot || slot->Get()->kind_ != DescriptorKind::EPOLL) {
        return slot ? -kInvalid : -kBadDescriptor;
    }

    auto& set = static_cast<PollSet&>(*slot->Get());
    return call == Syscall::EPOLL_CTL ? Control(process, set, args)
                                      : Wait(thread, set, args, call == Syscall::EPOLL_PWAIT2);
}

}  // namespace XOS::MiniOS::Detail
