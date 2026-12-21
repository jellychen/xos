/**
 * @file signal-check.c
 * @brief Common signal tests compiled against the native headers and against unmodified musl.
 */

#if defined(MINIOS_NATIVE_POSIX)
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/poll.h"
#include "user/include/signal.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/select.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/include/unistd.h"
#else
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#endif

#include <stdatomic.h>
#include <stdint.h>

static volatile sig_atomic_t observed;
static volatile sig_atomic_t on_alternate_stack;
static _Atomic(uintptr_t)    alt_base;

static void handle_signal(int number, siginfo_t* info, void* context) {
    const char      local   = 0;
    const uintptr_t address = (uintptr_t)&local;
    const uintptr_t base    = atomic_load_explicit(&alt_base, memory_order_relaxed);
    on_alternate_stack      = address >= base && address - base < SIGSTKSZ;
    observed = info->si_signo == number && info->si_pid > 0 && context != 0 ? number : -1;

    /*
     * Signal return must undo changes to the interrupted FP environment.
     */
    __asm__ volatile("msr fpcr, %0; msr fpsr, %1" : : "r"(2ull << 22), "r"(1ull));
}

static int install_handler(unsigned flags) {
    struct sigaction action = {0};
    action.sa_sigaction     = handle_signal;
    action.sa_flags         = flags | SA_SIGINFO | SA_ONSTACK;
    return sigemptyset(&action.sa_mask) == 0 && sigaction(SIGUSR1, &action, 0) == 0;
}

