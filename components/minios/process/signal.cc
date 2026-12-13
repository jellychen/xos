/**
 * @file signal.cc
 * @brief POSIX disposition semantics, signal masks and interrupted syscall state.
 */

#include "process/signal.h"

#include "process/profile.h"

#include "abi/syscall.h"
#include "arch/arm64/clock.h"
#include "arch/arm64/signal-frame.h"
#include "compat/aarch64/call.h"
#include "process/futex.h"
#include "process/ready-queue.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

constexpr unsigned kSigUrgent = 23;
constexpr unsigned kSigWindow = 28;

/**
 * @brief Tests whether a user stack pointer is within its enabled alternate stack.
 * @param thread Calling thread.
 * @return True while a handler is using the alternate stack.
 */
bool IsOnAlternateStack(const Thread& thread) noexcept {
    const SignalStack& stack = thread.signal_stack_;
    return stack.size_ != 0 && thread.frame_.stack_ > stack.address_ &&
           thread.frame_.stack_ - stack.address_ <= stack.size_;
}

/**
 * @brief Stores the remaining interval when a relative sleep is interrupted.
 * @param thread Interrupted thread with the original deadline and arguments.
 */
void StoreSleepRemaining(Thread& thread) noexcept {
    const uint64_t* regs   = thread.frame_.registers_;
    const bool      compat = thread.process_->compat_abi_;
    const bool      legacy = compat && regs[8] == static_cast<uint64_t>(CompatCall::NANOSLEEP);
    const uintptr_t output = legacy ? regs[1] : regs[3];
    if (output == 0 || (!legacy && (regs[1] & kTimerAbsolute) != 0)) {
        return;
    }

    const uint64_t  now   = CounterNow();
    const uint64_t  ticks = thread.deadline_ > now ? thread.deadline_ - now : 0;
    const uint64_t  hz    = CounterInterval(1);
    const TimeValue remaining{
        static_cast<int64_t>(ticks / hz),
        static_cast<int64_t>((ticks % hz) * kNanosecondsPerSecond / hz)};
    static_cast<void>(thread.process_->space_.Write(output, &remaining, sizeof(remaining)));
}

/**
 * @brief Selects the lowest eligible signal and preserves instance order for real-time signals.
 * @param thread Thread receiving or synchronously accepting the signal.
 * @param eligible Filtered set of pending signals.
 * @return One signal occurrence or an empty result.
 */
SignalInfo Dequeue(Thread& thread, uint64_t eligible) noexcept {
    if (eligible == 0) {
        return {};
    }

    const auto     number = static_cast<unsigned>(__builtin_ctzll(eligible)) + 1;
    const uint64_t bit    = SignalBit(number);
    SignalQueue&   queue  = (thread.pending_signals_.pending_ & bit) != 0
                                ? thread.pending_signals_
                                : thread.process_->pending_signals_;
    if (number < kFirstRealtimeSignal) {
        __atomic_store_n(&queue.pending_, queue.pending_ & ~bit, __ATOMIC_RELEASE);
        return queue.info_[number - 1];
    }

    SignalInfo result{};
    unsigned   retained = 0;
    bool       more     = false;
    for (unsigned index = 0; index < queue.realtime_count_; ++index) {
        const SignalInfo entry = queue.realtime_[index];
        if (entry.number_ == number && result.number_ == 0) {
            result = entry;
        } else {
            queue.realtime_[retained++] = entry;
            more |= entry.number_ == number;
        }
    }
    queue.realtime_count_ = retained;
    if (!more) {
        __atomic_store_n(&queue.pending_, queue.pending_ & ~bit, __ATOMIC_RELEASE);
    }
    return result;
}

}  // namespace

/**
 * @brief Classifies job-control stops by their signal numbers.
 * @param number Standard signal number.
 * @return True for SIGSTOP, SIGTSTP, SIGTTIN or SIGTTOU.
 */
bool IsStopSignal(unsigned number) noexcept {
    return number >= kSigStop && number <= 22;
}

