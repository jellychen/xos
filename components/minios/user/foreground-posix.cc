/**
 * @file foreground-posix.cc
 * @brief Native C linkage for the foreground process and descriptor ABI.
 */

#include "arch/foreground.h"
#include "abi/file.h"
#include "abi/foreground-delivery.h"
#include "abi/foreground-readiness.h"
#include "abi/foreground-spawn.h"
#include "abi/foreground-mapping.h"
#include "user/launch.h"
#include "abi/path-arguments.h"
#include "abi/positioned-io.h"
#include "user/directory-stream.h"
#include "user/foreground-call.h"
#include "user/include/errno.h"
#include "user/include/limits.h"
#include "user/include/fcntl.h"
#include "user/include/poll.h"
#include "user/include/sys/resource.h"
#include "user/include/sys/select.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/signal.h"
#include "user/include/stdio.h"
#include "user/include/sys/wait.h"
#include "user/include/sys/mount.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/uio.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

#include <stdarg.h>

namespace {

using XOS::MiniOS::Abi::PathArguments;
using XOS::MiniOS::Abi::Syscall;
using XOS::MiniOS::User::InvokeForeground;

/**
 * @brief Converts a signed native result without clearing errno on success.
 * @param result Return register containing a value or negative error.
 * @return Successful value or the POSIX failure sentinel.
 */
intptr_t Result(intptr_t result) noexcept {
    if (result < 0) {
        errno = static_cast<int>(-result);
        return -1;
    }
    return result;
}

/*
 * Alternate stacks do not carry the private prefix reserved by the thread allocator.
 * Once enabled, obtain the owning thread's original storage from the scheduler.
 */
unsigned g_alternateEnabled;

/**
 * @brief Calls a user handler on the selected stack and resumes the interrupted context.
 * @param delivery Writable callback data followed by a diagnostic copy of the saved registers.
 */
[[noreturn]] void DispatchHandler(XOS::MiniOS::Abi::ForegroundDelivery* delivery) noexcept {
    auto& info = delivery->info_;
    if (delivery->flags_ & SA_SIGINFO) {
        using Callback = void (*)(int, siginfo_t*, void*);
        reinterpret_cast<Callback>(delivery->handler_)(info.si_signo, &info, delivery + 1);
    } else {
        reinterpret_cast<minios_sighandler_t>(delivery->handler_)(info.si_signo);
    }
    InvokeForeground(Syscall::SIGRETURN, 0, 0, 0);
    _exit(127);
}

}  // namespace

/**
 * @brief Registers a native signal handler and obtains the prior disposition.
 * @param number Signal to query or replace.
 * @param action Optional replacement action.
 * @param old Optional destination for the previous action.
 * @return Zero on success, or minus one with errno set.
 */
extern "C" int
sigaction(int number, const struct sigaction* action, struct sigaction* old) noexcept {
    const uintptr_t pair[]{reinterpret_cast<uintptr_t>(action), reinterpret_cast<uintptr_t>(old)};
    return Result(InvokeForeground(
        Syscall::SIGACTION,
        number,
        reinterpret_cast<uintptr_t>(pair),
        reinterpret_cast<uintptr_t>(DispatchHandler)));
}

/**
 * @brief Installs a restartable single-argument callback.
 * @param number Signal to update.
 * @param handler Callback, default action or ignore disposition.
 * @return Prior callback or SIG_ERR.
 */
extern "C" minios_sighandler_t signal(int number, minios_sighandler_t handler) noexcept {
    struct sigaction action{};
    struct sigaction old{};
    action.sa_handler = handler;
    action.sa_flags   = SA_RESTART;
    return sigaction(number, &action, &old) ? SIG_ERR : old.sa_handler;
}

/**
 * @brief Configures or queries this thread's alternate signal stack.
 * @param stack Optional replacement stack.
 * @param old Optional previous configuration and active status.
 * @return Zero on success, or minus one with errno set.
 */
extern "C" int sigaltstack(const stack_t* stack, stack_t* old) noexcept {
    if (stack) {
        __atomic_store_n(&g_alternateEnabled, 1u, __ATOMIC_RELEASE);
    }
    return Result(InvokeForeground(
        Syscall::SIGALTSTACK,
        reinterpret_cast<uintptr_t>(stack),
        reinterpret_cast<uintptr_t>(old),
        0));
}

/**
 * @brief Atomically substitutes the calling thread's mask while waiting for a handler.
 * @param mask Temporary signal mask.
 * @return Minus one with errno set to EINTR after successful delivery.
 */
extern "C" int sigsuspend(const sigset_t* mask) noexcept {
    return Result(InvokeForeground(Syscall::SIGSUSPEND, reinterpret_cast<uintptr_t>(mask), 1, 0));
}

/**
 * @brief Waits for a caught signal without modifying the caller's blocked set.
 * @return Minus one with errno set to EINTR on return from the handler.
 */
extern "C" int pause() noexcept {
    return Result(InvokeForeground(Syscall::SIGSUSPEND, 0, 0, 0));
}

/**
 * @brief Locates the reserved first word below each downward-growing foreground stack.
 * @return Zero-initialized storage private to this thread, copied on fork.
 */
extern "C" int* MiniOSErrno() noexcept {
    using namespace XOS::MiniOS::Detail;
    if (__atomic_load_n(&g_alternateEnabled, __ATOMIC_ACQUIRE)) {
        return reinterpret_cast<int*>(InvokeForeground(Syscall::FOREGROUND_LOCAL_BASE, 0, 0, 0));
    }
    unsigned   marker;
    const auto page =
        (reinterpret_cast<uintptr_t>(&marker) - kForegroundBase) / kForegroundPageBytes;
    const auto first = page - page % kForegroundStackStride;
    return reinterpret_cast<int*>(kForegroundBase + first * kForegroundPageBytes);
}

