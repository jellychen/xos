/**
 * @file resource.h
 * @brief Per-process resource limits with AArch64-compatible records.
 */

#ifndef MINIOS_USER_SYS_RESOURCE_H
#define MINIOS_USER_SYS_RESOURCE_H

#include "user/include/features.h"
#include "user/include/sys/types.h"

#include <stdint.h>

typedef uint64_t rlim_t;

#define RLIMIT_CPU 0
#define RLIMIT_FSIZE 1
#define RLIMIT_DATA 2
#define RLIMIT_STACK 3
#define RLIMIT_CORE 4
#define RLIMIT_RSS 5
#define RLIMIT_NPROC 6
#define RLIMIT_NOFILE 7
#define RLIMIT_MEMLOCK 8
#define RLIMIT_AS 9
#define RLIMIT_LOCKS 10
#define RLIMIT_SIGPENDING 11
#define RLIMIT_MSGQUEUE 12
#define RLIMIT_NICE 13
#define RLIMIT_RTPRIO 14
#define RLIMIT_RTTIME 15
#define RLIMIT_NLIMITS 16
#define RLIM_INFINITY UINT64_MAX
#define RLIM_SAVED_CUR RLIM_INFINITY
#define RLIM_SAVED_MAX RLIM_INFINITY

/**
 * @brief Soft and hard bounds in bytes or descriptor slots, depending on the resource.
 */
struct rlimit {
    /**
     * @brief Current soft limit on this resource.
     */
    rlim_t rlim_cur;

    /**
     * @brief Hard ceiling for unprivileged soft limit increases.
     */
    rlim_t rlim_max;
};

#define PRIO_PROCESS 0
#define PRIO_PGRP 1
#define PRIO_USER 2

MINIOS_POSIX_BEGIN

/**
 * @brief Returns the lowest nice value among the selected processes.
 * @param which Select a single process, a process group or an effective user.
 * @param who Matching ID or zero for the caller, its group or its effective user.
 * @return Adjustment between -20 and 19, or -1 with errno set on failure.
 */
int getpriority(int which, id_t who) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Adjusts the weight of ordinary threads in the selected processes.
 * @param which Select a single process, a process group or an effective user.
 * @param who Matching ID or zero for the caller, its group or its effective user.
 * @param value Requested adjustment, clamped to the scheduling range.
 * @return Zero on success or -1 with errno set.
 */
int setpriority(int which, id_t who, int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Queries the calling process's current limits.
 */
int getrlimit(int resource, struct rlimit* value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Changes the soft limit or lowers the hard limit.
 */
int setrlimit(int resource, const struct rlimit* value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Exchanges limits of a live process. PID zero selects the caller.
 */
int prlimit(pid_t pid, int resource, const struct rlimit* value, struct rlimit* previous)
    MINIOS_POSIX_NOEXCEPT;
MINIOS_POSIX_END
#endif
