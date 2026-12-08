/**
 * @file futex.cc
 * @brief Process-private word waits, wakeups and scheduler deadlines.
 */

#include "process/futex.h"

#include "abi/futex.h"
#include "abi/syscall.h"
#include "arch/arm64/clock.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {
namespace {

using namespace Abi;

/**
 * @brief Wakes matching waiters, then optionally moves later waiters to the second key.
 * @param process Address space defining both private keys.
 * @param threads Scheduler thread slots.
 * @param count Slot count.
 * @param address Source futex address.
 * @param wakes Maximum number to wake with a successful wait result.
 * @param mask Bitset matched against each waiter.
 * @param requeue Maximum number to move without making them runnable.
 * @param target Second futex address, used when requeue is nonzero.
 * @return Number woken or requeued.
 */
int WakeOrRequeue(
    const Process& process,
    Thread*        threads,
    unsigned       count,
    uintptr_t      address,
    unsigned       wakes,
    uint32_t       mask,
    unsigned       requeue = 0,
    uintptr_t      target  = 0) noexcept {
    int affected = 0;
    for (unsigned index = 0; index < count && (wakes != 0 || requeue != 0); ++index) {
        Thread& other = threads[index];
        if (other.state_ != ThreadState::FUTEX || other.process_ != &process ||
            other.futex_ != address || (other.futex_mask_ & mask) == 0) {
            continue;
        }
        if (wakes != 0) {
            --wakes;
            other.frame_.registers_[0] = 0;
            other.deadline_            = 0;
            other.parked_call_         = ThreadState::FREE;
            other.state_               = ThreadState::RUNNABLE;
        } else {
            --requeue;
            other.futex_ = target;
        }
        ++affected;
    }
    return affected;
}

/**
 * @brief Calculates a futex expiry using relative, monotonic absolute or realtime absolute time.
 * @param space Caller address space.
 * @param address User timespec pointer, or zero for an unbounded wait.
 * @param absolute True for FUTEX_WAIT_BITSET.
 * @param realtime True if the Linux realtime clock flag is set.
 * @param deadline Output expiration counter or zero.
 * @return Zero or a negative ABI error.
 */
int FutexDeadline(
    const AddressSpace& space,
    uintptr_t           address,
    bool                absolute,
    bool                realtime,
    uint64_t&           deadline) noexcept {
    if (address == 0) {
        deadline = 0;
        return 0;
    }
    TimeValue value{};
    if (!space.Read(&value, address, sizeof(value))) {
        return -kFault;
    }
    if (value.seconds_ < 0 || value.nanoseconds_ < 0 ||
        static_cast<uint64_t>(value.nanoseconds_) >= kNanosecondsPerSecond) {
        return -kInvalid;
    }
    if (absolute && realtime) {
        TimeValue now{};
        static_cast<void>(ReadClock(kClockRealtime, false, now));
        if (value.seconds_ < now.seconds_ ||
            (value.seconds_ == now.seconds_ && value.nanoseconds_ <= now.nanoseconds_)) {
            return -kTimedOut;
        }
        value.seconds_ -= now.seconds_;
        value.nanoseconds_ -= now.nanoseconds_;
        if (value.nanoseconds_ < 0) {
            --value.seconds_;
            value.nanoseconds_ += kNanosecondsPerSecond;
        }
        absolute = false;
    }
    if (!ClockDeadline(value, absolute, deadline)) {
        return -kOverflow;
    }
    return deadline <= CounterNow() ? -kTimedOut : 0;
}

}  // namespace

/**
 * @brief Serializes the compare-and-park or wake decision on the single kernel CPU.
 * @param thread Caller and futex address-space owner.
 * @param threads All scheduler slots.
 * @param count Slot count.
 * @param args Futex arguments, unchanged from EL0.
 * @return Number of affected waiters, negated error, or kParkOnFutex.
 */
int WaitOnFutex(Thread& thread, Thread* threads, unsigned count, const uint64_t* args) noexcept {
    const unsigned operation = args[1] & ~(kFutexPrivate | kFutexRealtime);
    const bool     realtime  = (args[1] & kFutexRealtime) != 0;
    if (args[0] % 4 != 0 || (realtime && operation != kFutexWaitBitset)) {
        return -kInvalid;
    }
    Process& process = *thread.process_;
    uint32_t actual  = 0;
    if (!process.space_.Read(&actual, args[0], sizeof(actual))) {
        return -kFault;
    }
    const bool     bitset = operation == kFutexWaitBitset || operation == kFutexWakeBitset;
    const uint32_t mask   = bitset ? static_cast<uint32_t>(args[5]) : UINT32_MAX;
    if (mask == 0) {
        return -kInvalid;
    }
    switch (operation) {
    case kFutexWait:
    case kFutexWaitBitset: {
        if (actual != static_cast<uint32_t>(args[2])) {
            return -kAgain;
        }
        uint64_t  deadline = 0;
        const int status   = FutexDeadline(process.space_, args[3], bitset, realtime, deadline);
        if (status != 0) {
            return status;
        }
        thread.futex_      = args[0];
        thread.futex_mask_ = mask;
        thread.deadline_   = deadline;
        thread.state_      = ThreadState::FUTEX;
        return kParkOnFutex;
    }
    case kFutexWake:
    case kFutexWakeBitset:
        return args[2] <= INT32_MAX ? WakeOrRequeue(process, threads, count, args[0], args[2], mask)
                                    : -kInvalid;
    case kFutexRequeue:
    case kFutexCompareRequeue:
        if (args[2] > INT32_MAX || args[3] > INT32_MAX || args[4] % 4 != 0 || args[0] == args[4]) {
            return -kInvalid;
        }
        if (!process.space_.Allows(args[4], 4, MemoryAccess::READ_ONLY)) {
            return -kFault;
        }
        if (operation == kFutexCompareRequeue && actual != static_cast<uint32_t>(args[5])) {
            return -kAgain;
        }
        return WakeOrRequeue(
            process, threads, count, args[0], args[2], UINT32_MAX, args[3], args[4]);
    default: return -kNotImplemented;
    }
}

/**
 * @brief Wakes one waiter after clearing the exiting thread's TID.
 * @param process Address space containing the word.
 * @param threads Scheduler slots.
 * @param count Number of slots.
 * @param address Cleared user word.
 */
void WakeFutexJoiner(
    const Process& process,
    Thread*        threads,
    unsigned       count,
    uintptr_t      address) noexcept {
    static_cast<void>(WakeOrRequeue(process, threads, count, address, 1, UINT32_MAX));
}

}  // namespace XOS::MiniOS::Detail
