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

#define RLIMIT_FSIZE 1
#define RLIMIT_NOFILE 7
#define RLIMIT_AS 9
#define RLIM_INFINITY UINT64_MAX

/**
 * @brief Soft and hard bounds in bytes or descriptor slots, depending on the resource.
 */
struct rlimit {
    rlim_t rlim_cur;
    rlim_t rlim_max;
};

MINIOS_POSIX_BEGIN
/**
 * @brief Queries the calling process's current limits.
 */
int getrlimit(int resource, struct rlimit* value) MINIOS_POSIX_NOEXCEPT;
/**
 * @brief Changes the soft limit or lowers the hard limit.
 */
int setrlimit(int resource, const struct rlimit* value) MINIOS_POSIX_NOEXCEPT;
/**
 * @brief Atomically exchanges the limits of this process (pid zero or self).
 */
int prlimit(pid_t pid, int resource, const struct rlimit* value, struct rlimit* previous)
    MINIOS_POSIX_NOEXCEPT;
MINIOS_POSIX_END
#endif