/**
 * @brief Reads or updates the calling thread's blocked set without changing errno.
 * @param operation Block, unblock or replace, ignored if set is null.
 * @param set Optional input mask.
 * @param old Optional storage for the previous mask.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_sigmask(int operation, const sigset_t* set, sigset_t* old) noexcept {
    return static_cast<int>(-InvokeForeground(
        Syscall::SIGMASK,
        operation,
        reinterpret_cast<uintptr_t>(set),
        reinterpret_cast<uintptr_t>(old)));
}

/**
 * @brief Applies the caller's mask using the process interface's errno convention.
 * @param operation Block, unblock or replace, ignored if set is null.
 * @param set Optional input mask.
 * @param old Optional storage for the previous mask.
 * @return Zero or minus one with errno set.
 */
extern "C" int sigprocmask(int operation, const sigset_t* set, sigset_t* old) noexcept {
    return Result(-pthread_sigmask(operation, set, old));
}

/**
 * @brief Returns the group of pid, using the caller for zero.
 */
extern "C" pid_t getpgid(pid_t pid) noexcept {
    return static_cast<pid_t>(Result(InvokeForeground(Syscall::GETPGID, pid, 0, 0)));
}

/**
 * @brief Returns the caller's group.
 */
extern "C" pid_t getpgrp() noexcept {
    return getpgid(0);
}

/**
 * @brief Changes the group of the caller or its child.
 */
extern "C" int setpgid(pid_t pid, pid_t group) noexcept {
    return static_cast<int>(Result(InvokeForeground(Syscall::SETPGID, pid, group, 0)));
}

/**
 * @brief Returns the session of pid, using the caller for zero.
 */
extern "C" pid_t getsid(pid_t pid) noexcept {
    return static_cast<pid_t>(Result(InvokeForeground(Syscall::GETSID, pid, 0, 0)));
}

/**
 * @brief Establishes a new session without a controlling terminal.
 */
extern "C" pid_t setsid() noexcept {
    return static_cast<pid_t>(Result(InvokeForeground(Syscall::SETSID, 0, 0, 0)));
}

/**
 * @brief Directs a signal to a process in this foreground task group.
 * @param pid Destination process identifier.
 * @param number Native signal or zero for an existence check.
 * @return Zero or minus one with errno set.
 */
extern "C" int kill(pid_t pid, int number) noexcept {
    return Result(InvokeForeground(Syscall::KILL, pid, number, 0));
}

/**
 * @brief Directs a signal to a thread in the calling process.
 * @param thread Local thread identifier.
 * @param number Native signal or zero for an existence check.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_kill(pthread_t thread, int number) noexcept {
    return static_cast<int>(-InvokeForeground(Syscall::TGKILL, thread, number, 0));
}

/**
 * @brief Directs a signal to the calling thread.
 * @param number Native signal number.
 * @return Zero or minus one with errno set.
 */
extern "C" int raise(int number) noexcept {
    return Result(-pthread_kill(pthread_self(), number));
}

/**
 * @brief Queues a process signal with a native integer or pointer payload.
 * @param pid Positive destination process identifier.
 * @param number Signal number or zero for an existence check.
 * @param value Opaque sender payload.
 * @return Zero or minus one with errno set.
 */
extern "C" int sigqueue(pid_t pid, int number, union sigval value) noexcept {
    uintptr_t bits = 0;
    static_assert(sizeof(value) == sizeof(bits));
    __builtin_memcpy(&bits, &value, sizeof(bits));
    return Result(InvokeForeground(Syscall::SIGQUEUE, pid, number, bits));
}

/**
 * @brief Reports blocked signals pending for this process or thread.
 * @param set Destination native signal set.
 * @return Zero or minus one with errno set.
 */
extern "C" int sigpending(sigset_t* set) noexcept {
    return Result(InvokeForeground(Syscall::SIGPENDING, reinterpret_cast<uintptr_t>(set), 0, 0));
}

/**
 * @brief Synchronously accepts a signal and its optional metadata.
 * @param set Signals to accept.
 * @param info Optional writable recipient metadata.
 * @param timeout Optional relative deadline interval.
 * @return Accepted number or minus one with errno set.
 */
extern "C" int
sigtimedwait(const sigset_t* set, siginfo_t* info, const timespec* timeout) noexcept {
    return Result(InvokeForeground(
        Syscall::SIGTIMEDWAIT,
        reinterpret_cast<uintptr_t>(set),
        reinterpret_cast<uintptr_t>(info),
        reinterpret_cast<uintptr_t>(timeout)));
}

/**
 * @brief Accepts one signal without a timeout.
 * @param set Signals to accept.
 * @param info Optional writable recipient metadata.
 * @return Accepted number or minus one with errno set.
 */
extern "C" int sigwaitinfo(const sigset_t* set, siginfo_t* info) noexcept {
    return sigtimedwait(set, info, nullptr);
}

/**
 * @brief Accepts a signal and returns any error directly.
 * @param set Signals to accept.
 * @param number Receives the selected number on success.
 * @return Zero or a positive error number.
 */
extern "C" int sigwait(const sigset_t* set, int* number) noexcept {
    if (!number) {
        return EINVAL;
    }
    const auto result =
        InvokeForeground(Syscall::SIGTIMEDWAIT, reinterpret_cast<uintptr_t>(set), 0, 0);
    if (result < 0) {
        return static_cast<int>(-result);
    }
    *number = static_cast<int>(result);
    return 0;
}

/**
 * @brief Reads a native clock into caller storage.
 * @param clock Clock identifier.
 * @param output Receives seconds and nanoseconds.
 * @return Zero or minus one with errno set.
 */