/**
 * @brief Applies explicit ignore and the standard non-terminating defaults.
 * @param process Owner of the disposition.
 * @param number Standard signal number.
 * @return True when no user handler or fatal action is needed.
 */
bool IgnoresSignal(const Process& process, unsigned number) noexcept {
    const uint64_t handler = process.signals_[number - 1].handler_;
    return handler == kSigIgnore ||
           (handler == 0 && (number == kSigChild || number == kSigContinue ||
                             number == kSigUrgent || number == kSigWindow));
}

/**
 * @brief Preserves standard coalescing and enqueues each real-time signal separately.
 * @param queue Chosen process or thread signal queue.
 * @param info Validated signal metadata.
 * @return False when a real-time occurrence could not be enqueued.
 */
bool QueueSignal(SignalQueue& queue, SignalInfo info) noexcept {
    const uint64_t bit = SignalBit(info.number_);
    if (info.number_ >= kFirstRealtimeSignal) {
        if (queue.realtime_count_ == kRealtimeQueueDepth) {
            return false;
        }
        queue.realtime_[queue.realtime_count_++] = info;
    } else if ((queue.pending_ & bit) == 0) {
        queue.info_[info.number_ - 1] = info;
    }

    /*
     * CPU 0 is the only writer. Leased threads sample only the bitset,
     * never queue payloads, before changing their own masks.
     */
    __atomic_store_n(&queue.pending_, queue.pending_ | bit, __ATOMIC_RELEASE);
    return true;
}

/**
 * @brief Drops matching pending signals and compacts queued real-time occurrences.
 * @param queue Pending queue to filter.
 * @param mask Set of signals to discard.
 */
void DiscardSignals(SignalQueue& queue, uint64_t mask) noexcept {
    __atomic_store_n(&queue.pending_, queue.pending_ & ~mask, __ATOMIC_RELEASE);
    unsigned retained = 0;
    for (unsigned index = 0; index < queue.realtime_count_; ++index) {
        const SignalInfo entry = queue.realtime_[index];
        if ((mask & SignalBit(entry.number_)) == 0) {
            queue.realtime_[retained++] = entry;
        }
    }
    queue.realtime_count_ = retained;
}

/**
 * @brief Combines thread-directed and process-directed pending bits.
 * @param thread Signal recipient.
 * @return Pending signal mask.
 */
uint64_t PendingSignals(const Thread& thread) noexcept {
    return thread.process_->pending_signals_.pending_ | thread.pending_signals_.pending_;
}

/**
 * @brief Determines which signals can run a handler at the next return to EL0.
 * @param thread Candidate recipient.
 * @return Unblocked signals outside the synchronous wait set.
 */
uint64_t DeliverableSignals(const Thread& thread) noexcept {
    /*
     * CPU 0 may inspect a leased thread while its worker changes the mask.
     */
    const uint64_t mask      = __atomic_load_n(&thread.signal_mask_, __ATOMIC_ACQUIRE);
    const uint64_t available = PendingSignals(thread) & ~(mask | thread.wait_signals_);
    return thread.process_->stopped_ ? available & SignalBit(kSigKill) : available;
}

/**
 * @brief Dequeues one asynchronous signal.
 * @param thread Candidate recipient.
 * @return Selected occurrence or an empty record.
 */
SignalInfo TakeSignal(Thread& thread) noexcept {
    return Dequeue(thread, DeliverableSignals(thread));
}

/**
 * @brief Synchronously consumes a signal or keeps a stable deadline while parked.
 * @param thread Calling thread and owner of its wait state.
 * @param args User set, optional siginfo, optional duration and set size.
 * @return Signal number, a negative error, or the signal wait marker.
 */
