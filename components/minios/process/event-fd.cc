/**
 * @file event-fd.cc
 * @brief Event counters and lazy periodic timer accounting on the physical counter.
 */

#include "process/event-fd.h"

#include "abi/file.h"
#include "abi/timer-spec.h"
#include "abi/poll.h"
#include "arch/arm64/clock.h"
#include "kernel/frame-allocator.h"
#include "process/epoll.h"
#include "process/io-wait.h"
#include "process/pipe.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

/**
 * @brief Shared open-file state, independent of the creating process.
 */
struct Counter : OpenDescription {
    /**
     * @brief Accumulated counter value available for reading.
     */
    uint64_t value_;

    /**
     * @brief Whether a read consumes a single unit.
     */
    bool semaphore_;

    /**
     * @brief Clock selected for timer operations.
     */
    int clock_;

    /**
     * @brief Counter deadline for the next expiration.
     */
    uint64_t expires_;

    /**
     * @brief Counter ticks between periodic expirations.
     */
    uint64_t period_;

    /**
     * @brief Requested reload interval in user time units.
     */
    TimeValue interval_;

    /**
     * @brief Next counter in the timer list.
     */
    Counter* next_;

    /**
     * @brief Slot referencing this counter for removal.
     */
    Counter** link_;

    /**
     * @brief Threads blocked on counter readiness.
     */
    WaitQueue waiters_;
};

constinit KernelObjectPool<Counter> g_counters;

/*
 * Separate time domains avoid walking every live timer on resume.
 */
constinit Counter* g_monotonic = nullptr;
constinit Counter* g_boot      = nullptr;

uint64_t TimerNow(const Counter& timer) noexcept {
    return CounterNow() + (timer.clock_ == kClockMonotonic ? 0 : SuspendedTicks());
}

/**
 * @brief Notifies direct waiters and subscribed multiplexers without waking unrelated devices.
 */
void Changed(Counter& counter, uint16_t bits) noexcept {
    if (counter.Watched()) {
        NotifyReadiness(counter, bits);
    }
    if (counter.waiters_.first_) {
        WakeIoWaiters(counter.waiters_);
    }
    auto& multiplexed = MultiplexedIoWaitQueue();
    if (multiplexed.first_) {
        WakeIoWaiters(multiplexed);
    }
}

/**
 * @brief Removes a timer from the ordered list before changing its deadline.
 */
void Unlink(Counter& timer) noexcept {
    if (!timer.link_) {
        return;
    }
    *timer.link_ = timer.next_;
    if (timer.next_) {
        timer.next_->link_ = timer.link_;
    }
    timer.next_ = nullptr;
    timer.link_ = nullptr;
}

/**
 * @brief Queues the next expiration when the counter has no pending ticks.
 */
void Arm(Counter& timer) noexcept {
    if (!timer.expires_ || timer.value_) {
        return;
    }
    Counter** link = timer.clock_ == kClockMonotonic ? &g_monotonic : &g_boot;
    while (*link && (*link)->expires_ <= timer.expires_) {
        link = &(*link)->next_;
    }
    timer.link_ = link;
    timer.next_ = *link;
    if (timer.next_) {
        timer.next_->link_ = &timer.next_;
    }
    *link = &timer;
}

/**
 * @brief Makes periodic overruns visible without scheduling interrupts for unread ticks.
 */
void Expire(Counter& timer, uint64_t now) noexcept {
    if (timer.expires_ && timer.expires_ <= now) {
        const bool first = !timer.value_;
        Unlink(timer);
        const uint64_t ticks = timer.period_ ? 1 + (now - timer.expires_) / timer.period_ : 1;
        timer.value_ += ticks;
        uint64_t delta;
        if (!timer.period_ || __builtin_mul_overflow(ticks, timer.period_, &delta) ||
            __builtin_add_overflow(timer.expires_, delta, &timer.expires_)) {
            timer.expires_ = 0;
        }
        if (first) {
            Changed(timer, kPollReadMask);
        }
    }
}

/**
 * @brief Removes any scheduled notification on last close.
 */
void Release(OpenDescription& file) noexcept {
    auto& counter = static_cast<Counter&>(file);
    if (file.kind_ == DescriptorKind::TIMER) {
        Unlink(counter);
    }
    WakeIoWaiters(counter.waiters_);
    g_counters.Destroy(counter);
}

