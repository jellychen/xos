/**
 * @file wait.h
 * @brief Child process wait operation and wait status decoding.
 */

#ifndef MINIOS_USER_SYS_WAIT_H
#define MINIOS_USER_SYS_WAIT_H

#include "user/include/features.h"

#include "user/include/sys/types.h"

#define WNOHANG 1
#define WUNTRACED 2
#define WCONTINUED 8
#define WIFSTOPPED(status) (((status) & 0xff) == 0x7f)
#define WSTOPSIG(status) (((status) >> 8) & 0xff)
#define WIFCONTINUED(status) ((status) == 0xffff)
#define WIFEXITED(status) (((status) & 0x7f) == 0)
#define WEXITSTATUS(status) (((status) >> 8) & 0xff)
#define WIFSIGNALED(status) (((status) & 0x7f) != 0 && ((status) & 0x7f) != 0x7f)
#define WCOREDUMP(status) ((status) & 0x80)
#define WTERMSIG(status) ((status) & 0x7f)

/**
 * @brief Waits for or reaps a direct child.
 * @param pid Positive PID or -1 to wait for any child.
 * @param status Optional writable wait status.
 * @param options Zero or WNOHANG.
 * @return Reaped PID, zero when not ready with WNOHANG, or -1 with errno set.
 */
MINIOS_POSIX_EXTERN pid_t waitpid(pid_t pid, int* status, int options) MINIOS_POSIX_NOEXCEPT;

#endif
