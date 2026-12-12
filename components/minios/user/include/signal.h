/**
 * @file signal.h
 * @brief Native POSIX signal actions, masks, pending sets and alternate stacks.
 */

#ifndef MINIOS_USER_SIGNAL_H
#define MINIOS_USER_SIGNAL_H

#include "user/include/features.h"
#include "user/include/signal-types.h"
#include "user/include/signal-stack.h"
#include "user/include/time.h"

#include <stdint.h>

typedef int      sig_atomic_t;
typedef uint64_t sigset_t;
typedef void (*minios_sighandler_t)(int);

#define SIGHUP 1
#define SIGINT 2
#define SIGQUIT 3
#define SIGILL 4
#define SIGTRAP 5
#define SIGABRT 6
#define SIGBUS 7
#define SIGFPE 8
#define SIGKILL 9
#define SIGUSR1 10
#define SIGSEGV 11
#define SIGUSR2 12
#define SIGPIPE 13
#define SIGALRM 14
#define SIGTERM 15
#define SIGCHLD 17
#define SIGCONT 18
#define SIGSTOP 19
#define SIGTSTP 20
#define SIGTTIN 21
#define SIGTTOU 22
#define SIGURG 23
#define SIGXFSZ 25
#define SIGWINCH 28
#define SIGRTMIN 32
#define SIGRTMAX 64
#define SI_QUEUE (-1)

#define SIG_DFL ((minios_sighandler_t)0)
#define SIG_IGN ((minios_sighandler_t)1)
#define SIG_ERR ((minios_sighandler_t) - 1)

#define SIG_BLOCK 0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2
#define SA_NOCLDSTOP 1
#define SA_NOCLDWAIT 2
#define SA_SIGINFO 4
#define SA_ONSTACK 0x08000000
#define SA_RESTART 0x10000000
#define SA_NODEFER 0x40000000
#define SA_RESETHAND 0x80000000u
#define SS_ONSTACK 1
#define SS_DISABLE 2
#define MINSIGSTKSZ 5120
#define SIGSTKSZ 16384

/**
 * @brief Stable AArch64 union payload for user, child or fault signals.
 */
typedef union minios_siginfo_data {
    struct minios_siginfo_source sender;
    void*                        fault;
    unsigned char                storage[112];
} minios_siginfo_data;

/**
 * @brief Cause, source and address data delivered to a SA_SIGINFO handler.
 */
typedef struct minios_siginfo {
    int                 si_signo;
    int                 si_errno;
    int                 si_code;
    int                 minios_padding;
    minios_siginfo_data minios_data;
} siginfo_t;

#define si_pid minios_data.sender.pid
#define si_uid minios_data.sender.uid
#define si_status minios_data.sender.status
#define si_value minios_data.sender.value
#define si_addr minios_data.fault

#include "user/include/sigaction.h"

MINIOS_POSIX_BEGIN

/**
 * @brief Initializes an empty signal set at set.
 */
int sigemptyset(sigset_t* set) MINIOS_POSIX_NOEXCEPT;
/**
 * @brief Initializes a full signal set at set.
 */
int sigfillset(sigset_t* set) MINIOS_POSIX_NOEXCEPT;
/**
 * @brief Adds number to set, returning zero or an errno failure.
 */
int sigaddset(sigset_t* set, int number) MINIOS_POSIX_NOEXCEPT;
/**
 * @brief Removes number from set, returning zero or an errno failure.
 */
int sigdelset(sigset_t* set, int number) MINIOS_POSIX_NOEXCEPT;
/**
 * @brief Returns whether number belongs to set, or -1 for an invalid number.
 */
int sigismember(const sigset_t* set, int number) MINIOS_POSIX_NOEXCEPT;
/**
 * @brief Sends number to process pid, or checks its existence when number is zero.
 */
int kill(pid_t pid, int number) MINIOS_POSIX_NOEXCEPT;
/**
 * @brief Sends number to the calling thread.
 */
int raise(int number) MINIOS_POSIX_NOEXCEPT;
/**
 * @brief Installs action for number and optionally returns the old disposition.
 */
int sigaction(int number, const struct sigaction* action, struct sigaction* old)
    MINIOS_POSIX_NOEXCEPT;
/**
 * @brief Installs a restartable handler and returns the previous handler.
 */
minios_sighandler_t signal(int number, minios_sighandler_t handler) MINIOS_POSIX_NOEXCEPT;
/**
 * @brief Changes the caller's blocked set and optionally saves it to old.
 */
int sigprocmask(int operation, const sigset_t* set, sigset_t* old) MINIOS_POSIX_NOEXCEPT;
/**
 * @brief Writes blocked pending signals to set.
 */
int sigpending(sigset_t* set) MINIOS_POSIX_NOEXCEPT;
/**
 * @brief Queues a signal and a value for an existing process.
 * @param pid Positive destination process ID.
 * @param number Signal number, or zero for an existence check.
 * @param value Opaque integer or pointer value.
 * @return Zero or -1 with errno set.
 */
int sigqueue(pid_t pid, int number, union sigval value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Synchronously consumes a pending signal selected by set.
 * @param set Set of signals, normally blocked in the calling thread.
 * @param info Optional result metadata.
 * @return Signal number or -1 with errno set.
 */
int sigwaitinfo(const sigset_t* set, siginfo_t* info) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Synchronously accepts a signal with an optional relative timeout.
 * @param set Set of signals, normally blocked in the calling thread.
 * @param info Optional result metadata.
 * @param timeout Optional relative wait interval.
 * @return Signal number or -1 with errno set.
 */
int sigtimedwait(
    const sigset_t* set, siginfo_t* info, const struct timespec* timeout) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits for a member of a signal set and stores its number.
 * @param set Set of blocked signals to accept.
 * @param number Writable signal number result.
 * @return Zero or a positive error number.
 */
int sigwait(const sigset_t* set, int* number) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Temporarily uses mask until an unblocked handler has returned.
 */
int sigsuspend(const sigset_t* mask) MINIOS_POSIX_NOEXCEPT;
/**
 * @brief Queries the caller's alternate stack and optionally replaces it with stack.
 */
int sigaltstack(const stack_t* stack, stack_t* old) MINIOS_POSIX_NOEXCEPT;
/**
 * @brief Changes the calling thread's mask and returns an error number directly.
 */
int pthread_sigmask(int operation, const sigset_t* set, sigset_t* old) MINIOS_POSIX_NOEXCEPT;
/**
 * @brief Sends number to a thread of the current process.
 */
int pthread_kill(pthread_t thread, int number) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