extern "C" int clock_gettime(clockid_t clock, timespec* output) noexcept {
    return Result(
        InvokeForeground(Syscall::CLOCK_GETTIME, clock, reinterpret_cast<uintptr_t>(output), 0));
}

/**
 * @brief Reads a clock's resolution or checks its availability.
 * @param clock Clock identifier.
 * @param output Optional timestamp destination.
 * @return Zero or minus one with errno set.
 */
extern "C" int clock_getres(clockid_t clock, timespec* output) noexcept {
    return Result(
        InvokeForeground(Syscall::CLOCK_GETRES, clock, reinterpret_cast<uintptr_t>(output), 0));
}

/**
 * @brief Sleeps to a relative or absolute clock deadline.
 * @param clock Clock identifier.
 * @param flags Zero or TIMER_ABSTIME.
 * @param request Requested duration or absolute timestamp.
 * @param remaining Optional remainder on interruption of a relative sleep.
 * @return Zero or a positive error number without changing errno.
 */
extern "C" int
clock_nanosleep(clockid_t clock, int flags, const timespec* request, timespec* remaining) noexcept {
    if (!flags && remaining) {
        return static_cast<int>(-InvokeForeground(
            Syscall::FOREGROUND_RELATIVE_SLEEP,
            clock,
            reinterpret_cast<uintptr_t>(request),
            reinterpret_cast<uintptr_t>(remaining)));
    }
    return static_cast<int>(-InvokeForeground(
        Syscall::CLOCK_NANOSLEEP, clock, flags, reinterpret_cast<uintptr_t>(request)));
}

/**
 * @brief Blocks only the calling thread for the requested duration.
 * @param request Relative duration.
 * @param remaining Optional interrupted sleep remainder.
 * @return Zero or minus one with errno set.
 */
extern "C" int nanosleep(const timespec* request, timespec* remaining) noexcept {
    return Result(-clock_nanosleep(CLOCK_MONOTONIC, 0, request, remaining));
}

/**
 * @brief Reports limits for the current foreground execution model.
 * @param name Query identifier from unistd.h.
 * @return Configured value or minus one with errno set for an unknown name.
 */
extern "C" long sysconf(int name) noexcept {
    switch (name) {
#if MINIOS_MODULE_identity
    case _SC_HOST_NAME_MAX: return HOST_NAME_MAX;
#else
    case _SC_HOST_NAME_MAX: return -1;
#endif
#if MINIOS_MODULE_mqueue
    case _SC_MQ_PRIO_MAX: return MQ_PRIO_MAX;
    case _SC_MQ_OPEN_MAX:
#else
    case _SC_MQ_PRIO_MAX:
    case _SC_MQ_OPEN_MAX: return -1;
#endif
    case _SC_OPEN_MAX: {
        rlimit limit;
        return getrlimit(RLIMIT_NOFILE, &limit) ? -1 : static_cast<long>(limit.rlim_cur);
    }
    case _SC_SEM_VALUE_MAX:                return SEM_VALUE_MAX;
    case _SC_THREAD_DESTRUCTOR_ITERATIONS: return PTHREAD_DESTRUCTOR_ITERATIONS;
    case _SC_THREAD_KEYS_MAX:              return PTHREAD_KEYS_MAX;
    case _SC_PAGESIZE:                     return XOS::MiniOS::Detail::kForegroundPageBytes;
    case _SC_TTY_NAME_MAX:                 return TTY_NAME_MAX;
    case _SC_IOV_MAX:                      return IOV_MAX;
    case _SC_NPROCESSORS_CONF:
    case _SC_NPROCESSORS_ONLN:             return Result(InvokeForeground(Syscall::CPU_COUNT, 0, 0, 0));
    default:                               return Result(-EINVAL);
    }
}

/**
 * @brief Opens a foreground VFS path.
 * @param path Absolute pathname.
 * @param flags Access and creation flags. This VFS has no permission model.
 * @return New descriptor or -1.
 */
extern "C" int open(const char* path, int flags, ...) noexcept {
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list arguments;
        va_start(arguments, flags);
        mode = va_arg(arguments, mode_t);
        va_end(arguments);
    }
    return Result(InvokeForeground(Syscall::OPEN, reinterpret_cast<uintptr_t>(path), flags, mode));
}

/**
 * @brief Routes flag queries, updates and duplications through the scheduler.
 * @param fd Descriptor to inspect or copy.
 * @param command Operation selecting whether an integer argument is needed.
 * @return Flags, duplicate number, zero or -1.
 */
extern "C" int fcntl(int fd, int command, ...) noexcept {
    int value = 0;
    switch (command) {
    case F_GETFD:
    case F_GETFL:         break;
    case F_SETFD:
    case F_SETFL:
    case F_DUPFD:
    case F_DUPFD_CLOEXEC:
    case F_DUPFD_CLOFORK: {
        va_list arguments;
        va_start(arguments, command);
        value = va_arg(arguments, int);
        va_end(arguments);
        break;
    }
    default: errno = EINVAL; return -1;
    }
    return Result(InvokeForeground(Syscall::FCNTL, fd, command, value));
}

/**
 * @brief Creates a pipe with atomically installed inheritance flags.
 * @param fds Output pair in reader, writer order.
 * @param flags Combination of O_CLOEXEC, O_CLOFORK and O_NONBLOCK.
 * @return Zero or -1 with errno set.
 */
extern "C" int pipe2(int fds[2], int flags) noexcept {
    return Result(InvokeForeground(Syscall::PIPE2, reinterpret_cast<uintptr_t>(fds), flags, 0));
}

/**
 * @brief Creates a blocking pipe with both endpoints inheritable.
 * @param fds Output pair in reader, writer order.
 * @return Zero or -1 with errno set.
 */
extern "C" int pipe(int fds[2]) noexcept {
    return pipe2(fds, 0);
}

