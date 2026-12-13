/**
 * @file sched.h
 * @brief POSIX scheduling policy, priority and time-slice interfaces.
 */

#ifndef MINIOS_USER_SCHED_H
#define MINIOS_USER_SCHED_H

#include "user/include/features.h"
#include "user/include/sys/types.h"
#include "user/include/time.h"

#define SCHED_OTHER 0
#define SCHED_RR 2

/**
 * @brief Static priority within a scheduling policy.
 */
struct sched_param {
    /**
     * @brief Static priority interpreted by the scheduling policy.
     */
    int sched_priority;
};

MINIOS_POSIX_BEGIN

/**
 * @brief Lets another runnable thread of the same priority run.
 * @return Zero.
 */
int sched_yield(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the logical CPU running the caller at the instant of the query.
 */
int sched_getcpu(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Changes a thread's scheduling policy and priority.
 * @param pid Thread ID, or zero for the caller.
 * @param policy Requested scheduling policy.
 * @param parameters Priority in the requested policy.
 * @return Previous policy or -1 with errno set.
 */
int sched_setscheduler(pid_t pid, int policy, const struct sched_param* parameters)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads a thread's scheduling policy.
 * @param pid Thread ID, or zero for the caller.
 * @return Policy or -1 with errno set.
 */
int sched_getscheduler(pid_t pid) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Changes static priority within the thread's current policy.
 * @param pid Thread ID, or zero for the caller.
 * @param parameters Requested priority.
 * @return Zero or -1 with errno set.
 */
int sched_setparam(pid_t pid, const struct sched_param* parameters) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the static priority of a thread.
 * @param pid Thread ID, or zero for the caller.
 * @param parameters Destination for priority.
 * @return Zero or -1 with errno set.
 */
int sched_getparam(pid_t pid, struct sched_param* parameters) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the highest priority supported by a scheduling policy.
 * @param policy Scheduling policy.
 * @return Highest priority or -1 with errno set.
 */
int sched_get_priority_max(int policy) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the lowest priority supported by a scheduling policy.
 * @param policy Scheduling policy.
 * @return Lowest priority or -1 with errno set.
 */
int sched_get_priority_min(int policy) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the round-robin time slice.
 * @param pid Thread ID, or zero for the caller.
 * @param interval Destination for the duration.
 * @return Zero or -1 with errno set.
 */
int sched_rr_get_interval(pid_t pid, struct timespec* interval) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