static int check_mask_and_frame(void) {
    void* storage = mmap(0, SIGSTKSZ, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (storage == MAP_FAILED) {
        return 1;
    }
    atomic_store_explicit(&alt_base, (uintptr_t)storage, memory_order_relaxed);
    stack_t stack = {.ss_sp = storage, .ss_size = SIGSTKSZ};
    if (sigaltstack(&stack, 0) != 0 || !install_handler(0)) {
        return 2;
    }

    sigset_t blocked;
    sigset_t original;
    sigset_t pending;
    sigset_t empty;
    if (sigemptyset(&blocked) != 0 || sigaddset(&blocked, SIGUSR1) != 0 ||
        sigemptyset(&empty) != 0 || sigprocmask(SIG_BLOCK, &blocked, &original) != 0 ||
        raise(SIGUSR1) != 0 || raise(SIGUSR1) != 0 || observed != 0 || sigpending(&pending) != 0 ||
        sigismember(&pending, SIGUSR1) != 1) {
        return 3;
    }

    uint64_t old_control;
    uint64_t old_status;
    __asm__ volatile("mrs %0, fpcr; mrs %1, fpsr" : "=r"(old_control), "=r"(old_status));
    __asm__ volatile("msr fpcr, %0; msr fpsr, %1" : : "r"(1ull << 22), "r"(2ull));
    const int interrupted = sigsuspend(&empty) == -1 && errno == EINTR;
    uint64_t  control;
    uint64_t  status;
    __asm__ volatile("mrs %0, fpcr; mrs %1, fpsr" : "=r"(control), "=r"(status));
    __asm__ volatile("msr fpcr, %0; msr fpsr, %1" : : "r"(old_control), "r"(old_status));

    const int result =
        interrupted && observed == SIGUSR1 && on_alternate_stack && control == (1ull << 22) &&
        status == 2 && sigpending(&pending) == 0 && sigismember(&pending, SIGUSR1) == 0 &&
        sigprocmask(SIG_SETMASK, 0, &pending) == 0 && sigismember(&pending, SIGUSR1) == 1 &&
        sigprocmask(SIG_SETMASK, &original, 0) == 0;

    /*
     * Keep the alternate stack installed for delivery during the pipe tests.
     */
    return result ? 0 : 4;
}

static int check_pipe_wait(unsigned flags) {
    int ends[2];
    if (!install_handler(flags) || pipe(ends) != 0) {
        return 1;
    }
    observed           = 0;
    const pid_t parent = getpid();
    const pid_t child  = fork();
    if (child < 0) {
        return 2;
    }
    if (child == 0) {
        const struct timespec later = {0, 20000000};
        if (close(ends[0]) != 0 || nanosleep(&later, 0) != 0 || kill(parent, SIGUSR1) != 0 ||
            write(ends[1], "s", 1) != 1 || close(ends[1]) != 0) {
            _exit(21);
        }
        _exit(0);
    }
    if (close(ends[1]) != 0) {
        return 3;
    }
    char          data  = 0;
    const ssize_t first = read(ends[0], &data, 1);
    if ((flags == 0 && (first != -1 || errno != EINTR || read(ends[0], &data, 1) != 1)) ||
        (flags != 0 && first != 1) || observed != SIGUSR1 || data != 's') {
        return 4;
    }
    int status = 0;
    return read(ends[0], &data, 1) == 0 && close(ends[0]) == 0 &&
                   waitpid(child, &status, 0) == child && WIFEXITED(status) &&
                   WEXITSTATUS(status) == 0
               ? 0
               : 5;
}

static int check_stop_and_sigpipe(void) {
    const pid_t parent  = getpid();
    const pid_t session = getsid(0);
    const pid_t child   = fork();
    int         status  = 0;
    if (child < 0) {
        return 1;
    }
    if (child == 0) {
        if (getppid() != parent || setpgid(0, 0) != 0 || getpgrp() != getpid() ||
            getsid(0) != session || raise(SIGSTOP) != 0) {
            _exit(22);
        }
        int ends[2];
        if (pipe(ends) != 0 || close(ends[0]) != 0) {
            _exit(23);
        }
        (void)write(ends[1], "x", 1);
        _exit(24);
    }
    if (waitpid(child, &status, WUNTRACED) != child || !WIFSTOPPED(status) ||
        WSTOPSIG(status) != SIGSTOP || getpgid(child) != child || kill(-child, SIGCONT) != 0) {
        return 2;
    }
    if (waitpid(-child, &status, 0) != child || !WIFSIGNALED(status) ||
        WTERMSIG(status) != SIGPIPE) {
        return 3;
    }
    return 0;
}

static int check_select_sets(void) {
    const int file = open("/multiplex-check", O_CREAT | O_TRUNC | O_RDWR, 0600);
    if (file < 0 || unlink("/multiplex-check") != 0) {
        return 1;
    }
    fd_set readers;
    fd_set writers;
    fd_set exceptions;
    FD_ZERO(&readers);
    FD_ZERO(&writers);
    FD_ZERO(&exceptions);
    FD_SET(file, &readers);
    FD_SET(file, &writers);
    FD_SET(file, &exceptions);
    struct timeval snapshot = {0, 0};
#if defined(MINIOS_NATIVE_POSIX)
    const int exceptional = 1;
#else
    const int exceptional = 0;
#endif
    if (select(file + 1, &readers, &writers, &exceptions, &snapshot) != 2 + exceptional ||
        !FD_ISSET(file, &readers) || !FD_ISSET(file, &writers) ||
        !!FD_ISSET(file, &exceptions) != exceptional) {
        return 2;
    }
    FD_CLR(file, &writers);
    FD_ZERO(&readers);
    FD_SET(file, &readers);
    if (close(file) != 0 || select(file + 1, &readers, 0, 0, &snapshot) != -1 || errno != EBADF ||
        !FD_ISSET(file, &readers)) {
        return 3;
    }

    const struct timespec invalid  = {0, 1000000000};
    const struct timespec duration = {0, 3000000};
    struct timespec       start;
    struct timespec       stop;
    if (pselect(0, 0, 0, 0, &invalid, 0) != -1 || errno != EINVAL ||
        clock_gettime(CLOCK_MONOTONIC, &start) != 0 || pselect(0, 0, 0, 0, &duration, 0) != 0 ||
        clock_gettime(CLOCK_MONOTONIC, &stop) != 0 || duration.tv_nsec != 3000000) {
        return 4;
    }
    const long elapsed = (stop.tv_sec - start.tv_sec) * 1000000000L + stop.tv_nsec - start.tv_nsec;
    return elapsed >= 3000000 ? 0 : 5;
}

static int check_pending_wait_mask(void) {
    sigset_t              blocked;
    sigset_t              original;
    sigset_t              empty;
    sigset_t              current;
    const struct timespec snapshot = {0, 0};
    if (!install_handler(SA_RESTART) || sigemptyset(&blocked) != 0 ||
        sigaddset(&blocked, SIGUSR1) != 0 || sigemptyset(&empty) != 0 ||
        sigprocmask(SIG_BLOCK, &blocked, &original) != 0) {
        return 1;
    }

    observed = 0;
    if (raise(SIGUSR1) != 0 || observed != 0 || pselect(0, 0, 0, 0, &snapshot, &empty) != -1 ||
        errno != EINTR || observed != SIGUSR1 || sigprocmask(SIG_SETMASK, 0, &current) != 0 ||
        sigismember(&current, SIGUSR1) != 1) {
        return 2;
    }

    observed = 0;
    if (raise(SIGUSR1) != 0 || observed != 0 || ppoll(0, 0, &snapshot, &empty) != -1 ||
        errno != EINTR || observed != SIGUSR1 || sigprocmask(SIG_SETMASK, 0, &current) != 0 ||
        sigismember(&current, SIGUSR1) != 1 || sigprocmask(SIG_SETMASK, &original, 0) != 0) {
        return 3;
    }
    return 0;
}

static int check_blocked_pselect(void) {
    sigset_t blocked;
    sigset_t original;
    sigset_t empty;
    int      ends[2];
    if (!install_handler(SA_RESTART) || pipe(ends) != 0 || sigemptyset(&blocked) != 0 ||
        sigaddset(&blocked, SIGUSR1) != 0 || sigemptyset(&empty) != 0 ||
        sigprocmask(SIG_BLOCK, &blocked, &original) != 0) {
        return 1;
    }
    observed           = 0;
    const pid_t parent = getpid();
    const pid_t child  = fork();
    if (child < 0) {
        return 2;
    }
    if (child == 0) {
        const struct timespec delay = {0, 20000000};
        if (close(ends[0]) != 0 || nanosleep(&delay, 0) != 0 || kill(parent, SIGUSR1) != 0 ||
            nanosleep(&delay, 0) != 0 || write(ends[1], "p", 1) != 1) {
            _exit(25);
        }
        _exit(0);
    }

    if (close(ends[1]) != 0) {
        return 3;
    }
    fd_set readers;
    FD_ZERO(&readers);
    FD_SET(ends[0], &readers);
    const struct timespec limit = {1, 0};
    if (pselect(ends[0] + 1, &readers, 0, 0, &limit, &empty) != -1 || errno != EINTR ||
        observed != SIGUSR1 || !FD_ISSET(ends[0], &readers)) {
        return 4;
    }
    if (pselect(ends[0] + 1, &readers, 0, 0, &limit, &empty) != 1 || !FD_ISSET(ends[0], &readers) ||
        limit.tv_sec != 1 || limit.tv_nsec != 0) {
        return 5;
    }

    char byte;
    int  status;
    return read(ends[0], &byte, 1) == 1 && byte == 'p' && waitpid(child, &status, 0) == child &&
                   WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
                   pselect(ends[0] + 1, &readers, 0, 0, &limit, &empty) == 1 &&
                   read(ends[0], &byte, 1) == 0 && close(ends[0]) == 0 &&
                   sigprocmask(SIG_SETMASK, &original, 0) == 0
               ? 0
               : 6;
}

static volatile sig_atomic_t queued_value;

static void handle_queued(int number, siginfo_t* info, void* context) {
    queued_value =
        info->si_signo == number && info->si_code == SI_QUEUE && info->si_pid > 0 && context != 0
            ? info->si_value.sival_int
            : -1;
}

static int check_realtime_queue(void) {
    const int low  = SIGRTMIN;
    const int high = low + 1;
    sigset_t  set;
    sigset_t  original;
    sigset_t  pending;
    siginfo_t info;
    if (sigemptyset(&set) != 0 || sigaddset(&set, low) != 0 || sigaddset(&set, high) != 0 ||
        sigprocmask(SIG_BLOCK, &set, &original) != 0) {
        return 1;
    }

    const pid_t self = getpid();

    /*
     * Priority is by signal number, then FIFO among occurrences of the same signal.
     */
    if (sigqueue(self, high, (union sigval){.sival_int = 101}) != 0 ||
        sigqueue(self, low, (union sigval){.sival_int = 102}) != 0 ||
        sigqueue(self, low, (union sigval){.sival_int = 103}) != 0 || sigpending(&pending) != 0 ||
        sigismember(&pending, low) != 1 || sigwaitinfo(&set, (siginfo_t*)(uintptr_t)1) != -1 ||
        errno != EFAULT) {
        return 2;
    }
    if (sigwaitinfo(&set, &info) != low || info.si_code != SI_QUEUE || info.si_pid != self ||
        info.si_value.sival_int != 102 || sigpending(&pending) != 0 ||
        sigismember(&pending, low) != 1 || sigwaitinfo(&set, &info) != low ||
        info.si_value.sival_int != 103 || sigwaitinfo(&set, &info) != high ||
        info.si_value.sival_int != 101) {
        return 3;
    }

    /*
     * The bounded queue rejects an excess occurrence without losing older entries.
     */
    for (int index = 0; index < 32; ++index) {
        if (sigqueue(self, low, (union sigval){.sival_int = index}) != 0) {
            return 4;
        }
    }
    if (sigqueue(self, low, (union sigval){.sival_int = 99}) != -1 || errno != EAGAIN) {
        return 5;
    }
    for (int index = 0; index < 32; ++index) {
        if (sigwaitinfo(&set, &info) != low || info.si_value.sival_int != index) {
            return 6;
        }
    }

    const struct timespec zero  = {0, 0};
    const struct timespec brief = {0, 3000000};
    if (sigtimedwait(&set, 0, &zero) != -1 || errno != EAGAIN ||
        sigtimedwait(&set, 0, &brief) != -1 || errno != EAGAIN || raise(low) != 0) {
        return 7;
    }
    int number = 0;
    if (sigwait(&set, &number) != 0 || number != low) {
        return 8;
    }

    struct sigaction action = {0};
    action.sa_sigaction     = handle_queued;
    action.sa_flags         = SA_SIGINFO | SA_ONSTACK;
    queued_value            = 0;
    if (sigemptyset(&action.sa_mask) != 0 || sigaction(low, &action, 0) != 0 ||
        sigqueue(self, low, (union sigval){.sival_int = 569}) != 0 || queued_value != 0 ||
        sigprocmask(SIG_SETMASK, &original, 0) != 0 || queued_value != 569) {
        return 9;
    }
    return 0;
}

static int check_blocked_sigwait(void) {
    const int signal = SIGRTMIN + 2;
    sigset_t  set;
    sigset_t  original;
    if (!install_handler(SA_RESTART) || sigemptyset(&set) != 0 || sigaddset(&set, signal) != 0 ||
        sigprocmask(SIG_BLOCK, &set, &original) != 0) {
        return 1;
    }

    observed           = 0;
    const pid_t parent = getpid();
    const pid_t child  = fork();
    if (child < 0) {
        return 2;
    }
    if (child == 0) {
        const struct timespec delay = {0, 20000000};
        if (nanosleep(&delay, 0) != 0 || kill(parent, SIGUSR1) != 0 || nanosleep(&delay, 0) != 0 ||
            sigqueue(parent, signal, (union sigval){.sival_int = 432}) != 0) {
            _exit(26);
        }
        _exit(0);
    }

    siginfo_t             info;
    const struct timespec limit = {1, 0};

    /*
     * musl's public sigtimedwait retries EINTR. Check the reference kernel syscall boundary
     * directly, then use the unmodified libc wrapper to consume the queued signal.
     */
#if defined(MINIOS_NATIVE_POSIX)
    const long interrupted = sigtimedwait(&set, &info, &limit);
#else
    const long interrupted = syscall(SYS_rt_sigtimedwait, &set, &info, &limit, 8L);
#endif
    if (interrupted != -1 || errno != EINTR || observed != SIGUSR1 ||
        sigtimedwait(&set, &info, &limit) != signal || info.si_pid != child ||
        info.si_code != SI_QUEUE || info.si_value.sival_int != 432) {
        return 3;
    }
    int status;
    if (waitpid(child, &status, 0) != child || !WIFEXITED(status) || WEXITSTATUS(status) != 0 ||
        sigprocmask(SIG_SETMASK, &original, 0) != 0) {
        return 4;
    }
    return 0;
}

int ExerciseSignals(void) {
    observed        = 0;
    const int frame = check_mask_and_frame();
    if (frame != 0) {
        return 10 + frame;
    }
    const int interrupted = check_pipe_wait(0);
    if (interrupted != 0) {
        return 20 + interrupted;
    }
    const int restarted = check_pipe_wait(SA_RESTART);
    if (restarted != 0) {
        return 30 + restarted;
    }
    const int stopped = check_stop_and_sigpipe();
    if (stopped != 0) {
        return 40 + stopped;
    }
    const int sets = check_select_sets();
    if (sets != 0) {
        return 60 + sets;
    }
    const int pending = check_pending_wait_mask();
    if (pending != 0) {
        return 70 + pending;
    }
    const int wait = check_blocked_pselect();
    if (wait != 0) {
        return 80 + wait;
    }
    const int realtime = check_realtime_queue();
    if (realtime != 0) {
        return 90 + realtime;
    }
    const int signal_wait = check_blocked_sigwait();
    if (signal_wait != 0) {
        return 100 + signal_wait;
    }
    stack_t         disabled = {.ss_flags = SS_DISABLE};
    const uintptr_t base     = atomic_load_explicit(&alt_base, memory_order_relaxed);
    return sigaltstack(&disabled, 0) == 0 && munmap((void*)base, SIGSTKSZ) == 0 ? 0 : 50;
}