/**
 * @brief Releases a descriptor.
 * @param fd Open descriptor.
 * @return Zero or -1.
 */
extern "C" int close(int fd) noexcept {
    return Result(InvokeForeground(Syscall::CLOSE, fd, 0, 0));
}

/**
 * @brief Duplicates an open descriptor.
 * @param fd Open descriptor.
 * @return New descriptor or -1.
 */
extern "C" int dup(int fd) noexcept {
    return Result(InvokeForeground(Syscall::DUP, fd, 0, 0));
}

/**
 * @brief Replaces a descriptor atomically.
 * @param fd Open descriptor.
 * @param target Destination descriptor.
 * @return Destination descriptor or -1.
 */
extern "C" int dup2(int fd, int target) noexcept {
    return Result(InvokeForeground(Syscall::DUP2, fd, target, 0));
}

/**
 * @brief Reads from a file or the console.
 * @param fd Open descriptor.
 * @param buffer Caller-owned transfer buffer.
 * @param count Number of bytes or poll entries.
 * @return Bytes read, zero on EOF, or -1.
 */
extern "C" ssize_t read(int fd, void* buffer, size_t count) noexcept {
    return Result(InvokeForeground(Syscall::READ, fd, reinterpret_cast<uintptr_t>(buffer), count));
}

/**
 * @brief Writes to a file or the console.
 * @param fd Open descriptor.
 * @param buffer Caller-owned transfer buffer.
 * @param count Number of bytes or poll entries.
 * @return Bytes written or -1.
 */
extern "C" ssize_t write(int fd, const void* buffer, size_t count) noexcept {
    return Result(InvokeForeground(Syscall::WRITE, fd, reinterpret_cast<uintptr_t>(buffer), count));
}

/**
 * @brief Changes the shared file offset.
 * @param fd Open descriptor.
 * @param offset Signed displacement.
 * @param whence Origin for the displacement.
 * @return New offset or -1.
 */
extern "C" off_t lseek(int fd, off_t offset, int whence) noexcept {
    return Result(InvokeForeground(Syscall::LSEEK, fd, offset, whence));
}

/**
 * @brief Removes a writable VFS entry.
 * @param path VFS pathname to remove.
 * @return Zero or -1.
 */
extern "C" int unlink(const char* path) noexcept {
    return Result(InvokeForeground(Syscall::UNLINK, reinterpret_cast<uintptr_t>(path), 0, 0));
}

/**
 * @brief Waits for descriptor readiness.
 * @param descriptors Writable readiness entries.
 * @param count Number of bytes or poll entries.
 * @param timeout Maximum wait in milliseconds, negative for no deadline.
 * @return Ready count or -1.
 */
extern "C" int poll(pollfd* descriptors, nfds_t count, int timeout) noexcept {
    return Result(
        InvokeForeground(Syscall::POLL, reinterpret_cast<uintptr_t>(descriptors), count, timeout));
}

/**
 * @brief Submits a native poll array with a temporary signal mask.
 * @param descriptors Writable descriptor entries.
 * @param count Number of entries.
 * @param timeout Optional relative timeout.
 * @param mask Optional replacement mask for this wait.
 * @return Ready entries, zero on timeout or minus one with errno set.
 */
extern "C" int
ppoll(pollfd* descriptors, nfds_t count, const timespec* timeout, const sigset_t* mask) noexcept {
    const XOS::MiniOS::Abi::ForegroundReadiness request{
        reinterpret_cast<uintptr_t>(descriptors),
        0,
        0,
        reinterpret_cast<uintptr_t>(timeout),
        reinterpret_cast<uintptr_t>(mask)};
    return Result(
        InvokeForeground(Syscall::PPOLL, reinterpret_cast<uintptr_t>(&request), count, 0));
}

#if MINIOS_MODULE_select
/**
 * @brief Submits the three sets and optional timeout and mask in one atomic wait.
 * @param count Exclusive descriptor bound.
 * @param readers Optional read set.
 * @param writers Optional write set.
 * @param exceptions Optional exceptional condition set.
 * @param timeout Optional relative timeout.
 * @param mask Optional temporary signal mask.
 * @return Total ready bits, zero on timeout or minus one with errno set.
 */
extern "C" int pselect(
    int             count,
    fd_set*         readers,
    fd_set*         writers,
    fd_set*         exceptions,
    const timespec* timeout,
    const sigset_t* mask) noexcept {
    const XOS::MiniOS::Abi::ForegroundReadiness request{
        reinterpret_cast<uintptr_t>(readers),
        reinterpret_cast<uintptr_t>(writers),
        reinterpret_cast<uintptr_t>(exceptions),
        reinterpret_cast<uintptr_t>(timeout),
        reinterpret_cast<uintptr_t>(mask)};
    return Result(
        InvokeForeground(Syscall::PSELECT, reinterpret_cast<uintptr_t>(&request), count, 0));
}
#endif

/**
 * @brief Creates a direct child without invoking registered fork callbacks.
 * @return Child identifier, zero in the child, or -1.
 */
extern "C" pid_t _Fork() noexcept {
    const auto result = InvokeForeground(Syscall::FORK, 0, 0, 0);
    /*
     * Foreground tasks cannot duplicate a live peer group or a direct child.
     * Report the process creation limit through the public fork interface.
     */
    return Result(result == -EBUSY || result == -ENOTSUP ? -EAGAIN : result);
}

/**
 * @brief Reaps a child or checks its status.
 * @param pid Child identifier or process group selector.
 * @param status Optional wait status destination.
 * @param options Optional nonblocking, stop and continuation flags.
 * @return Child identifier, zero when still running with WNOHANG, or -1.
 */