int WaitForQueuedSignal(Thread& thread, const uint64_t* args) noexcept {
    if (args[3] != sizeof(uint64_t)) {
        return -kInvalid;
    }

    AddressSpace& space = thread.process_->space_;
    uint64_t      set;
    if (!space.Read(&set, args[0], sizeof(set)) ||
        (args[1] != 0 && !space.Allows(args[1], kSignalInfoSize, MemoryAccess::READ_WRITE))) {
        return -kFault;
    }
    if (args[2] != 0 && thread.deadline_ == 0) {
        TimeValue duration;
        if (!space.Read(&duration, args[2], sizeof(duration))) {
            return -kFault;
        }
        if (duration.seconds_ < 0 || duration.nanoseconds_ < 0 ||
            static_cast<uint64_t>(duration.nanoseconds_) >= kNanosecondsPerSecond) {
            return -kInvalid;
        }
        if (!ClockDeadline(duration, false, thread.deadline_)) {
            return -kOverflow;
        }
    }

    set &= ~kUnblockableSignals;
    const uint64_t pending = PendingSignals(thread) & set;
    if (pending != 0) {
        if (args[1] != 0 && !space.PrepareWrite(args[1], kSignalInfoSize)) {
            return -kFault;
        }

        const SignalInfo info = Dequeue(thread, pending);
        if (args[1] != 0) {
            static_cast<void>(WriteUserSignalInfo(space, args[1], info));
        }
        return static_cast<int>(info.number_);
    }

    thread.wait_signals_ = set;
    return thread.deadline_ == 0 || CounterNow() < thread.deadline_ ? kWaitForSignal : -kAgain;
}

/**
 * @brief Validates action input and output before changing the process disposition.
 * @param process Caller.
 * @param args Signal, optional new and old actions, and kernel signal-set width.
 * @return Zero or a negative ABI error.
 */
int ChangeSignalAction(Process& process, const uint64_t* args) noexcept {
    const uint64_t number = args[0];
    if (number == 0 || number > kSignalCount || args[3] != sizeof(uint64_t) ||
        (args[1] != 0 && (number == kSigKill || number == kSigStop))) {
        return -kInvalid;
    }
    SignalAction replacement{};
    if (args[1] != 0 && !process.space_.Read(&replacement, args[1], sizeof(replacement))) {
        return -kFault;
    }

    constexpr uint64_t flags = kSaNoChildStop | kSaNoChildWait | kSaSigInfo | kSaRestorer |
                               kSaOnStack | kSaRestart | kSaNodefer | kSaResetHand;
    if ((replacement.flags_ & ~flags) != 0) {
        return -kInvalid;
    }
    SignalAction& active = process.signals_[number - 1];
    if (args[2] != 0 && !process.space_.Write(args[2], &active, sizeof(active))) {
        return -kFault;
    }
    if (args[1] != 0) {
        replacement.mask_ &= ~kUnblockableSignals;
        active = replacement;
    }
    return 0;
}

/**
 * @brief Maintains the signal mask independently for each thread.
 * @param thread Calling thread and its mask.
 * @param args Operation, input, output and signal set width.
 * @return Zero or a negative ABI error.
 */
int ChangeSignalMask(Thread& thread, const uint64_t* args) noexcept {
    if (args[3] != sizeof(thread.signal_mask_) || (args[1] != 0 && args[0] > 2)) {
        return -kInvalid;
    }
    AddressSpace& space    = thread.process_->space_;
    uint64_t      incoming = 0;
    if (args[1] != 0 && !space.Read(&incoming, args[1], sizeof(incoming))) {
        return -kFault;
    }

    const uint64_t previous = __atomic_load_n(&thread.signal_mask_, __ATOMIC_RELAXED);
    if (args[2] != 0 && !space.Write(args[2], &previous, sizeof(previous))) {
        return -kFault;
    }
    if (args[1] != 0) {
        if (args[0] == 0) {
            incoming |= previous;
        } else if (args[0] == 1) {
            incoming = previous & ~incoming;
        }
        __atomic_store_n(
            &thread.signal_mask_, incoming & ~Abi::kUnblockableSignals, __ATOMIC_RELEASE);
    }
    return 0;
}

