/**
 * @file wait-deadline.h
 * @brief Translate user wait times to scheduler counter ticks.
 */

#ifndef MINIOS_PROCESS_WAIT_DEADLINE_H
#define MINIOS_PROCESS_WAIT_DEADLINE_H
#include "abi/syscall.h"
#include "arch/arm64/clock.h"
#include "arch/arm64/mmu.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Calculates a wait expiry using relative, monotonic absolute or realtime absolute time.
 * @param space Caller address space.
 * @param address User timespec pointer, or zero for an unbounded wait.
 * @param absolute True for absolute timestamps.
 * @param realtime True for the realtime clock.
 * @param deadline Output expiration counter or zero.
 * @return Zero or a negative ABI error.
 */
inline int WaitDeadline(
    const AddressSpace& space,
    uintptr_t           address,
    bool                absolute,
    bool                realtime,
    uint64_t&           deadline) noexcept {
    using namespace Abi;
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

}  // namespace XOS::MiniOS::Detail

#endif