extern "C" pid_t waitpid(pid_t pid, int* status, int options) noexcept {
    return Result(
        InvokeForeground(Syscall::WAITPID, pid, reinterpret_cast<uintptr_t>(status), options));
}

/**
 * @brief Reads the current process identity.
 * @return Foreground process identifier.
 */
extern "C" pid_t getpid() noexcept {
    return Result(InvokeForeground(Syscall::GETPID, 0, 0, 0));
}

/**
 * @brief Offers a scheduling opportunity to a runnable peer.
 * @return Zero or -1.
 */
extern "C" int sched_yield() noexcept {
    return Result(InvokeForeground(Syscall::YIELD, 0, 0, 0));
}

/**
 * @brief Flushes the storage device of an open file.
 * @param fd Descriptor to synchronize.
 * @return Zero or -1 on failure.
 */
extern "C" int fsync(int fd) noexcept {
    return Result(InvokeForeground(Syscall::FSYNC, fd, 0, 0));
}

/**
 * @brief Terminates the calling foreground process.
 * @param status Low eight bits passed to the parent.
 */
extern "C" [[noreturn]] void _exit(int status) noexcept {
    InvokeForeground(Syscall::EXIT_PROCESS, status, 0, 0);
    __builtin_unreachable();
}

#if MINIOS_MODULE_tmpfs
/**
 * @brief Reserves a top-level mount point.
 * @param path Directory name.
 * @param mode Requested access mode.
 * @return Zero or -1.
 */
extern "C" int mkdir(const char* path, mode_t mode) noexcept {
    return Result(InvokeForeground(Syscall::MKDIR, reinterpret_cast<uintptr_t>(path), mode, 0));
}

/**
 * @brief Removes an idle mount point.
 * @param path Directory name.
 * @return Zero or -1.
 */
extern "C" int rmdir(const char* path) noexcept {
    return Result(InvokeForeground(Syscall::RMDIR, reinterpret_cast<uintptr_t>(path), 0, 0));
}

/**
 * @brief Attaches a temporary filesystem using the three-register foreground gate.
 * @param source Ignored for temporary storage.
 * @param target Directory to cover.
 * @param type Filesystem name.
 * @param flags Reserved mount flags.
 * @param data Reserved mount options.
 * @return Zero or -1.
 */
extern "C" int mount(
    const char*   source,
    const char*   target,
    const char*   type,
    unsigned long flags,
    const void*   data) noexcept {
    static_cast<void>(source);
    if (flags || data) {
        errno = ENOTSUP;
        return -1;
    }
    return Result(InvokeForeground(
        Syscall::MOUNT, reinterpret_cast<uintptr_t>(target), reinterpret_cast<uintptr_t>(type), 0));
}

/**
 * @brief Detaches an idle temporary volume.
 * @param target Mounted directory.
 * @param flags Reserved unmount flags.
 * @return Zero or -1.
 */
extern "C" int umount2(const char* target, int flags) noexcept {
    return Result(InvokeForeground(Syscall::UMOUNT, reinterpret_cast<uintptr_t>(target), flags, 0));
}

/**
 * @brief Detaches an idle temporary volume with the default flags.
 * @param target Mounted directory.
 * @return Zero or -1.
 */
extern "C" int umount(const char* target) noexcept {
    return umount2(target, 0);
}
#endif

/**
 * @brief Reads at an absolute offset without advancing the shared cursor.
 * @param fd Readable descriptor.
 * @param buffer Destination bytes.
 * @param count Requested byte count.
 * @param offset Position from the beginning of the file.
 * @return Bytes transferred or -1 with errno set.
 */
extern "C" ssize_t pread(int fd, void* buffer, size_t count, off_t offset) noexcept {
    const XOS::MiniOS::Abi::PositionedIo request{count, offset};
    return Result(InvokeForeground(
        Syscall::PREAD,
        fd,
        reinterpret_cast<uintptr_t>(buffer),
        reinterpret_cast<uintptr_t>(&request)));
}

/**
 * @brief Writes at an explicit position even on an append descriptor.
 * @param fd Writable descriptor.
 * @param buffer Source bytes.
 * @param count Requested byte count.
 * @param offset Position from the beginning of the file.
 * @return Bytes transferred or -1 with errno set.
 */
extern "C" ssize_t pwrite(int fd, const void* buffer, size_t count, off_t offset) noexcept {
    const XOS::MiniOS::Abi::PositionedIo request{count, offset};
    return Result(InvokeForeground(
        Syscall::PWRITE,
        fd,
        reinterpret_cast<uintptr_t>(buffer),
        reinterpret_cast<uintptr_t>(&request)));
}

/**
 * @brief Uses the full filesystem flush to satisfy data synchronization.
 * @param fd Open descriptor.
 * @return Zero or -1 with errno set.
 */
extern "C" int fdatasync(int fd) noexcept {
    return fsync(fd);
}

/**
 * @brief Identifies the process that launched the current foreground child.
 * @return Parent process ID or zero for the monitor's initial process.
 */
extern "C" pid_t getppid() noexcept {
    return static_cast<pid_t>(InvokeForeground(Syscall::GETPPID, 0, 0, 0));
}

/**
 * @brief Resizes an existing regular file by pathname.
 * @param path Name of the file to resize.
 * @param length Requested byte length.
 * @return Zero or -1 with errno set.
 */
extern "C" int truncate(const char* path, off_t length) noexcept {
    return Result(
        InvokeForeground(Syscall::TRUNCATE, reinterpret_cast<uintptr_t>(path), length, 0));
}

/**
 * @brief Changes a writable file's length without moving its shared offset.
 * @param fd Writable descriptor.
 * @param length Requested byte length.
 * @return Zero or -1 with errno set.
 */
extern "C" int ftruncate(int fd, off_t length) noexcept {
    return Result(InvokeForeground(Syscall::FTRUNCATE, fd, length, 0));
}

