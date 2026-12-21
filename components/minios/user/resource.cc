/**
 * @file resource.cc
 * @brief Native priority and resource limit operations for all supported ABIs.
 */

#include "user/include/sys/resource.h"

#include "user/include/errno.h"
#include "user/include/limits.h"
#include "user/include/unistd.h"
#if defined(MINIOS_FOREGROUND_USER)
#include "user/foreground-call.h"
#else
#include "arch/arm64/user-call.h"
#endif

namespace {

using XOS::MiniOS::Abi::Syscall;

/**
 * @brief Converts a negative native error without changing errno on success.
 * @param result Signed native result, including encoded nice values.
 * @return Non-negative result or the public error sentinel.
 */
int Result(intptr_t result) noexcept {
    if (result < 0) {
        errno = static_cast<int>(-result);
        return -1;
    }
    return static_cast<int>(result);
}

/**
 * @brief Issues one atomic priority operation and decodes successful queries.
 * @param call Priority operation, including a relative adjustment.
 * @param which Selection type.
 * @param who Target identifier.
 * @param value Absolute priority or signed increment.
 * @return Signed nice value, zero for assignment, or minus one with errno set.
 */
int Priority(Syscall call, int which, id_t who, int value) noexcept {
#if defined(MINIOS_FOREGROUND_USER)
    const int result = Result(XOS::MiniOS::User::InvokeForeground(call, which, who, value));
#else
    const int result = Result(XOS::MiniOS::User::Invoke(call, which, who, value));
#endif
    return result > 0 ? NZERO - result : result;
}

}  // namespace

/**
 * @brief Fetches the most favorable adjustment in a selected set of processes.
 */
extern "C" int getpriority(int which, id_t who) noexcept {
    return Priority(Syscall::GET_PRIORITY, which, who, 0);
}

/**
 * @brief Sets the absolute adjustment for all eligible ordinary threads.
 */
extern "C" int setpriority(int which, id_t who, int value) noexcept {
    return Priority(Syscall::SET_PRIORITY, which, who, value);
}

/**
 * @brief Combines the read and increment under the kernel scheduler lock.
 */
extern "C" int nice(int increment) noexcept {
    return Priority(Syscall::NICE, PRIO_PROCESS, 0, increment);
}

/**
 * @brief Passes the two optional user pointers together on three-register targets.
 */
extern "C" int prlimit(pid_t pid, int resource, const rlimit* value, rlimit* previous) noexcept {
    const auto source      = reinterpret_cast<uintptr_t>(value);
    const auto destination = reinterpret_cast<uintptr_t>(previous);
#if defined(MINIOS_FOREGROUND_USER)
    const uintptr_t pair[] = {source, destination};
    return Result(
        XOS::MiniOS::User::InvokeForeground(
            Syscall::PRLIMIT, pid, resource, reinterpret_cast<uintptr_t>(pair)));
#else
    return Result(XOS::MiniOS::User::Invoke(Syscall::PRLIMIT, pid, resource, source, destination));
#endif
}

/**
 * @brief Copies the calling process's current soft and hard limits.
 */
extern "C" int getrlimit(int resource, rlimit* value) noexcept {
    return value ? prlimit(0, resource, nullptr, value) : Result(-EFAULT);
}

/**
 * @brief Replaces the calling process's limits after validation.
 */
extern "C" int setrlimit(int resource, const rlimit* value) noexcept {
    return value ? prlimit(0, resource, value, nullptr) : Result(-EFAULT);
}