bool TryWorkerSignalMask(Thread& thread, uint64_t* args) noexcept {
    const Process& process = *thread.process_;

    /*
     * Unblocking a pending signal requires delivery before resuming user
     * execution. Leave both the user buffer and the old mask intact on fallback.
     */
    if (__atomic_load_n(&thread.pending_signals_.pending_, __ATOMIC_ACQUIRE) ||
        __atomic_load_n(&process.pending_signals_.pending_, __ATOMIC_ACQUIRE) ||
        process.space_.NeedsPager() ||
        (args[2] && !process.space_.CanWriteDirect(args[2], sizeof(thread.signal_mask_)))) {
        return false;
    }
    args[0] = ChangeSignalMask(thread, args);
    return true;
}

/**
 * @brief Writes the pending set intersected with the calling thread's blocked mask.
 * @param thread Caller.
 * @param output User signal set.
 * @param bytes Signal set size.
 * @return Zero or a negative ABI error.
 */
int ReadPendingSignals(Thread& thread, uintptr_t output, uint64_t bytes) noexcept {
    if (bytes != sizeof(uint64_t)) {
        return -kInvalid;
    }

    const uint64_t pending =
        (thread.pending_signals_.pending_ | thread.process_->pending_signals_.pending_) &
        thread.signal_mask_;
    return thread.process_->space_.Write(output, &pending, sizeof(pending)) ? 0 : -kFault;
}

/**
 * @brief Changes alternate stack state only after validating all user memory and flags.
 * @param thread Caller.
 * @param input Optional new stack.
 * @param output Optional old stack.
 * @return Zero or a negative ABI error.
 */
int ChangeSignalStack(Thread& thread, uintptr_t input, uintptr_t output) noexcept {
    auto&       space    = thread.process_->space_;
    SignalStack previous = thread.signal_stack_;
    previous.flags_ = IsOnAlternateStack(thread) ? kOnSignalStack
                                                 : (previous.size_ == 0 ? kDisableSignalStack : 0);
    SignalStack next{};
    if (input != 0) {
        if (previous.flags_ == kOnSignalStack) {
            return -kPermission;
        }
        if (!space.Read(&next, input, sizeof(next))) {
            return -kFault;
        }
        if (next.flags_ == kDisableSignalStack) {
            next = {};
        } else if (next.flags_ != 0) {
            return -kInvalid;
        } else if (next.size_ < kMinimumSignalStack) {
            return -kNoMemory;
        } else if (!space.Allows(next.address_, next.size_, MemoryAccess::READ_WRITE)) {
            return -kFault;
        }
    }
    if (output != 0 && !space.Write(output, &previous, sizeof(previous))) {
        return -kFault;
    }
    if (input != 0) {
        thread.signal_stack_ = next;
    }
    return 0;
}

/**
 * @brief Retains the original mask while a wait temporarily unblocks selected signals.
 * @param thread Calling thread.
 * @param input Optional user mask.
 * @param bytes Width of the supplied set.
 * @return Zero or a negative ABI error.
 */
int SetTemporarySignalMask(Thread& thread, uintptr_t input, uint64_t bytes) noexcept {
    if (input == 0 || thread.suspended_for_signal_) {
        return 0;
    }
    if (bytes != sizeof(uint64_t)) {
        return -kInvalid;
    }
    uint64_t mask;
    if (!thread.process_->space_.Read(&mask, input, sizeof(mask))) {
        return -kFault;
    }

    thread.suspend_mask_         = thread.signal_mask_;
    thread.signal_mask_          = mask & ~kUnblockableSignals;
    thread.suspended_for_signal_ = true;
    return 0;
}

/**
 * @brief Restores the original mask for a wait that completed without a signal handler.
 * @param thread Calling thread.
 */
void RestoreTemporarySignalMask(Thread& thread) noexcept {
    if (thread.suspended_for_signal_) {
        thread.signal_mask_          = thread.suspend_mask_;
        thread.suspended_for_signal_ = false;
    }
}

/**
 * @brief Installs the mask and parks without a window between the two operations.
 * @param thread Caller.
 * @param input User signal set.
 * @param bytes Signal set size.
 * @return Zero when parked, or a negative ABI error.
 */
