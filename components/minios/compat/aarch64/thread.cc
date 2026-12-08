/**
 * @file thread.cc
 * @brief AArch64 clone and futex behavior used by static libpthread.
 */

#include "compat/aarch64/thread.h"

#include "abi/syscall.h"
#include "arch/arm64/clock.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {
namespace {

using namespace Abi;

constexpr uint64_t kShareProcess = 0x00010f00;  // VM, FS, FILES, SIGHAND, THREAD
constexpr uint64_t kSystemVSem   = 0x00040000;
constexpr uint64_t kSetTls       = 0x00080000;
constexpr uint64_t kParentTid    = 0x00100000;
constexpr uint64_t kClearTid     = 0x00200000;
constexpr uint64_t kDetached     = 0x00400000;  // Historical flag ignored by Linux clone.
constexpr uint64_t kChildTid     = 0x01000000;
constexpr uint64_t kCloneFlags =
    kShareProcess | kSystemVSem | kSetTls | kParentTid | kClearTid | kDetached | kChildTid;

constexpr unsigned kFutexPrivate        = 128;
constexpr unsigned kFutexRealtime       = 256;
constexpr unsigned kFutexWait           = 0;
constexpr unsigned kFutexWake           = 1;
constexpr unsigned kFutexRequeue        = 3;
constexpr unsigned kFutexCompareRequeue = 4;
constexpr unsigned kFutexWaitBitset     = 9;
constexpr unsigned kFutexWakeBitset     = 10;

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
 * @brief Clones an EL0 thread into a fresh scheduler slot, without duplicating its process.
 * @param parent Running thread.
 * @param child Free scheduler slot.
 * @param tid New thread ID.
 * @param args Syscall arguments following the AArch64 Linux order.
 * @return Positive TID or a negative ABI error.
 */
int CloneCompatThread(
    const Thread&   parent,
    Thread&         child,
    unsigned        tid,
    const uint64_t* args) noexcept {
    Process&       process = *parent.process_;
    const uint64_t flags   = args[0];
    if ((flags & kShareProcess) != kShareProcess || (flags & ~kCloneFlags) != 0 ||
        args[1] % 16 != 0) {
        return -kInvalid;
    }
    if (args[1] < 16 || !process.space_.Allows(args[1] - 16, 16, MemoryAccess::READ_WRITE) ||
        ((flags & kSetTls) != 0 && !process.space_.Allows(args[3], 1, MemoryAccess::READ_WRITE)) ||
        ((flags & kParentTid) != 0 &&
         !process.space_.Allows(args[2], 4, MemoryAccess::READ_WRITE)) ||
        ((flags & (kClearTid | kChildTid)) != 0 &&
         !process.space_.Allows(args[4], 4, MemoryAccess::READ_WRITE))) {
        return -kFault;
    }

    child                      = {};
    child.process_             = &process;
    child.id_                  = tid;
    child.frame_               = parent.frame_;
    child.frame_.stack_        = args[1];
    child.frame_.registers_[0] = 0;
    child.signal_mask_         = parent.signal_mask_;
    if ((flags & kSetTls) != 0) {
        child.frame_.tls_ = args[3];
    }
    if ((flags & kClearTid) != 0) {
        child.clear_tid_ = args[4];
    }
    if ((flags & kParentTid) != 0) {
        static_cast<void>(process.space_.Write(args[2], &tid, sizeof(tid)));
    }
    if ((flags & kChildTid) != 0) {
        static_cast<void>(process.space_.Write(args[4], &tid, sizeof(tid)));
    }
    CaptureFpsimd(child.fpsimd_);
    child.state_ = ThreadState::RUNNABLE;
    return static_cast<int>(tid);
}

/**
 * @brief Serializes the compare-and-park or wake decision on the single kernel CPU.
 * @param thread Caller and futex address-space owner.
 * @param threads All scheduler slots.
 * @param count Slot count.
 * @param args Linux futex arguments, unchanged from EL0.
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
 * @brief Clears the opted-in user TID word and wakes the futex joiner.
 * @param thread Exiting thread and owner of the clear address.
 * @param threads Scheduler slots that might wait on that address.
 * @param count Slot count.
 */
void ClearChildThreadId(Thread& thread, Thread* threads, unsigned count) noexcept {
    const int zero = 0;
    if (thread.clear_tid_ != 0 &&
        thread.process_->space_.Write(thread.clear_tid_, &zero, sizeof(zero))) {
        static_cast<void>(
            WakeOrRequeue(*thread.process_, threads, count, thread.clear_tid_, 1, UINT32_MAX));
    }
    thread.clear_tid_ = 0;
}

}  // namespace XOS::MiniOS::Detail
