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
 * @param process Current process, shared by all its threads.
 * @param args PID, resource, optional new limits, optional old limits.
 * @return Zero or a negative errno.
 */
int ChangeResourceLimit(Process& process, const uint64_t* args) noexcept {
    auto* bound = const_cast<rlimit*>(process.limits_.Find(args[1]));
    if (!bound) {
        return -Abi::kInvalid;
    }
    if (args[0] && args[0] != process.id_) {
        return -Abi::kNoThread;
    }
    const rlimit previous = *bound;
    rlimit       value    = previous;
    if (args[2]) {
        if (!process.space_.Read(&value, args[2], sizeof(value))) {
            return -Abi::kFault;
        }
        if (value.rlim_cur > value.rlim_max) {
            return -Abi::kInvalid;
        }
        if (value.rlim_max > previous.rlim_max) {
            return -Abi::kPermission;
        }
    }
    if (args[3] && !process.space_.Write(args[3], &previous, sizeof(previous))) {
        return -Abi::kFault;
    }
    *bound = value;
    if (args[1] == RLIMIT_AS) {
        process.space_.SetLimit(value.rlim_cur);
    }
    return 0;
}

}  // namespace XOS::MiniOS::Detail