/**
 * @brief Scatters one input operation across native buffers.
 * @param fd Input descriptor.
 * @param vectors Output buffers in transfer order.
 * @param count Number of entries.
 * @return Completed byte count or -1 with errno set.
 */
extern "C" ssize_t readv(int fd, const iovec* vectors, int count) noexcept {
    return Result(
        InvokeForeground(Syscall::READV, fd, reinterpret_cast<uintptr_t>(vectors), count));
}

/**
 * @brief Gathers buffers into one foreground output operation.
 * @param fd Output descriptor.
 * @param vectors Input buffers in transfer order.
 * @param count Number of entries.
 * @return Completed byte count or -1 with errno set.
 */
extern "C" ssize_t writev(int fd, const iovec* vectors, int count) noexcept {
    return Result(
        InvokeForeground(Syscall::WRITEV, fd, reinterpret_cast<uintptr_t>(vectors), count));
}

/**
 * @brief Opens an object using a directory descriptor as the relative path origin.
 * @param dirfd Directory descriptor or AT_FDCWD.
 * @param path Absolute or relative pathname.
 * @param flags Access flags followed by a mode argument when creating a file.
 * @return New descriptor or -1 with errno set.
 */
extern "C" int openat(int dirfd, const char* path, int flags, ...) noexcept {
    PathArguments request{static_cast<unsigned>(flags), 0};
    if (flags & O_CREAT) {
        va_list arguments;
        va_start(arguments, flags);
        request.options_ = va_arg(arguments, mode_t);
        va_end(arguments);
    }
    return Result(InvokeForeground(
        Syscall::OPENAT,
        dirfd,
        reinterpret_cast<uintptr_t>(path),
        reinterpret_cast<uintptr_t>(&request)));
}

/**
 * @brief Inspects a pathname using the foreground root as the working directory.
 * @param path Pathname to inspect.
 * @param output Writable native status.
 * @return Zero or -1 with errno set.
 */
extern "C" int stat(const char* path, struct stat* output) noexcept {
    return Result(InvokeForeground(
        Syscall::STAT, reinterpret_cast<uintptr_t>(path), reinterpret_cast<uintptr_t>(output), 0));
}

/**
 * @brief Inspects an open object even after its name has been removed.
 * @param fd Open descriptor.
 * @param output Writable native status.
 * @return Zero or -1 with errno set.
 */
extern "C" int fstat(int fd, struct stat* output) noexcept {
    return Result(InvokeForeground(Syscall::FSTAT, fd, reinterpret_cast<uintptr_t>(output), 0));
}

/**
 * @brief Resolves attributes relative to an open directory.
 * @param dirfd Base directory or AT_FDCWD.
 * @param path Name to inspect.
 * @param output Writable native status.
 * @param flags Zero or AT_SYMLINK_NOFOLLOW.
 * @return Zero or -1 with errno set.
 */
extern "C" int fstatat(int dirfd, const char* path, struct stat* output, int flags) noexcept {
    const PathArguments request{reinterpret_cast<uintptr_t>(output), static_cast<unsigned>(flags)};
    return Result(InvokeForeground(
        Syscall::FSTATAT,
        dirfd,
        reinterpret_cast<uintptr_t>(path),
        reinterpret_cast<uintptr_t>(&request)));
}

#if MINIOS_MODULE_symlinks
/**
 * @brief Creates a symbolic link in the current directory or an absolute pathname.
 * @param target Literal link target.
 * @param path Name of the link to create.
 * @return Zero or -1 with errno set.
 */
extern "C" int symlink(const char* target, const char* path) noexcept {
    return symlinkat(target, AT_FDCWD, path);
}

/**
 * @brief Creates a link with a directory-relative destination.
 * @param target Literal link target.
 * @param dirfd Directory descriptor or AT_FDCWD.
 * @param path Name of the link to create.
 * @return Zero or -1 with errno set.
 */
extern "C" int symlinkat(const char* target, int dirfd, const char* path) noexcept {
    return Result(InvokeForeground(
        Syscall::SYMLINKAT,
        dirfd,
        reinterpret_cast<uintptr_t>(path),
        reinterpret_cast<uintptr_t>(target)));
}

/**
 * @brief Copies a literal link target.
 * @param path Symbolic link pathname.
 * @param output Writable buffer.
 * @param capacity Maximum byte count.
 * @return Copied bytes or -1 with errno set.
 */
extern "C" ssize_t readlink(const char* path, char* output, size_t capacity) noexcept {
    return readlinkat(AT_FDCWD, path, output, capacity);
}

/**
 * @brief Copies a literal link target from a directory-relative name.
 * @param dirfd Open directory descriptor or AT_FDCWD.
 * @param path Symbolic link pathname.
 * @param output Writable buffer.
 * @param capacity Maximum byte count.
 * @return Copied bytes or -1 with errno set.
 */
extern "C" ssize_t readlinkat(int dirfd, const char* path, char* output, size_t capacity) noexcept {
    /*
     * A link fits in one page. Saturate oversized counts instead of wrapping
     * them to zero in the narrow options slot on 64-bit ports.
     */
    const PathArguments request{
        reinterpret_cast<uintptr_t>(output),
        capacity > UINT32_MAX ? UINT32_MAX : static_cast<unsigned>(capacity)};
    return Result(InvokeForeground(
        Syscall::READLINKAT,
        dirfd,
        reinterpret_cast<uintptr_t>(path),
        reinterpret_cast<uintptr_t>(&request)));
}
#endif

/**
 * @brief Requests attributes without following the final symbolic link.
 * @param path Name to inspect.
 * @param output Writable native status.
 * @return Zero or -1 with errno set.
 */