/**
 * @brief Opens a counter with compatibility flag validation and shared status flags.
 */
int Create(Process& process, bool timer, const uint64_t* args) noexcept {
    const unsigned flags = args[1];
    const int      clock = static_cast<int>(args[0]);
    if ((flags & ~(kOpenCloseOnExec | kOpenNonblock | (timer ? 0u : 1u))) ||
        (timer && clock != kClockMonotonic && clock != kClockRealtime && clock != kClockBoottime)) {
        return -kInvalid;
    }

    auto* counter = g_counters.Create();
    if (!counter) {
        return -kNoMemory;
    }

    counter->kind_      = timer ? DescriptorKind::TIMER : DescriptorKind::EVENT;
    counter->status_    = kReadWrite | (flags & kOpenNonblock);
    counter->release_   = Release;
    counter->clock_     = clock;
    counter->semaphore_ = flags & 1;
    counter->value_     = timer ? 0 : static_cast<unsigned>(args[0]);
    const int fd = ClaimDescriptor(process, *counter, flags & kOpenCloseOnExec ? kCloseOnExec : 0);
    if (fd < 0) {
        g_counters.Destroy(*counter);
    }
    return fd;
}

/**
 * @brief Converts a validated duration into hardware ticks, rounding up.
 */
int Duration(TimeValue time, uint64_t& ticks) noexcept {
    if (time.seconds_ < 0 || static_cast<uint64_t>(time.nanoseconds_) >= kNanosecondsPerSecond) {
        return -kInvalid;
    }

    const uint64_t hz = CounterInterval(1);
    const uint64_t tail =
        (time.nanoseconds_ * hz + kNanosecondsPerSecond - 1) / kNanosecondsPerSecond;
    return __builtin_mul_overflow(static_cast<uint64_t>(time.seconds_), hz, &ticks) ||
                   __builtin_add_overflow(ticks, tail, &ticks)
               ? -kOverflow
               : 0;
}

/**
 * @brief Resolves relative or absolute deadlines and preserves missed periodic ticks.
 */
int Configure(Counter& timer, const TimerSpec& spec, unsigned flags, uint64_t now) noexcept {
    uint64_t delay;
    if (int error = Duration(spec.interval_, timer.period_)) {
        return error;
    }
    if (int error = Duration(spec.value_, delay)) {
        return error;
    }

    timer.interval_ = spec.interval_;
    if (!delay) {
        return 0;
    }
    if (flags & kTimerAbsolute) {
        TimeValue time{};
        if (!ReadClock(timer.clock_, false, time)) {
            return -kInvalid;
        }
        uint64_t elapsed;
        if (Duration(time, elapsed)) {
            return -kOverflow;
        }
        if (delay <= elapsed) {
            const uint64_t late = elapsed - delay;
            timer.value_        = 1 + (timer.period_ ? late / timer.period_ : 0);
            if (!timer.period_) {
                return 0;
            }
            delay = timer.period_ - late % timer.period_;
        } else {
            delay -= elapsed;
        }
    }
    return __builtin_add_overflow(now, delay, &timer.expires_) ? -kOverflow : 0;
}

}  // namespace

WaitQueue* CounterWaitQueue(OpenDescription& file) noexcept {
    return file.kind_ == DescriptorKind::TIMER || file.kind_ == DescriptorKind::EVENT
               ? &static_cast<Counter&>(file).waiters_
               : nullptr;
}

void UpdateEventTimers() noexcept {
    if (!g_monotonic && !g_boot) {
        return;
    }

    const uint64_t now = CounterNow();
    while (g_monotonic && g_monotonic->expires_ <= now) {
        Expire(*g_monotonic, now);
    }
    const uint64_t boot = now + SuspendedTicks();
    while (g_boot && g_boot->expires_ <= boot) {
        Expire(*g_boot, boot);
    }
}

uint64_t NextEventDeadline() noexcept {
    const uint64_t first = g_monotonic ? g_monotonic->expires_ : 0;
    if (!g_boot) {
        return first;
    }

    const uint64_t offset = SuspendedTicks();
    const uint64_t boot   = g_boot->expires_ > offset ? g_boot->expires_ - offset : 1;
    return first && first < boot ? first : boot;
}

