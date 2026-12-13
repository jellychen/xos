/**
 * @file resource-limits.cc
 * @brief Atomic limit exchange and inherited hard-limit enforcement.
 */

#include "process/resource-limits.h"

#include "abi/syscall.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Validates new limits before copying out the old values or changing either bound.
 * @param caller Owner of both user buffers.
 * @param target Process selected and synchronized by the scheduler.
 * @param args PID, resource, optional new limits, optional old limits.
 * @return Zero or a negative errno.
 */
int ChangeResourceLimit(Process& caller, Process& target, const uint64_t* args) noexcept {
    const auto bound = ResourceLimits::Find(args[1]);
    if (!bound) {
        return -Abi::kInvalid;
    }

    const rlimit previous = target.limits_.*bound;
    rlimit       value    = previous;
    if (args[2]) {
        if (!caller.space_.Read(&value, args[2], sizeof(value))) {
            return -Abi::kFault;
        }
        if (value.rlim_cur > value.rlim_max) {
            return -Abi::kInvalid;
        }
        if (value.rlim_max > previous.rlim_max) {
            return -Abi::kPermission;
        }
    }
    if (args[3] && !caller.space_.Write(args[3], &previous, sizeof(previous))) {
        return -Abi::kFault;
    }
    if (args[2]) {
        target.limits_.*bound = value;
        if (args[1] == RLIMIT_AS) {
            target.space_.SetLimit(value.rlim_cur);
        } else if (args[1] == RLIMIT_RSS) {
            target.space_.SetResidentLimit(value.rlim_cur);
        }
    }
    return 0;
}

}  // namespace XOS::MiniOS::Detail
