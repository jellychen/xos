/**
 * @file priority.h
 * @brief Shared rules for absolute and relative process scheduling adjustments.
 */

#ifndef MINIOS_PROCESS_PRIORITY_H
#define MINIOS_PROCESS_PRIORITY_H

#include "abi/syscall.h"
#include "user/include/limits.h"
#include "user/include/sys/resource.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Maps a nice value to fixed-point service cost for ordinary scheduling.
 * @param adjustment Validated scheduling adjustment.
 * @param ticks Elapsed service in the scheduler's native time unit.
 * @return Service with approximately twice the cost every four nice steps.
 */
[[nodiscard]] inline uint64_t ServiceCost(int adjustment, uint64_t ticks) noexcept {
    if (!adjustment || !ticks) {
        return ticks;
    }

    constexpr unsigned kCosts[] = {256, 304, 362, 431};
    const unsigned     index    = adjustment + NZERO;
    const auto         scaled   = ticks * (kCosts[index % 4] << (index / 4));
    return (scaled + 8191) >> 13;
}

/**
 * @brief Filters a group or user selection after the caller handles exact PID lookups.
 * @param which Validated group or user selector.
 * @param who Identifier relative to the caller's namespace, zero for its own identity.
 * @param group Visible process group.
 * @param currentGroup Group of the caller in the same namespace.
 * @return True if this process belongs to the selection.
 */
[[nodiscard]] inline bool
MatchesPriority(unsigned which, unsigned who, unsigned group, unsigned currentGroup) noexcept {
    if (which == PRIO_PGRP) {
        return group == (who ? who : currentGroup);
    }

    /*
     * All native processes currently run under the same effective user ID, zero.
     */
    return who == 0;
}

/**
 * @brief Checks the entire selection before committing any change.
 * @param call Absolute query, absolute assignment or relative increment.
 * @param which Selection type.
 * @param who Namespace-relative identity.
 * @param requested Signed adjustment or increment.
 * @param visit Traversal of the selected live processes under the scheduler gate.
 * @return Positive encoded nice value, zero for assignment or a negative ABI error.
 */
template <typename Visit>
[[nodiscard]] int ChangePriority(
    Abi::Syscall call,
    uintptr_t    which,
    uintptr_t    who,
    int          requested,
    Visit        visit) noexcept {
    using namespace Abi;
    if (which > PRIO_USER || who > INT_MAX ||
        (call == Syscall::NICE && (which != PRIO_PROCESS || who))) {
        return -kInvalid;
    }
    const bool relative = call == Syscall::NICE;
    const bool query    = call == Syscall::GET_PRIORITY;
    int        lowest   = NZERO;
    int        value    = 0;
    bool       denied   = false;
    visit([&](const auto& target) {
        if (target.nice_ < lowest) {
            lowest = target.nice_;
        }
        if (!query) {
            const int64_t raw = static_cast<int64_t>(requested) + (relative ? target.nice_ : 0);
            value = raw < -NZERO ? -NZERO : raw >= NZERO ? NZERO - 1 : static_cast<int>(raw);
            const unsigned required = NZERO - value;
            if (value < target.nice_ && required > target.limits_.nice_.rlim_cur) {
                denied = true;
            }
        }
    });
    if (lowest == NZERO) {
        return -kNoThread;
    }
    if (query) {
        return NZERO - lowest;
    }
    if (denied) {
        return relative ? -kPermission : -kAccess;
    }
    visit([&](auto& target) { target.nice_ = value; });
    return relative ? NZERO - value : 0;
}

}  // namespace XOS::MiniOS::Detail

#endif
