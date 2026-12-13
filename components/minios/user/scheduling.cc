/**
 * @file scheduling.cc
 * @brief Native scheduling calls with separate errno and pthread return conventions.
 */

#include "user/include/sched.h"
#include "user/include/errno.h"
#include "user/include/pthread.h"

#if defined(MINIOS_FOREGROUND_USER)
#include "user/foreground-call.h"
#else
#include "arch/arm64/user-call.h"
#endif

namespace {

using XOS::MiniOS::Abi::Syscall;

#if defined(MINIOS_FOREGROUND_USER)
/**
 * @brief Uses the foreground gate, which already restricts thread lookup to the caller.
 * @param call Scheduling operation.
 * @param first Thread identity or policy.
 * @param second Parameter pointer or requested policy.
 * @param third Output policy pointer or input priority pointer.
 * @param local Process restriction implicit in this ABI.
 * @return Signed kernel result.
 */
intptr_t Invoke(
    Syscall                    call,
    uintptr_t                  first,
    uintptr_t                  second = 0,
    uintptr_t                  third  = 0,
    [[maybe_unused]] uintptr_t local  = 0) noexcept {
    return XOS::MiniOS::User::InvokeForeground(call, first, second, third);
}
#else
using XOS::MiniOS::User::Invoke;
#endif

/**
 * @brief Translates scheduler errors for process-style calls only.
 * @param value Signed result from the scheduler.
 * @return Nonnegative value or -1 with errno set.
 */
int PosixResult(intptr_t value) noexcept {
    if (value < 0) {
        errno = static_cast<int>(-value);
        return -1;
    }
    return static_cast<int>(value);
}

}  // namespace

#if defined(MINIOS_FOREGROUND_USER)
/**
 * @brief Reads the current worker identifier directly on SMP boards.
 * @return Logical processor number, zero on the single-core board.
 */
extern "C" int sched_getcpu() noexcept {
#if defined(MINIOS_FOREGROUND_SMP)
    return static_cast<int>(XOS::MiniOS::User::ForegroundCpu());
#else
    return 0;
#endif
}
#endif

/**
 * @brief Changes scheduling policy and priority through the native syscall ABI.
 * @param pid Thread ID, or zero for the caller.
 * @param policy Requested scheduling policy.
 * @param parameters Priority in the requested policy.
 * @return Previous policy or -1 with errno set.
 */
extern "C" int sched_setscheduler(pid_t pid, int policy, const sched_param* parameters) noexcept {
    return PosixResult(
        Invoke(Syscall::SCHED_SETSCHEDULER, pid, policy, reinterpret_cast<uintptr_t>(parameters)));
}

/**
 * @brief Reads the execution policy of a thread.
 * @param pid Thread ID, or zero for the caller.
 * @return Policy or -1 with errno set.
 */
extern "C" int sched_getscheduler(pid_t pid) noexcept {
    return PosixResult(Invoke(Syscall::SCHED_GETSCHEDULER, pid));
}

/**
 * @brief Changes priority without changing scheduling policy.
 * @param pid Thread ID, or zero for the caller.
 * @param parameters Requested priority.
 * @return Zero or -1 with errno set.
 */
extern "C" int sched_setparam(pid_t pid, const sched_param* parameters) noexcept {
    return PosixResult(
        Invoke(Syscall::SCHED_SETPARAM, pid, reinterpret_cast<uintptr_t>(parameters)));
}

/**
 * @brief Reads the static priority associated with a thread.
 * @param pid Thread ID, or zero for the caller.
 * @param parameters Destination for priority.
 * @return Zero or -1 with errno set.
 */
extern "C" int sched_getparam(pid_t pid, sched_param* parameters) noexcept {
    return PosixResult(
        Invoke(Syscall::SCHED_GETPARAM, pid, reinterpret_cast<uintptr_t>(parameters)));
}

/**
 * @brief Returns the highest supported priority for a policy.
 * @param policy Scheduling policy.
 * @return Highest priority or -1 with errno set.
 */
extern "C" int sched_get_priority_max(int policy) noexcept {
    return PosixResult(Invoke(Syscall::SCHED_GET_PRIORITY_MAX, policy));
}

/**
 * @brief Returns the lowest supported priority for a policy.
 * @param policy Scheduling policy.
 * @return Lowest priority or -1 with errno set.
 */
extern "C" int sched_get_priority_min(int policy) noexcept {
    return PosixResult(Invoke(Syscall::SCHED_GET_PRIORITY_MIN, policy));
}

/**
 * @brief Reads the scheduler's round-robin slice duration.
 * @param pid Thread ID, or zero for the caller.
 * @param interval Destination for the duration.
 * @return Zero or -1 with errno set.
 */
extern "C" int sched_rr_get_interval(pid_t pid, timespec* interval) noexcept {
    return PosixResult(
        Invoke(Syscall::SCHED_RR_GET_INTERVAL, pid, reinterpret_cast<uintptr_t>(interval)));
}

/**
 * @brief Reads a thread's priority and policy in the same syscall.
 * @param thread Target in the current process.
 * @param policy Destination for policy.
 * @param parameters Destination for priority.
 * @return Zero or an error number returned directly.
 */
extern "C" int
pthread_getschedparam(pthread_t thread, int* policy, sched_param* parameters) noexcept {
    if (thread == 0 || thread > INT32_MAX) {
        return ESRCH;
    }
    if (policy == nullptr || parameters == nullptr) {
        return EINVAL;
    }

    return static_cast<int>(-Invoke(
        Syscall::SCHED_GETPARAM,
        thread,
        reinterpret_cast<uintptr_t>(parameters),
        reinterpret_cast<uintptr_t>(policy),
        1));
}

/**
 * @brief Changes a thread's scheduling policy and priority together.
 * @param thread Target in the current process.
 * @param policy Requested policy.
 * @param parameters Priority in the requested policy.
 * @return Zero or an error number returned directly.
 */
extern "C" int
pthread_setschedparam(pthread_t thread, int policy, const sched_param* parameters) noexcept {
    if (thread == 0 || thread > INT32_MAX) {
        return ESRCH;
    }

    const auto result = Invoke(
        Syscall::SCHED_SETSCHEDULER, thread, policy, reinterpret_cast<uintptr_t>(parameters), 1);
    return result < 0 ? static_cast<int>(-result) : 0;
}