int ControlEventFd(Process& process, Syscall call, const uint64_t* args) noexcept {
    if (call == Syscall::EVENTFD || call == Syscall::TIMERFD_CREATE) {
        return Create(process, call == Syscall::TIMERFD_CREATE, args);
    }
    Descriptor* slot = ResolveDescriptor(process, args[0]);
    if (!slot || slot->Get()->kind_ != DescriptorKind::TIMER) {
        return slot ? -kInvalid : -kBadDescriptor;
    }

    auto&          timer  = static_cast<Counter&>(*slot->Get());
    const bool     set    = call == Syscall::TIMERFD_SETTIME;
    const auto     output = args[set ? 3 : 1];
    const uint64_t now    = TimerNow(timer);
    Counter        replacement{};
    if (set) {
        if (args[1] & ~3ull) {
            return -kInvalid;
        }
        TimerSpec value;
        if (!process.space_.Read(&value, args[2], sizeof(value))) {
            return -kFault;
        }

        replacement.clock_ = timer.clock_;
        if (int error = Configure(replacement, value, args[1], now)) {
            return error;
        }
    }
    if (output || !set) {
        Expire(timer, now);
        const uint64_t  left = timer.expires_ ? timer.expires_ - now : 0;
        const uint64_t  hz   = CounterInterval(1);
        const TimerSpec old{
            timer.interval_,
            {static_cast<int64_t>(left / hz),
                        static_cast<int64_t>((left % hz) * kNanosecondsPerSecond / hz)}
        };
        if (!process.space_.Write(output, &old, sizeof(old))) {
            return -kFault;
        }
    }
    if (set) {
        Unlink(timer);
        timer.expires_  = replacement.expires_;
        timer.period_   = replacement.period_;
        timer.interval_ = replacement.interval_;
        timer.value_    = replacement.value_;
        Arm(timer);
        Changed(timer, kPollReadMask);
    }
    return 0;
}

/**
 * @brief Publishes one completion credit and saturates on kernel overflow.
 * @param file Registered event counter.
 */
void SignalEventFd(OpenDescription& file) noexcept {
    auto& counter = static_cast<Counter&>(file);
    if (counter.value_ != UINT64_MAX) {
        ++counter.value_;
        Changed(counter, kPollReadMask);
    }
}

uint16_t EventFdEvents(OpenDescription& file) noexcept {
    auto& counter = static_cast<Counter&>(file);
    if (file.kind_ == DescriptorKind::TIMER) {
        return counter.value_ ? kPollRead : 0;
    }

    return (counter.value_ == UINT64_MAX ? kPollError : 0) | (counter.value_ ? kPollRead : 0) |
           (counter.value_ < UINT64_MAX - 1 ? kPollWrite : 0);
}

int TransferEventFd(
    Process&         process,
    OpenDescription& file,
    uintptr_t        address,
    size_t           size,
    bool             read,
    const IoVectors* vectors,
    unsigned         entries) noexcept {
    auto&      counter = static_cast<Counter&>(file);
    const bool timer   = file.kind_ == DescriptorKind::TIMER;
    if (size < sizeof(uint64_t) || (!read && (timer || size != sizeof(uint64_t)))) {
        return -kInvalid;
    }

    const int wait = file.status_ & kOpenNonblock ? -kAgain : kWaitForIo;
    if (read) {
        if (timer) {
            Expire(counter, TimerNow(counter));
        }
        if (!counter.value_) {
            return wait;
        }

        const uint64_t result = counter.semaphore_ ? 1 : counter.value_;
        const auto*    data   = reinterpret_cast<const uint8_t*>(&result);
        if (vectors ? !ScatterInput(process.space_, *vectors, entries, data, sizeof(result))
                    : !process.space_.Write(address, &result, sizeof(result))) {
            return -kFault;
        }
        counter.value_ -= result;
        if (timer) {
            Arm(counter);
        }
    } else {
        uint64_t value;
        if (!process.space_.Read(&value, address, sizeof(value))) {
            return -kFault;
        }
        if (value == UINT64_MAX) {
            return -kInvalid;
        }
        if (value >= UINT64_MAX - counter.value_) {
            return wait;
        }
        counter.value_ += value;
    }
    Changed(counter, read ? kPollWriteMask : kPollReadMask);
    return sizeof(uint64_t);
}

}  // namespace XOS::MiniOS::Detail