extern "C" int lstat(const char* path, struct stat* output) noexcept {
    return fstatat(AT_FDCWD, path, output, AT_SYMLINK_NOFOLLOW);
}

/**
 * @brief Detaches a file or an idle mount point from its directory.
 * @param dirfd Base directory or AT_FDCWD.
 * @param path Relative or absolute name.
 * @param flags Zero for a file or AT_REMOVEDIR for a directory.
 * @return Zero or -1 with errno set.
 */
extern "C" int unlinkat(int dirfd, const char* path, int flags) noexcept {
    return Result(
        InvokeForeground(Syscall::UNLINKAT, dirfd, reinterpret_cast<uintptr_t>(path), flags));
}

#if MINIOS_MODULE_tmpfs
/**
 * @brief Creates a top-level directory relative to a root descriptor.
 * @param dirfd Base directory or AT_FDCWD.
 * @param path Name of the new mount point.
 * @param mode Requested permission bits.
 * @return Zero or -1 with errno set.
 */
extern "C" int mkdirat(int dirfd, const char* path, mode_t mode) noexcept {
    return Result(
        InvokeForeground(Syscall::MKDIRAT, dirfd, reinterpret_cast<uintptr_t>(path), mode));
}
#endif

/**
 * @brief Reads directly into caller-owned storage without touching errno.
 * @param directory Live stream with a shared kernel cursor.
 * @param entry Writable output valid for one native directory record.
 * @return One record, zero at end or a negative error number.
 */
int XOS::MiniOS::User::ReadDirectoryEntry(DIR* directory, dirent* entry) noexcept {
    return static_cast<int>(
        InvokeForeground(Syscall::READDIR, directory->fd_, reinterpret_cast<uintptr_t>(entry), 0));
}

/**
 * @brief Changes the caller's working directory by pathname.
 * @param path Directory pathname.
 * @return Zero or -1 with errno set.
 */
extern "C" int chdir(const char* path) noexcept {
    return static_cast<int>(
        Result(InvokeForeground(Syscall::CHDIR, reinterpret_cast<uintptr_t>(path), 0, 0)));
}

/**
 * @brief Changes the caller's working directory by descriptor.
 * @param fd Directory descriptor.
 * @return Zero or -1 with errno set.
 */
extern "C" int fchdir(int fd) noexcept {
    return static_cast<int>(Result(InvokeForeground(Syscall::FCHDIR, fd, 0, 0)));
}

/**
 * @brief Copies the current absolute directory path.
 * @param buffer Writable destination.
 * @param size Available bytes including the NUL terminator.
 * @return Supplied buffer or null with errno set.
 */
extern "C" char* getcwd(char* buffer, size_t size) noexcept {
    const auto status =
        Result(InvokeForeground(Syscall::GETCWD, reinterpret_cast<uintptr_t>(buffer), size, 0));
    return status == 0 ? buffer : nullptr;
}

/**
 * @brief Moves a name between independently resolved directory origins.
 * @param old_dirfd Source directory or AT_FDCWD for a relative path.
 * @param old_path Existing pathname.
 * @param new_dirfd Destination directory or AT_FDCWD for a relative path.
 * @param new_path Replacement pathname.
 * @return Zero on success or -1 with errno set.
 */
extern "C" int
renameat(int old_dirfd, const char* old_path, int new_dirfd, const char* new_path) noexcept {
    const PathArguments request{
        reinterpret_cast<uintptr_t>(new_path), static_cast<unsigned>(new_dirfd)};
    return Result(InvokeForeground(
        Syscall::RENAMEAT,
        old_dirfd,
        reinterpret_cast<uintptr_t>(old_path),
        reinterpret_cast<uintptr_t>(&request)));
}

/**
 * @brief Replaces a pathname relative to the current working directory.
 * @param old_path Existing pathname.
 * @param new_path Replacement pathname.
 * @return Zero on success or -1 with errno set.
 */
extern "C" int rename(const char* old_path, const char* new_path) noexcept {
    return renameat(AT_FDCWD, old_path, AT_FDCWD, new_path);
}

/**
 * @brief Replaces the current executable after staging both startup vectors.
 * @param path Executable path relative to the current directory or absolute.
 * @param argv Null-terminated argument vector.
 * @param envp Optional null-terminated environment vector.
 * @return Minus one with errno set on failure. Success enters the replacement.
 */
extern "C" int execve(const char* path, char* const argv[], char* const envp[]) noexcept {
    return Result(InvokeForeground(
        Syscall::EXECVE,
        reinterpret_cast<uintptr_t>(path),
        reinterpret_cast<uintptr_t>(argv),
        reinterpret_cast<uintptr_t>(envp)));
}

/**
 * @brief Attempts one candidate without retrying file action errors as lookup failures.
 * @param pid Optional output child identifier.
 * @param path Candidate executable name.
 * @param actions Optional ordered actions.
 * @param attributes Optional scheduling settings.
 * @param argv Null-terminated arguments.
 * @param envp Optional environment.
 * @return Zero, positive lookup errno or negative setup errno.
 */
int XOS::MiniOS::User::SpawnCandidate(
    pid_t*                            pid,
    const char*                       path,
    const posix_spawn_file_actions_t* actions,
    const posix_spawnattr_t*          attributes,
    char* const                       argv[],
    char* const                       envp[]) noexcept {
    const Abi::ForegroundSpawn request{
        reinterpret_cast<uintptr_t>(argv),
        reinterpret_cast<uintptr_t>(envp),
        reinterpret_cast<uintptr_t>(actions),
        reinterpret_cast<uintptr_t>(attributes)};
    return static_cast<int>(InvokeForeground(
        Abi::Syscall::SPAWN_CANDIDATE,
        reinterpret_cast<uintptr_t>(pid),
        reinterpret_cast<uintptr_t>(path),
        reinterpret_cast<uintptr_t>(&request)));
}