int SuspendForSignal(Thread& thread, uintptr_t input, uint64_t bytes) noexcept {
    if (bytes != sizeof(uint64_t)) {
        return -kInvalid;
    }

    const int status = SetTemporarySignalMask(thread, input, bytes);
    if (status != 0) {
        return status;
    }

    thread.parked_call_ = ThreadState::SIGNAL;
    SetThreadState(thread, ThreadState::SIGNAL);
    return 0;
}

/**
 * @brief Produces EINTR for non-restarting wait states and keeps restartable call registers.
 * @param thread Interrupted recipient.
 * @param action Handler policy.
 * @return Mask to store in the user return frame.
 */
uint64_t InterruptForSignal(Thread& thread, const SignalAction& action) noexcept {
    const ThreadState parked = thread.parked_call_;
    const uint64_t mask = thread.suspended_for_signal_ ? thread.suspend_mask_ : thread.signal_mask_;
    thread.suspended_for_signal_ = false;
    if (parked == ThreadState::FREE) {
        return mask;
    }

    /*
     * A signal handler can perform its own I/O. Close the interrupted
     * attempt before entering it, even when SA_RESTART will reissue the call.
     */
    if (thread.io_begin_) {
#if MINIOS_MODULE_profile
        CompleteProfileIo(thread, true);
#endif
    }
    const uint64_t call      = thread.frame_.registers_[8];
    const bool     multiplex = thread.process_->compat_abi_
                                   ? call == 22 || call == 441 ||
                                         call == static_cast<uint64_t>(CompatCall::PPOLL) ||
                                         call == static_cast<uint64_t>(CompatCall::PSELECT6)
                                   : call == static_cast<uint64_t>(Syscall::EPOLL_PWAIT) ||
                                         call == static_cast<uint64_t>(Syscall::EPOLL_PWAIT2) ||
                                         call == static_cast<uint64_t>(Syscall::POLL) ||
                                         call == static_cast<uint64_t>(Syscall::PPOLL) ||
                                         call == static_cast<uint64_t>(Syscall::PSELECT);
    const bool     restart   = parked == ThreadState::JOIN ||
                               ((action.flags_ & kSaRestart) != 0 && !multiplex &&
                                parked != ThreadState::SLEEP && parked != ThreadState::SIGNAL &&
                                parked != ThreadState::FUTEX && parked != ThreadState::SIGNAL_WAIT);
    if (!restart || thread.received_ || thread.timed_socket_) {
        if (parked == ThreadState::SLEEP) {
            StoreSleepRemaining(thread);
        } else if (parked == ThreadState::FUTEX) {
            RemoveFutexWait(thread);
        }
        if (parked != ThreadState::SIGNAL && parked != ThreadState::FUTEX) {
            /*
             * Wait-like calls are parked with PC at their SVC, to retry after ordinary wakeup.
             */
            thread.frame_.pc_ += 4;
        }
        thread.frame_.registers_[0] = thread.received_ ? thread.received_ : -kInterrupted;
        thread.received_            = 0;
        thread.timed_socket_        = false;
        thread.deadline_            = 0;
    }
    thread.parked_call_  = ThreadState::FREE;
    thread.wait_signals_ = 0;
    return mask;
}

/**
 * @brief Preserves ignored signals across exec while resetting all caught actions.
 * @param thread Thread entering a replacement executable.
 */
void ResetSignalHandlersOnExec(Thread& thread) noexcept {
    thread.cancel_pc_       = 0;
    thread.cancel_disabled_ = false;
    thread.cancel_async_    = false;
    for (SignalAction& action : thread.process_->signals_) {
        if (action.handler_ != kSigIgnore) {
            action = {};
        }
    }
    thread.signal_stack_         = {};
    thread.signal_depth_         = 0;
    thread.parked_call_          = ThreadState::FREE;
    thread.suspended_for_signal_ = false;
    thread.wait_signals_         = 0;
}

}  // namespace XOS::MiniOS::Detail