/**
 * @brief Creates a direct child using the named executable.
 * @param pid Optional output child identifier.
 * @param path Executable pathname.
 * @param actions Optional ordered actions.
 * @param attributes Optional process settings.
 * @param argv Null-terminated arguments.
 * @param envp Optional environment.
 * @return Zero or a positive error without changing errno.
 */
extern "C" int posix_spawn(
    pid_t*                            pid,
    const char*                       path,
    const posix_spawn_file_actions_t* actions,
    const posix_spawnattr_t*          attributes,
    char* const                       argv[],
    char* const                       envp[]) noexcept {
    const int result =
        XOS::MiniOS::User::SpawnCandidate(pid, path, actions, attributes, argv, envp);
    return result < 0 ? -result : result;
}

#if MINIOS_MODULE_named_memory
/**
 * @brief Opens shared storage outside the regular directory namespace.
 * @param name Slash-prefixed single-component object name.
 * @param flags Access and creation flags.
 * @param mode Permissions recorded at creation.
 * @return Close-on-exec descriptor or minus one with errno set.
 */
extern "C" int shm_open(const char* name, int flags, mode_t mode) noexcept {
    return Result(
        InvokeForeground(Syscall::SHM_OPEN, reinterpret_cast<uintptr_t>(name), flags, mode));
}

/**
 * @brief Detaches a name while retaining existing views and descriptors.
 * @param name Slash-prefixed object name.
 * @return Zero or minus one with errno set.
 */
extern "C" int shm_unlink(const char* name) noexcept {
    return Result(InvokeForeground(Syscall::SHM_UNLINK, reinterpret_cast<uintptr_t>(name), 0, 0));
}
#endif

/**
 * @brief Maps anonymous or named memory in the native foreground window.
 * @param address Optional placement hint.
 * @param length Nonzero byte count.
 * @param protection Requested data permissions.
 * @param flags Private or shared mode with optional anonymous storage.
 * @param fd Shared memory descriptor or minus one for anonymous mappings.
 * @param offset Page-aligned object offset or zero for anonymous mappings.
 * @return Page-aligned storage or MAP_FAILED with errno set.
 */
extern "C" void*
mmap(void* address, size_t length, int protection, int flags, int fd, off_t offset) noexcept {
    if (!length || !(flags & (MAP_PRIVATE | MAP_SHARED)) ||
        (flags & (MAP_PRIVATE | MAP_SHARED)) == (MAP_PRIVATE | MAP_SHARED)) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    if (flags == MAP_PRIVATE || flags == MAP_SHARED) {
        const XOS::MiniOS::Abi::ForegroundMapping mapping{
            static_cast<uintptr_t>(offset), fd, static_cast<unsigned>(flags)};
        return reinterpret_cast<void*>(Result(InvokeForeground(
            Syscall::MMAP, reinterpret_cast<uintptr_t>(&mapping), length, protection)));
    }
    if (flags != (MAP_PRIVATE | MAP_ANONYMOUS) && flags != (MAP_SHARED | MAP_ANONYMOUS)) {
        errno = ENOTSUP;
        return MAP_FAILED;
    }
    if (fd != -1 || offset) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    /*
     * The allocator always chooses the first free interval. Use the first
     * register for the sharing mode after discarding the optional hint.
     */
    static_cast<void>(address);
    return reinterpret_cast<void*>(Result(
        InvokeForeground(Syscall::MMAP, flags & (MAP_PRIVATE | MAP_SHARED), length, protection)));
}

/**
 * @brief Keeps the covered pages resident until unlock, unmap or image replacement.
 * @param address First user byte of the range.
 * @param length Range length in bytes.
 * @return Zero on success or -1 with errno set.
 */
extern "C" int mlock(const void* address, size_t length) noexcept {
    return Result(
        InvokeForeground(Syscall::MLOCK, reinterpret_cast<uintptr_t>(address), length, 0));
}

/**
 * @brief Releases the residency guarantee on each page touched by the range.
 * @param address First user byte of the range.
 * @param length Range length in bytes.
 * @return Zero on success or -1 with errno set.
 */
extern "C" int munlock(const void* address, size_t length) noexcept {
    return Result(
        InvokeForeground(Syscall::MUNLOCK, reinterpret_cast<uintptr_t>(address), length, 0));
}

/**
 * @brief Synchronizes shared pages and checks for locks before cache invalidation.
 * @param address Page-aligned beginning of the mapping.
 * @param length Number of bytes, rounded up to include the final page.
 * @param flags MS_SYNC or MS_ASYNC, optionally combined with MS_INVALIDATE.
 * @return Zero on success or -1 with errno set.
 */
extern "C" int msync(void* address, size_t length, int flags) noexcept {
    return Result(
        InvokeForeground(Syscall::MSYNC, reinterpret_cast<uintptr_t>(address), length, flags));
}

/**
 * @brief Updates mapped page permissions without losing page contents.
 * @param address Page-aligned base.
 * @param length Positive span in bytes.
 * @param protection Requested data permissions.
 * @return Zero on success or minus one with errno set.
 */
extern "C" int mprotect(void* address, size_t length, int protection) noexcept {
    return Result(InvokeForeground(
        Syscall::MPROTECT, reinterpret_cast<uintptr_t>(address), length, protection));
}

/**
 * @brief Releases anonymous pages, ignoring already unmapped holes.
 * @param address Page-aligned base.
 * @param length Positive span in bytes.
 * @return Zero on success or minus one with errno set.
 */
extern "C" int munmap(void* address, size_t length) noexcept {
    return Result(
        InvokeForeground(Syscall::MUNMAP, reinterpret_cast<uintptr_t>(address), length, 0));
}
