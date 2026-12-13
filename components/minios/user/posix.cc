/**
 * @file posix.cc
 * @brief AArch64 POSIX syscall wrappers and user thread startup.
 */

#include "abi/syscall.h"
#include "abi/scheduler.h"
#include "abi/futex.h"
#include "user/display.h"
#include "user/thread-word.h"
#include "user/thread-attributes.h"
#include "abi/signal.h"
#include "abi/poll.h"
#include "abi/time.h"
#include "abi/terminal.h"
#include "user/include/poll.h"
#include "user/include/sys/epoll.h"
#include "user/include/sys/mount.h"
#include "user/include/sys/io_uring.h"
#include "user/include/sys/event.h"
#include "user/include/sys/eventfd.h"
#include "user/include/sys/timerfd.h"
#include "user/include/time.h"
#include "abi/directory.h"
#include "abi/file.h"
#include "user/directory-stream.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/signal.h"
#include "user/include/spawn.h"
#include "user/launch.h"
#include "user/include/semaphore.h"
#include "user/include/mqueue.h"
#include "user/include/stdio.h"
#include "user/include/stdlib.h"
#include "user/include/sys/ioctl.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/select.h"
#include "user/include/sys/resource.h"
#include "user/include/sys/socket.h"
#include "user/include/sys/sysctl.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/uio.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"
#include "user/include/termios.h"

#include <stdarg.h>

namespace {

using XOS::MiniOS::Abi::IsSchedulingPolicy;
using XOS::MiniOS::Abi::IsSchedulingPriority;
using XOS::MiniOS::Abi::kSchedMaximumPriority;
using XOS::MiniOS::Abi::Syscall;

using namespace XOS::MiniOS::User::ThreadAttributes;

/**
 * @brief Calls the MiniOS SVC entry with up to six arguments.
 * @param call System call number.
 * @param first Argument routed through x0.
 * @param second Argument routed through x1.
 * @param third Argument routed through x2.
 * @param fourth Argument routed through x3.
 * @param fifth Argument routed through x4.
 * @param sixth Argument routed through x5.
 * @return Signed kernel result.
 */
int64_t Invoke(
    Syscall  call,
    uint64_t first  = 0,
    uint64_t second = 0,
    uint64_t third  = 0,
    uint64_t fourth = 0,
    uint64_t fifth  = 0,
    uint64_t sixth  = 0) noexcept {
    register uint64_t reg0 asm("x0")   = first;
    register uint64_t reg1 asm("x1")   = second;
    register uint64_t reg2 asm("x2")   = third;
    register uint64_t reg3 asm("x3")   = fourth;
    register uint64_t reg4 asm("x4")   = fifth;
    register uint64_t reg5 asm("x5")   = sixth;
    register uint64_t number asm("x8") = static_cast<uint64_t>(call);
    asm volatile("svc #0"
                 : "+r"(reg0)
                 : "r"(reg1), "r"(reg2), "r"(reg3), "r"(reg4), "r"(reg5), "r"(number)
                 : "memory");
    return static_cast<int64_t>(reg0);
}

/**
 * @brief Converts a negative ABI result to a POSIX return value and errno.
 * @param value Signed kernel result.
 * @return Original nonnegative value, or -1 after storing errno.
 */
int64_t PosixResult(int64_t value) noexcept {
    if (value < 0) {
        errno = static_cast<int>(-value);
        return -1;
    }

    return value;
}

/**
 * @brief Wraps a user callback so returning from it ends only the calling thread.
 * @param start Entry callback supplied by the application.
 * @param argument Opaque pointer passed to start.
 */
[[noreturn]] void EnterThread(void* (*start)(void*), void* argument) noexcept {
    pthread_exit(start(argument));
}

}  // namespace

/**
 * @brief Finds the errno word stored in the calling thread's TLS page.
 */
extern "C" int* MiniOSErrno() noexcept {
    uintptr_t tls;
    asm volatile("mrs %0, tpidr_el0" : "=r"(tls));
    return reinterpret_cast<int*>(tls);
}

/**
 * @brief Writes to an open output stream.
 * @param fd Descriptor number.
 * @param buffer Bytes to send.
 * @param count Input length.
 * @return Number written, or -1 with errno set.
 */
extern "C" ssize_t write(int fd, const void* buffer, size_t count) noexcept {
    return PosixResult(Invoke(Syscall::WRITE, fd, reinterpret_cast<uintptr_t>(buffer), count));
}

/**
 * @brief Returns the current process ID.
 */
extern "C" pid_t getpid() noexcept {
    return static_cast<pid_t>(Invoke(Syscall::GETPID));
}

/**
 * @brief Releases a user descriptor.
 * @param fd Descriptor number.
 * @return Zero or -1 with errno set.
 */
extern "C" int close(int fd) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::CLOSE, fd)));
}

/**
 * @brief Ends the process with the selected exit value.
 * @param status Low eight bits are observable by waitpid.
 */
extern "C" [[noreturn]] void _exit(int status) noexcept {
    Invoke(Syscall::EXIT_PROCESS, status);
    __builtin_unreachable();
}

/**
 * @brief Relinquishes the current time slice and returns zero.
 */
extern "C" int sched_yield() noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::YIELD)));
}

/**
 * @brief Queries the current calling process and the platform's CPU topology.
 */
extern "C" long sysconf(int name) noexcept {
    switch (name) {
    case _SC_OPEN_MAX: {
        rlimit limit;
        return getrlimit(RLIMIT_NOFILE, &limit) ? -1 : static_cast<long>(limit.rlim_cur);
    }
    case _SC_THREAD_DESTRUCTOR_ITERATIONS: return PTHREAD_DESTRUCTOR_ITERATIONS;
    case _SC_THREAD_KEYS_MAX:              return PTHREAD_KEYS_MAX;
    case _SC_PAGESIZE:                     return 4096;
    case _SC_IOV_MAX:                      return IOV_MAX;
    case _SC_NPROCESSORS_CONF:
    case _SC_NPROCESSORS_ONLN:
        return PosixResult(Invoke(Syscall::CPU_COUNT, name == _SC_NPROCESSORS_ONLN));
    default: return PosixResult(-EINVAL);
    }
}

/**
 * @brief Reads the scheduler's read-only per-CPU identifier without trapping to EL1.
 */
extern "C" int sched_getcpu() noexcept {
    uint64_t cpu;
    asm volatile("mrs %0, tpidrro_el0" : "=r"(cpu));
    return static_cast<int>(cpu);
}

/**
 * @brief Changes scheduling policy and priority through the native syscall ABI.
 * @param pid Thread ID, or zero for the caller.
 * @param policy Requested scheduling policy.
 * @param parameters Priority in the requested policy.
 * @return Zero or -1 with errno set.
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

    return static_cast<int>(-Invoke(
        Syscall::SCHED_SETSCHEDULER, thread, policy, reinterpret_cast<uintptr_t>(parameters), 1));
}

/**
 * @brief Creates a thread using the MiniOS runtime trampoline.
 * @param thread Writable thread ID.
 * @param attributes Null to request default attributes.
 * @param start Entry callback.
 * @param argument Argument passed to start.
 * @return Zero or a positive error.
 */
extern "C" int pthread_create(
    pthread_t*            thread,
    const pthread_attr_t* attributes,
    void* (*start)(void*),
    void* argument) noexcept {
    if (attributes != nullptr && !HasThreadAttributes(attributes)) {
        return EINVAL;
    }

    const int  value    = attributes == nullptr ? PTHREAD_CREATE_JOINABLE : *attributes;
    const bool detached = (value & kAttrDetached) != 0;
    Syscall    call     = detached ? Syscall::CREATE_DETACHED_THREAD : Syscall::CREATE_THREAD;
    const int  priority = (value & kAttrPriorityMask) >> kAttrPriorityShift;
    if ((value & kAttrExplicit) != 0) {
        if (!IsSchedulingPriority(ThreadAttributePolicy(value), priority)) {
            return EINVAL;
        }
        call = Syscall::CREATE_THREAD_SCHEDULED;
    }
    return static_cast<int>(-Invoke(
        call,
        reinterpret_cast<uintptr_t>(thread),
        reinterpret_cast<uintptr_t>(EnterThread),
        reinterpret_cast<uintptr_t>(start),
        reinterpret_cast<uintptr_t>(argument),
        priority,
        detached));
}

/**
 * @brief Blocks until the target thread exits.
 * @param thread Target ID in this process.
 * @param result Optional return value destination.
 * @return Zero or a positive error.
 */
extern "C" int pthread_join(pthread_t thread, void** result) noexcept {
    return static_cast<int>(
        -Invoke(Syscall::JOIN_THREAD, thread, reinterpret_cast<uintptr_t>(result)));
}

/**
 * @brief Arranges for a native thread's stack and slot to be collected at exit.
 * @param thread Joinable thread owned by this process.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_detach(pthread_t thread) noexcept {
    return static_cast<int>(-Invoke(Syscall::DETACH_THREAD, thread));
}

namespace {

/**
 * @brief The native TLS prefix contains errno, dynamic state and twelve heap bins.
 */
MiniOSCleanup*& CleanupHead() noexcept {
    return *reinterpret_cast<MiniOSCleanup**>(
        reinterpret_cast<uintptr_t>(MiniOSErrno()) + XOS::MiniOS::Abi::kCleanupHeadOffset);
}

[[noreturn]] void Cancelled() noexcept {
    pthread_exit(PTHREAD_CANCELED);
}

int CancelSetting(unsigned operation, int value, int* old) noexcept {
    const auto result = Invoke(Syscall::THREAD_CANCEL, operation, value);
    if (result < 0) {
        return -result;
    }
    if (old) {
        *old = result;
    }
    return 0;
}
}  // namespace

extern "C" int pthread_cancel(pthread_t thread) noexcept {
    return -Invoke(Syscall::THREAD_CANCEL, 0, thread, reinterpret_cast<uintptr_t>(Cancelled));
}

extern "C" int pthread_setcancelstate(int state, int* old) noexcept {
    return CancelSetting(1, state, old);
}

extern "C" int pthread_setcanceltype(int type, int* old) noexcept {
    return CancelSetting(2, type, old);
}

extern "C" void pthread_testcancel() noexcept {
    const auto address =
        reinterpret_cast<uintptr_t>(MiniOSErrno()) + XOS::MiniOS::Abi::kCancellationPendingOffset;
    if (__atomic_load_n(reinterpret_cast<const uint8_t*>(address), __ATOMIC_ACQUIRE)) {
        static_cast<void>(Invoke(Syscall::THREAD_CANCEL, 3));
    }
}

extern "C" void MiniOSPushCleanup(MiniOSCleanup* handler) noexcept {
    handler->previous = CleanupHead();
    CleanupHead()     = handler;
}

extern "C" void MiniOSPopCleanup(int execute) noexcept {
    auto* handler = CleanupHead();
    CleanupHead() = handler->previous;
    if (execute) {
        handler->routine(handler->argument);
    }
}

extern "C" void MiniOSReleaseThreadKeys() noexcept __attribute__((weak));
extern "C" void MiniOSReleaseDynamicTls() noexcept __attribute__((weak));

/**
 * @brief Finishes the caller while retaining its result for collection.
 * @param result User pointer value to return to the joiner.
 */
extern "C" [[noreturn]] void pthread_exit(void* result) noexcept {
    while (CleanupHead()) {
        MiniOSPopCleanup(1);
    }
    if (MiniOSReleaseThreadKeys) {
        MiniOSReleaseThreadKeys();
    }
    if (MiniOSReleaseDynamicTls) {
        MiniOSReleaseDynamicTls();
    }
    MiniOSCollectHeap();
    Invoke(Syscall::EXIT_THREAD, reinterpret_cast<uintptr_t>(result));
    __builtin_unreachable();
}

/**
 * @brief Starts an embedded ELF executable with optional process attributes.
 * @param pid Writable child ID.
 * @param path Program path.
 * @param actions Optional ordered descriptor actions.
 * @param attributes Optional initialized process attributes.
 * @param argv Terminated pointer array of arguments.
 * @param envp Null or a terminated environment vector.
 * @return Zero or a positive error.
 */
extern "C" int posix_spawn(
    pid_t*                            pid,
    const char*                       path,
    const posix_spawn_file_actions_t* actions,
    const posix_spawnattr_t*          attributes,
    char* const                       argv[],
    char* const                       envp[]) noexcept {
    return static_cast<int>(-Invoke(
        attributes == nullptr ? Syscall::SPAWN : Syscall::SPAWN_WITH_SCHEDULING,
        reinterpret_cast<uintptr_t>(pid),
        reinterpret_cast<uintptr_t>(path),
        reinterpret_cast<uintptr_t>(argv),
        reinterpret_cast<uintptr_t>(envp),
        reinterpret_cast<uintptr_t>(actions),
        reinterpret_cast<uintptr_t>(attributes)));
}

int XOS::MiniOS::User::SpawnCandidate(
    pid_t*                            pid,
    const char*                       path,
    const posix_spawn_file_actions_t* actions,
    const posix_spawnattr_t*          attributes,
    char* const                       argv[],
    char* const                       envp[]) noexcept {
    return static_cast<int>(Invoke(
        Syscall::SPAWN_CANDIDATE,
        reinterpret_cast<uintptr_t>(pid),
        reinterpret_cast<uintptr_t>(path),
        reinterpret_cast<uintptr_t>(argv),
        reinterpret_cast<uintptr_t>(envp),
        reinterpret_cast<uintptr_t>(actions),
        reinterpret_cast<uintptr_t>(attributes)));
}

/**
 * @brief Initializes the default spawn attributes.
 * @param attributes Writable attribute storage.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_init(posix_spawnattr_t* attributes) noexcept {
    if (attributes == nullptr) {
        return EINVAL;
    }
    *attributes = {};
    return 0;
}

/**
 * @brief Destroys the spawn attributes.
 * @param attributes Initialized spawn attributes.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_destroy(posix_spawnattr_t* attributes) noexcept {
    return posix_spawnattr_init(attributes);
}

/**
 * @brief Reads the spawn flags.
 * @param attributes Initialized spawn attributes.
 * @param value Receives the stored value.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_getflags(
    const posix_spawnattr_t* attributes,
    short*                   value) noexcept {
    if (attributes == nullptr || value == nullptr) {
        return EINVAL;
    }
    *value = static_cast<short>(attributes->flags_);
    return 0;
}

/**
 * @brief Changes the spawn flags.
 * @param attributes Initialized spawn attributes.
 * @param value Value to store, applied when its flag is set.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_setflags(posix_spawnattr_t* attributes, short value) noexcept {
    if (attributes == nullptr || (static_cast<unsigned>(value) & ~MINIOS_SPAWN_VALID_FLAGS) != 0) {
        return EINVAL;
    }

    attributes->flags_ = value;
    return 0;
}

/**
 * @brief Reads the stored spawn scheduling policy.
 * @param attributes Initialized spawn attributes.
 * @param policy Receives the stored policy.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_getschedpolicy(
    const posix_spawnattr_t* attributes,
    int*                     policy) noexcept {
    if (attributes == nullptr || policy == nullptr) {
        return EINVAL;
    }
    *policy = attributes->sched_policy_;
    return 0;
}

/**
 * @brief Stores a supported spawn scheduling policy.
 * @param attributes Initialized spawn attributes.
 * @param policy Requested scheduling policy.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_setschedpolicy(posix_spawnattr_t* attributes, int policy) noexcept {
    if (attributes == nullptr || !IsSchedulingPolicy(policy)) {
        return EINVAL;
    }

    attributes->sched_policy_ = policy;
    return 0;
}

/**
 * @brief Reads the stored spawn scheduling priority.
 * @param attributes Initialized spawn attributes.
 * @param parameters Receives the stored priority.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_getschedparam(
    const posix_spawnattr_t* attributes,
    sched_param*             parameters) noexcept {
    if (attributes == nullptr || parameters == nullptr) {
        return EINVAL;
    }

    parameters->sched_priority = attributes->sched_priority_;
    return 0;
}

/**
 * @brief Stores a priority for the policy selected when spawning.
 * @param attributes Initialized spawn attributes.
 * @param parameters Requested priority.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_setschedparam(
    posix_spawnattr_t* attributes,
    const sched_param* parameters) noexcept {
    if (attributes == nullptr || parameters == nullptr || parameters->sched_priority < 0 ||
        parameters->sched_priority > kSchedMaximumPriority) {
        return EINVAL;
    }

    attributes->sched_priority_ = parameters->sched_priority;
    return 0;
}

/**
 * @brief Reads the spawn process group.
 * @param attributes Initialized spawn attributes.
 * @param value Receives the stored value.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_getpgroup(
    const posix_spawnattr_t* attributes,
    pid_t*                   value) noexcept {
    if (attributes == nullptr || value == nullptr) {
        return EINVAL;
    }
    *value = static_cast<pid_t>(attributes->group_);
    return 0;
}

/**
 * @brief Changes the spawn process group.
 * @param attributes Initialized spawn attributes.
 * @param value Value to store, applied when its flag is set.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_setpgroup(posix_spawnattr_t* attributes, pid_t value) noexcept {
    if (attributes == nullptr || value < 0) {
        return EINVAL;
    }

    attributes->group_ = value;
    return 0;
}

/**
 * @brief Reads the signals reset to their default disposition.
 * @param attributes Initialized spawn attributes.
 * @param value Receives the stored value.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_getsigdefault(
    const posix_spawnattr_t* attributes,
    sigset_t*                value) noexcept {
    if (attributes == nullptr || value == nullptr) {
        return EINVAL;
    }
    *value = static_cast<sigset_t>(attributes->defaults_);
    return 0;
}

/**
 * @brief Changes the signals reset to their default disposition.
 * @param attributes Initialized spawn attributes.
 * @param value Value to store, applied when its flag is set.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_setsigdefault(
    posix_spawnattr_t* attributes,
    const sigset_t*    value) noexcept {
    if (attributes == nullptr || value == nullptr) {
        return EINVAL;
    }

    attributes->defaults_ = *value;
    return 0;
}

/**
 * @brief Reads the initial blocked signal set.
 * @param attributes Initialized spawn attributes.
 * @param value Receives the stored value.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_getsigmask(
    const posix_spawnattr_t* attributes,
    sigset_t*                value) noexcept {
    if (attributes == nullptr || value == nullptr) {
        return EINVAL;
    }
    *value = static_cast<sigset_t>(attributes->mask_);
    return 0;
}

/**
 * @brief Changes the initial blocked signal set.
 * @param attributes Initialized spawn attributes.
 * @param value Value to store, applied when its flag is set.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_setsigmask(
    posix_spawnattr_t* attributes,
    const sigset_t*    value) noexcept {
    if (attributes == nullptr || value == nullptr) {
        return EINVAL;
    }

    attributes->mask_ = *value;
    return 0;
}

/**
 * @brief Collects an exited child or waits for one.
 * @param pid PID of the target or -1 for any child.
 * @param status Optional wait status output.
 * @param options Zero or WNOHANG.
 * @return Reaped PID, zero for WNOHANG, or -1 with errno set.
 */
extern "C" pid_t waitpid(pid_t pid, int* status, int options) noexcept {
    return static_cast<pid_t>(
        PosixResult(Invoke(Syscall::WAITPID, pid, reinterpret_cast<uintptr_t>(status), options)));
}

/**
 * @brief Requests a private anonymous or file-backed mapping.
 * @param address Null address for placement chosen by the kernel.
 * @param length Size in bytes.
 * @param protection POSIX protection bits.
 * @param flags POSIX mapping flags.
 * @param fd Regular-file descriptor, or -1 for an anonymous mapping.
 * @param offset Page-aligned file offset, or zero for an anonymous mapping.
 * @return Address or MAP_FAILED with errno set.
 */
extern "C" void*
mmap(void* address, size_t length, int protection, int flags, int fd, off_t offset) noexcept {
    return reinterpret_cast<void*>(PosixResult(Invoke(
        Syscall::MMAP,
        reinterpret_cast<uintptr_t>(address),
        length,
        protection,
        flags,
        fd,
        offset)));
}

/**
 * @brief Flushes a mapped interval using the filesystem snapshot operation.
 */
extern "C" int msync(void* address, size_t length, int flags) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::MSYNC, reinterpret_cast<uintptr_t>(address), length, flags)));
}

/**
 * @brief Keeps the covered pages resident until unlock, unmap or image replacement.
 * @param address First user byte of the range.
 * @param length Range length in bytes.
 * @return Zero on success or -1 with errno set.
 */
extern "C" int mlock(const void* address, size_t length) noexcept {
    return PosixResult(Invoke(Syscall::MLOCK, reinterpret_cast<uintptr_t>(address), length));
}

/**
 * @brief Releases the residency guarantee on each page touched by the range.
 * @param address First user byte of the range.
 * @param length Range length in bytes.
 * @return Zero on success or -1 with errno set.
 */
extern "C" int munlock(const void* address, size_t length) noexcept {
    return PosixResult(Invoke(Syscall::MUNLOCK, reinterpret_cast<uintptr_t>(address), length));
}

/**
 * @brief Changes reclaim hints for a mapped range.
 */
extern "C" int madvise(void* address, size_t length, int advice) noexcept {
    return static_cast<int>(PosixResult(
        Invoke(Syscall::MADVISE, reinterpret_cast<uintptr_t>(address), length, advice)));
}

/**
 * @brief Updates an existing page range without transferring ownership.
 */
extern "C" int mprotect(void* address, size_t length, int protection) noexcept {
    return static_cast<int>(PosixResult(
        Invoke(Syscall::MPROTECT, reinterpret_cast<uintptr_t>(address), length, protection)));
}

/**
 * @brief Releases private pages.
 * @param address Page-aligned first page.
 * @param length Size in bytes.
 * @return Zero or -1 with errno set.
 */
extern "C" int munmap(void* address, size_t length) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::MUNMAP, reinterpret_cast<uintptr_t>(address), length)));
}

/**
 * @brief Opens a POSIX socket descriptor in the calling process.
 * @param domain Socket address family.
 * @param type Socket type.
 * @param protocol Transport protocol number.
 * @return Descriptor or -1 with errno set.
 */
extern "C" int socket(int domain, int type, int protocol) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::SOCKET, domain, type, protocol)));
}

/**
 * @brief Creates two local endpoints in one descriptor transaction.
 * @param domain Local address family.
 * @param type Communication semantics and descriptor creation flags.
 * @param protocol Default transport selector.
 * @param pair Writable array of two descriptor numbers.
 * @return Zero or -1 with errno set.
 */
extern "C" int socketpair(int domain, int type, int protocol, int pair[2]) noexcept {
    return static_cast<int>(PosixResult(
        Invoke(Syscall::SOCKETPAIR, domain, type, protocol, reinterpret_cast<uintptr_t>(pair))));
}

/**
 * @brief Binds an open socket to a local address.
 * @param fd Socket descriptor.
 * @param address Local sockaddr.
 * @param length Address length.
 * @return Zero or -1 with errno set.
 */
extern "C" int bind(int fd, const sockaddr* address, socklen_t length) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::BIND, fd, reinterpret_cast<uintptr_t>(address), length)));
}

/**
 * @brief Sends one UDP packet to its destination.
 * @param fd Socket descriptor.
 * @param buffer Borrowed payload bytes.
 * @param length Payload length.
 * @param flags Send flags.
 * @param address Remote address.
 * @param addressLength Supplied address length.
 * @return Sent payload size or -1 with errno set.
 */
extern "C" ssize_t sendto(
    int             fd,
    const void*     buffer,
    size_t          length,
    int             flags,
    const sockaddr* address,
    socklen_t       addressLength) noexcept {
    return PosixResult(Invoke(
        Syscall::SENDTO,
        fd,
        reinterpret_cast<uintptr_t>(buffer),
        length,
        flags,
        reinterpret_cast<uintptr_t>(address),
        addressLength));
}

/**
 * @brief Waits for and copies a UDP packet and optional source address.
 * @param fd Socket descriptor.
 * @param buffer Writable receive buffer.
 * @param length Buffer length.
 * @param flags Receive flags.
 * @param address Optional source address.
 * @param addressLength Optional source address size input and output.
 * @return Bytes copied or -1 with errno set.
 */
extern "C" ssize_t recvfrom(
    int        fd,
    void*      buffer,
    size_t     length,
    int        flags,
    sockaddr*  address,
    socklen_t* addressLength) noexcept {
    return PosixResult(Invoke(
        Syscall::RECVFROM,
        fd,
        reinterpret_cast<uintptr_t>(buffer),
        length,
        flags,
        reinterpret_cast<uintptr_t>(address),
        reinterpret_cast<uintptr_t>(addressLength)));
}

static_assert(sizeof(struct stat) == sizeof(XOS::MiniOS::Abi::FileInfo));
static_assert(sizeof(dirent) == sizeof(XOS::MiniOS::Abi::DirectoryInfo));

/**
 * @brief Opens a file with optional creation permissions.
 * @param path NUL-terminated filesystem path.
 * @param flags Open flag combination.
 * @return New descriptor or -1 with errno set.
 */
extern "C" int open(const char* path, int flags, ...) noexcept {
    mode_t mode = 0;
    if ((flags & O_CREAT) != 0) {
        va_list arguments;
        va_start(arguments, flags);
        mode = va_arg(arguments, mode_t);
        va_end(arguments);
    }
    return static_cast<int>(
        PosixResult(Invoke(Syscall::OPEN, reinterpret_cast<uintptr_t>(path), flags, mode)));
}

/**
 * @brief Reads bytes from a POSIX descriptor.
 * @param fd File descriptor number.
 * @param buffer Writable data.
 * @param count Number of bytes requested.
 * @return Bytes read, zero at EOF, or -1 with errno set.
 */
extern "C" ssize_t read(int fd, void* buffer, size_t count) noexcept {
    return PosixResult(Invoke(Syscall::READ, fd, reinterpret_cast<uintptr_t>(buffer), count));
}

static_assert(sizeof(iovec) == 16 && offsetof(iovec, iov_len) == 8);

/**
 * @brief Requests one scatter read.
 * @param fd Open descriptor.
 * @param vectors User destination array.
 * @param count Number of entries.
 * @return Byte count or -1 with errno set.
 */
extern "C" ssize_t readv(int fd, const iovec* vectors, int count) noexcept {
    return PosixResult(Invoke(Syscall::READV, fd, reinterpret_cast<uintptr_t>(vectors), count));
}

/**
 * @brief Requests one gather write.
 * @param fd Open descriptor.
 * @param vectors User source array.
 * @param count Number of entries.
 * @return Byte count or -1 with errno set.
 */
extern "C" ssize_t writev(int fd, const iovec* vectors, int count) noexcept {
    return PosixResult(Invoke(Syscall::WRITEV, fd, reinterpret_cast<uintptr_t>(vectors), count));
}

/**
 * @brief Reads regular-file bytes at the supplied offset.
 * @param fd File descriptor.
 * @param buffer Writable user bytes.
 * @param count Number of bytes requested.
 * @param offset Nonnegative byte offset.
 * @return Byte count or -1 with errno set.
 */
extern "C" ssize_t pread(int fd, void* buffer, size_t count, off_t offset) noexcept {
    return PosixResult(
        Invoke(Syscall::PREAD, fd, reinterpret_cast<uintptr_t>(buffer), count, offset));
}

/**
 * @brief Writes regular-file bytes at the supplied offset.
 * @param fd Writable descriptor.
 * @param buffer Readable user bytes.
 * @param count Number of bytes requested.
 * @param offset Nonnegative byte offset.
 * @return Byte count or -1 with errno set.
 */
extern "C" ssize_t pwrite(int fd, const void* buffer, size_t count, off_t offset) noexcept {
    return PosixResult(
        Invoke(Syscall::PWRITE, fd, reinterpret_cast<uintptr_t>(buffer), count, offset));
}

/**
 * @brief Resizes an existing file by pathname.
 * @param path NUL-terminated pathname.
 * @param length New byte size.
 * @return Zero or -1 with errno set.
 */
extern "C" int truncate(const char* path, off_t length) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::TRUNCATE, reinterpret_cast<uintptr_t>(path), length)));
}

/**
 * @brief Resizes an open writable file.
 * @param fd Writable file descriptor.
 * @param length New byte size.
 * @return Zero or -1 with errno set.
 */
extern "C" int ftruncate(int fd, off_t length) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::FTRUNCATE, fd, length)));
}

/**
 * @brief Synchronizes file data through the filesystem's snapshot commit.
 * @param fd Open file descriptor.
 * @return Zero or -1 with errno set.
 */
extern "C" int fdatasync(int fd) noexcept {
    return fsync(fd);
}

/**
 * @brief Reads a complete short entropy request into a writable buffer.
 * @param buffer User buffer.
 * @param length Requested number of bytes.
 * @return Zero or -1 with errno set.
 */
extern "C" int getentropy(void* buffer, size_t length) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::GETENTROPY, reinterpret_cast<uintptr_t>(buffer), length)));
}

/**
 * @brief Moves the current file position.
 * @param fd File descriptor number.
 * @param offset Signed delta.
 * @param whence Base of the seek.
 * @return New offset or -1 with errno set.
 */
extern "C" off_t lseek(int fd, off_t offset, int whence) noexcept {
    return PosixResult(Invoke(Syscall::LSEEK, fd, offset, whence));
}

/**
 * @brief Commits filesystem data.
 * @param fd Open file descriptor number.
 * @return Zero or -1 with errno set.
 */
extern "C" int fsync(int fd) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::FSYNC, fd)));
}

/**
 * @brief Removes a regular-file path.
 * @param path NUL-terminated filesystem name.
 * @return Zero or -1 with errno set.
 */
extern "C" int unlink(const char* path) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::UNLINK, reinterpret_cast<uintptr_t>(path))));
}

/**
 * @brief Removes an empty directory.
 * @param path NUL-terminated directory name.
 * @return Zero or -1 with errno set.
 */
extern "C" int rmdir(const char* path) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::RMDIR, reinterpret_cast<uintptr_t>(path))));
}

/**
 * @brief Creates an empty directory.
 * @param path NUL-terminated directory name.
 * @param mode Requested permissions.
 * @return Zero or -1 with errno set.
 */
extern "C" int mkdir(const char* path, mode_t mode) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::MKDIR, reinterpret_cast<uintptr_t>(path), mode)));
}

/**
 * @brief Retrieves metadata by pathname.
 * @param path NUL-terminated file path.
 * @param output Writable POSIX stat buffer.
 * @return Zero or -1 with errno set.
 */
extern "C" int stat(const char* path, struct stat* output) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::STAT, reinterpret_cast<uintptr_t>(path), reinterpret_cast<uintptr_t>(output))));
}

/**
 * @brief Retrieves metadata for an open file.
 * @param fd File descriptor number.
 * @param output Writable POSIX stat buffer.
 * @return Zero or -1 with errno set.
 */
extern "C" int fstat(int fd, struct stat* output) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::FSTAT, fd, reinterpret_cast<uintptr_t>(output))));
}

/**
 * @brief Reads directly into caller-owned storage without touching errno.
 * @param directory Live stream with a shared kernel cursor.
 * @param entry Writable output valid for one native directory record.
 * @return One record, zero at end or a negative error number.
 */
int XOS::MiniOS::User::ReadDirectoryEntry(DIR* directory, dirent* entry) noexcept {
    return static_cast<int>(
        Invoke(Syscall::READDIR, directory->fd_, reinterpret_cast<uintptr_t>(entry)));
}

/**
 * @brief Performs an active open against a peer address.
 * @param fd Stream descriptor.
 * @param address Remote socket address.
 * @param length Size of the address.
 * @return Zero or -1 with errno set.
 */
extern "C" int connect(int fd, const sockaddr* address, socklen_t length) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::CONNECT, fd, reinterpret_cast<uintptr_t>(address), length)));
}

/**
 * @brief Marks a TCP socket as listening.
 * @param fd Stream descriptor.
 * @param backlog Requested pending connection count.
 * @return Zero or -1 with errno set.
 */
extern "C" int listen(int fd, int backlog) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::LISTEN, fd, backlog)));
}

/**
 * @brief Accepts an established child and optionally writes its peer address.
 * @param fd Listening stream.
 * @param address Optional writable peer address.
 * @param length Optional address size input and output.
 * @return New descriptor or -1 with errno set.
 */
extern "C" int accept(int fd, sockaddr* address, socklen_t* length) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::ACCEPT,
        fd,
        reinterpret_cast<uintptr_t>(address),
        reinterpret_cast<uintptr_t>(length))));
}

/**
 * @brief Accepts a local socket with flags applied before publication.
 * @param fd Listening endpoint.
 * @param address Optional peer address.
 * @param length Address capacity and actual length.
 * @param flags New descriptor flags.
 * @return Descriptor or -1 with errno set.
 */
extern "C" int accept4(int fd, sockaddr* address, socklen_t* length, int flags) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::ACCEPT4,
        fd,
        reinterpret_cast<uintptr_t>(address),
        reinterpret_cast<uintptr_t>(length),
        flags)));
}

/**
 * @brief Sends an exact range from a synced packed file to an external IPv4 UDP peer.
 * @param socket Output datagram descriptor.
 * @param input Readable ordinary file.
 * @param offset Explicit position, leaving the shared file offset intact.
 * @param length Payload size between 1 and 1024 bytes.
 * @param destination Peer IPv4 socket address.
 * @param size Address length.
 * @return Payload bytes or -1 with errno set. Retry EAGAIN after neighbor discovery.
 */
extern "C" ssize_t minios_sendfileto(
    int             socket,
    int             input,
    off_t           offset,
    size_t          length,
    const sockaddr* destination,
    socklen_t       size) noexcept {
    return PosixResult(Invoke(
        Syscall::SENDFILETO,
        socket,
        input,
        offset,
        length,
        reinterpret_cast<uintptr_t>(destination),
        size));
}

/**
 * @brief Sends payload and control data in one operation.
 * @param fd Socket descriptor.
 * @param message Borrowed message.
 * @param flags Send flags.
 * @return Payload count or -1 with errno set.
 */
extern "C" ssize_t sendmsg(int fd, const msghdr* message, int flags) noexcept {
    return PosixResult(Invoke(Syscall::SENDMSG, fd, reinterpret_cast<uintptr_t>(message), flags));
}

/**
 * @brief Receives payload and control data in one operation.
 * @param fd Socket descriptor.
 * @param message Writable message.
 * @param flags Receive flags.
 * @return Payload count or -1 with errno set.
 */
extern "C" ssize_t recvmsg(int fd, msghdr* message, int flags) noexcept {
    return PosixResult(Invoke(Syscall::RECVMSG, fd, reinterpret_cast<uintptr_t>(message), flags));
}

/**
 * @brief Sends through a connected TCP stream.
 * @param fd Stream descriptor.
 * @param buffer Borrowed bytes.
 * @param length Size in bytes.
 * @param flags Applicable send flags.
 * @return Bytes staged or -1 with errno set.
 */
extern "C" ssize_t send(int fd, const void* buffer, size_t length, int flags) noexcept {
    return PosixResult(
        Invoke(Syscall::SEND, fd, reinterpret_cast<uintptr_t>(buffer), length, flags));
}

/**
 * @brief Reads available TCP bytes into caller-owned memory.
 * @param fd Stream descriptor.
 * @param buffer Writable destination.
 * @param length Available bytes in buffer.
 * @param flags Applicable receive flags.
 * @return Byte count, EOF or -1 with errno set.
 */
extern "C" ssize_t recv(int fd, void* buffer, size_t length, int flags) noexcept {
    return PosixResult(
        Invoke(Syscall::RECV, fd, reinterpret_cast<uintptr_t>(buffer), length, flags));
}

/**
 * @brief Closes one or both directions of a connected stream.
 * @param fd Stream descriptor.
 * @param how Requested shutdown direction.
 * @return Zero or -1 with errno set.
 */
extern "C" int shutdown(int fd, int how) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::SHUTDOWN, fd, how)));
}

/**
 * @brief Applies a socket option at the requested protocol level.
 * @param fd Socket descriptor.
 * @param level Socket option level.
 * @param option Option identifier.
 * @param value Borrowed option data.
 * @param length Number of option bytes.
 * @return Zero or -1 with errno set.
 */
extern "C" int
setsockopt(int fd, int level, int option, const void* value, socklen_t length) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::SETSOCKOPT, fd, level, option, reinterpret_cast<uintptr_t>(value), length)));
}

/**
 * @brief Opens an anonymous pipe with explicit flags.
 * @param fds Writable pair of pipe descriptors.
 * @param flags Creation flags.
 * @return Zero or -1 with errno set.
 */
extern "C" int pipe2(int fds[2], int flags) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::PIPE2, reinterpret_cast<uintptr_t>(fds), flags)));
}

/**
 * @brief Opens a blocking pipe with inherited descriptors.
 * @param fds Writable array of two descriptor numbers.
 * @return Zero or -1 with errno set.
 */
extern "C" int pipe(int fds[2]) noexcept {
    return pipe2(fds, 0);
}

/**
 * @brief Converts the positive kernel priority encoding to the signed public range.
 * @param which Priority selector.
 * @param who Process identifier or zero for the caller.
 * @return Signed adjustment or -1 with errno set on failure.
 */
extern "C" int getpriority(int which, int who) noexcept {
    const auto encoded = PosixResult(Invoke(Syscall::GET_PRIORITY, which, who));
    return encoded < 0 ? -1 : 20 - static_cast<int>(encoded);
}

/**
 * @brief Requests a process-wide normal scheduler weight.
 * @param which Priority selector.
 * @param who Process identifier or zero for the caller.
 * @param value Requested nice value.
 * @return Zero on success or -1 with errno set.
 */
extern "C" int setpriority(int which, int who, int value) noexcept {
    return PosixResult(Invoke(Syscall::SET_PRIORITY, which, who, value));
}

/**
 * @brief Exchanges the per-process descriptor limits in one validated system call.
 */
extern "C" int prlimit(pid_t pid, int resource, const rlimit* value, rlimit* previous) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::PRLIMIT,
        pid,
        resource,
        reinterpret_cast<uintptr_t>(value),
        reinterpret_cast<uintptr_t>(previous))));
}

/**
 * @brief Returns the current soft and hard limit pair.
 */
extern "C" int getrlimit(int resource, rlimit* value) noexcept {
    return value ? prlimit(0, resource, nullptr, value) : static_cast<int>(PosixResult(-EFAULT));
}

/**
 * @brief Adjusts limits within the inherited maximum.
 */
extern "C" int setrlimit(int resource, const rlimit* value) noexcept {
    return value ? prlimit(0, resource, value, nullptr) : static_cast<int>(PosixResult(-EFAULT));
}

/**
 * @brief Closes or marks a sparse range of open descriptors.
 */
extern "C" int close_range(unsigned first, unsigned last, int flags) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::CLOSE_RANGE, first, last, flags)));
}

/**
 * @brief Reads or exchanges a named system setting.
 */
extern "C" int sysctlbyname(
    const char* name,
    void*       output,
    size_t*     length,
    const void* input,
    size_t      bytes) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::SYSCTLBYNAME,
        reinterpret_cast<uintptr_t>(name),
        reinterpret_cast<uintptr_t>(output),
        reinterpret_cast<uintptr_t>(length),
        reinterpret_cast<uintptr_t>(input),
        bytes)));
}

/**
 * @brief Opens a descriptor-backed kernel event queue.
 */
extern "C" int kqueue(void) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::KQUEUE)));
}

/**
 * @brief Applies registration changes and waits for ready events in a single syscall.
 */
extern "C" int kevent(
    int                    fd,
    const struct kevent*   changes,
    int                    count,
    struct kevent*         events,
    int                    capacity,
    const struct timespec* timeout) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::KEVENT,
        fd,
        reinterpret_cast<uintptr_t>(changes),
        count,
        reinterpret_cast<uintptr_t>(events),
        capacity,
        reinterpret_cast<uintptr_t>(timeout))));
}

/**
 * @brief Registers or releases fixed buffers on a mapped ring.
 * @param fd Ring descriptor.
 * @param opcode Registration operation.
 * @param arg User vector metadata or null.
 * @param count Number of vectors.
 * @return Zero or -1 with errno set.
 */
extern "C" int
io_uring_register(int fd, unsigned opcode, const void* arg, unsigned count) noexcept {
    return static_cast<int>(PosixResult(
        Invoke(Syscall::IO_URING_REGISTER, fd, opcode, reinterpret_cast<uintptr_t>(arg), count)));
}

/**
 * @brief Creates the descriptor and copies negotiated queue geometry.
 */
extern "C" int io_uring_setup(unsigned entries, io_uring_params* parameters) noexcept {
    return static_cast<int>(PosixResult(
        Invoke(Syscall::IO_URING_SETUP, entries, reinterpret_cast<uintptr_t>(parameters))));
}

/**
 * @brief Publishes submissions and optionally waits for a completion threshold.
 */
extern "C" int io_uring_enter(
    int           fd,
    unsigned      submit,
    unsigned      minimum,
    unsigned      flags,
    const void*   mask,
    unsigned long maskBytes) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::IO_URING_ENTER,
        fd,
        submit,
        minimum,
        flags,
        reinterpret_cast<uintptr_t>(mask),
        maskBytes)));
}

/**
 * @brief Transfers data directly between kernel pipe buffers.
 */
extern "C" ssize_t splice(
    int      input,
    off_t*   inOffset,
    int      output,
    off_t*   outOffset,
    size_t   length,
    unsigned flags) noexcept {
    return PosixResult(Invoke(
        Syscall::SPLICE,
        input,
        reinterpret_cast<uintptr_t>(inOffset),
        output,
        reinterpret_cast<uintptr_t>(outOffset),
        length,
        flags));
}

/**
 * @brief Duplicates pipe contents without advancing the input cursor.
 */
extern "C" ssize_t tee(int input, int output, size_t length, unsigned flags) noexcept {
    return PosixResult(Invoke(Syscall::TEE, input, output, length, flags));
}

/**
 * @brief Duplicates an open descriptor into the lowest available slot.
 * @param fd Source descriptor.
 * @return New descriptor or -1 with errno set.
 */
extern "C" int dup(int fd) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::DUP, fd)));
}

/**
 * @brief Duplicates a descriptor into an explicitly chosen slot.
 * @param fd Source descriptor.
 * @param target Destination descriptor.
 * @return Target or -1 with errno set.
 */
extern "C" int dup2(int fd, int target) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::DUP2, fd, target)));
}

/**
 * @brief Controls descriptor flags, open status flags or descriptor duplication.
 * @param fd Open descriptor.
 * @param command Supported fcntl operation.
 * @return Command result or -1 with errno set.
 */
extern "C" int fcntl(int fd, int command, ...) noexcept {
    uintptr_t argument = 0;
    switch (command) {
    case F_GETLK:
    case F_SETLK: {
        va_list arguments;
        va_start(arguments, command);
        argument = reinterpret_cast<uintptr_t>(va_arg(arguments, struct flock*));
        va_end(arguments);
        break;
    }
    case F_GETFD:
    case F_GETPIPE_SZ:
    case F_GETFL:         break;
    case F_SETFD:
    case F_SETPIPE_SZ:
    case F_SETFL:
    case F_DUPFD:
    case F_DUPFD_CLOFORK:
    case F_DUPFD_CLOEXEC: {
        va_list arguments;
        va_start(arguments, command);
        argument = va_arg(arguments, int);
        va_end(arguments);
        break;
    }
    default: errno = EINVAL; return -1;
    }
    return static_cast<int>(PosixResult(Invoke(Syscall::FCNTL, fd, command, argument)));
}

/**
 * @brief Enters a new ELF image in the calling process.
 * @param path Executable pathname.
 * @param argv Argument vector.
 * @param envp Environment vector.
 * @return -1 with errno set only when the old process is retained after an error.
 */
extern "C" int execve(const char* path, char* const argv[], char* const envp[]) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::EXECVE,
        reinterpret_cast<uintptr_t>(path),
        reinterpret_cast<uintptr_t>(argv),
        reinterpret_cast<uintptr_t>(envp))));
}

/**
 * @brief Initializes a bounded list of spawn file actions.
 * @param actions Writable container.
 * @return Zero, or EINVAL for a null pointer.
 */
extern "C" int posix_spawn_file_actions_init(posix_spawn_file_actions_t* actions) noexcept {
    if (actions == nullptr) {
        return EINVAL;
    }
    *actions = {};
    return 0;
}

/**
 * @brief Discards a spawn action list.
 * @param actions Initialized container.
 * @return Zero, or EINVAL for a null pointer.
 */
extern "C" int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t* actions) noexcept {
    return posix_spawn_file_actions_init(actions);
}

namespace {

/**
 * @brief Adds a prepared action to the end of a bounded list.
 * @param actions Initialized container.
 * @param action Copied descriptor operation.
 * @return Zero or a positive error number.
 */
int AppendAction(posix_spawn_file_actions_t* actions, const MiniOSSpawnAction& action) noexcept {
    if (actions == nullptr || actions->count_ > MINIOS_SPAWN_ACTION_LIMIT) {
        return EINVAL;
    }
    if (actions->count_ == MINIOS_SPAWN_ACTION_LIMIT) {
        return ENOMEM;
    }
    actions->values_[actions->count_++] = action;
    return 0;
}

}  // namespace

/**
 * @brief Adds a close operation for the child.
 * @param actions Initialized container.
 * @param fd Descriptor to close.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawn_file_actions_addclose(
    posix_spawn_file_actions_t* actions,
    int                         fd) noexcept {
    return fd < 0 ? EBADF : AppendAction(actions, {MINIOS_SPAWN_CLOSE, fd, 0, 0, 0, {}});
}

/**
 * @brief Adds an inherited descriptor duplication for the child.
 * @param actions Initialized container.
 * @param fd Source descriptor.
 * @param target Destination descriptor.
 * @return Zero or a positive error number.
 */
extern "C" int
posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t* actions, int fd, int target) noexcept {
    return fd < 0 || target < 0 ? EBADF
                                : AppendAction(actions, {MINIOS_SPAWN_DUP2, fd, target, 0, 0, {}});
}

/**
 * @brief Copies an open action and pathname for child-side descriptor installation.
 * @param actions Initialized container.
 * @param fd Destination descriptor.
 * @param path Readable NUL-terminated pathname.
 * @param flags Open flags.
 * @param mode Creation permissions.
 * @return Zero or a positive error.
 */
extern "C" int posix_spawn_file_actions_addopen(
    posix_spawn_file_actions_t* actions,
    int                         fd,
    const char*                 path,
    int                         flags,
    mode_t                      mode) noexcept {
    if (fd < 0 || path == nullptr) {
        return fd < 0 ? EBADF : EINVAL;
    }
    MiniOSSpawnAction action{MINIOS_SPAWN_OPEN, 0, fd, static_cast<unsigned>(flags), mode, {}};
    for (size_t index = 0; index < sizeof(action.path_); ++index) {
        action.path_[index] = path[index];
        if (path[index] == '\0') {
            return AppendAction(actions, action);
        }
    }
    return ENAMETOOLONG;
}

/**
 * @brief Opens a path based on a directory descriptor.
 * @param dirfd Directory descriptor or AT_FDCWD.
 * @param path Pathname to open.
 * @param flags Access flags with an additional mode_t for O_CREAT.
 * @return Descriptor or -1 with errno set.
 */
extern "C" int openat(int dirfd, const char* path, int flags, ...) noexcept {
    mode_t mode = 0;
    if ((flags & O_CREAT) != 0) {
        va_list arguments;
        va_start(arguments, flags);
        mode = va_arg(arguments, mode_t);
        va_end(arguments);
    }
    return static_cast<int>(PosixResult(
        Invoke(Syscall::OPENAT, dirfd, reinterpret_cast<uintptr_t>(path), flags, mode)));
}

/**
 * @brief Changes the caller's working directory by pathname.
 * @param path Directory pathname.
 * @return Zero or -1 with errno set.
 */
extern "C" int chdir(const char* path) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::CHDIR, reinterpret_cast<uintptr_t>(path))));
}

/**
 * @brief Changes the caller's working directory by descriptor.
 * @param fd Directory descriptor.
 * @return Zero or -1 with errno set.
 */
extern "C" int fchdir(int fd) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::FCHDIR, fd)));
}

/**
 * @brief Copies the current absolute directory path.
 * @param buffer Writable destination.
 * @param size Available bytes including the NUL terminator.
 * @return Supplied buffer or null with errno set.
 */
extern "C" char* getcwd(char* buffer, size_t size) noexcept {
    const auto status =
        PosixResult(Invoke(Syscall::GETCWD, reinterpret_cast<uintptr_t>(buffer), size));
    return status == 0 ? buffer : nullptr;
}

/**
 * @brief Creates a directory relative to a descriptor.
 * @param dirfd Directory descriptor or AT_FDCWD.
 * @param path New directory name.
 * @param mode Creation permissions.
 * @return Zero or -1 with errno set.
 */
extern "C" int mkdirat(int dirfd, const char* path, mode_t mode) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::MKDIRAT, dirfd, reinterpret_cast<uintptr_t>(path), mode)));
}

/**
 * @brief Reads metadata for a file or directory relative to a descriptor.
 * @param dirfd Directory descriptor or AT_FDCWD.
 * @param path Object to query.
 * @param output Destination metadata record.
 * @param flags Zero or AT_SYMLINK_NOFOLLOW.
 * @return Zero or -1 with errno set.
 */
extern "C" int fstatat(int dirfd, const char* path, struct stat* output, int flags) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::FSTATAT,
        dirfd,
        reinterpret_cast<uintptr_t>(path),
        reinterpret_cast<uintptr_t>(output),
        flags)));
}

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
    return static_cast<int>(PosixResult(Invoke(
        Syscall::SYMLINKAT,
        reinterpret_cast<uintptr_t>(target),
        dirfd,
        reinterpret_cast<uintptr_t>(path))));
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
    return PosixResult(Invoke(
        Syscall::READLINKAT,
        dirfd,
        reinterpret_cast<uintptr_t>(path),
        reinterpret_cast<uintptr_t>(output),
        capacity));
}

/**
 * @brief Retrieves metadata of the named entry itself.
 * @param path NUL-terminated pathname.
 * @param output Writable stat record.
 * @return Zero or -1 with errno set.
 */
extern "C" int lstat(const char* path, struct stat* output) noexcept {
    return fstatat(AT_FDCWD, path, output, AT_SYMLINK_NOFOLLOW);
}

/**
 * @brief Removes an entry relative to a directory descriptor.
 * @param dirfd Directory descriptor or AT_FDCWD.
 * @param path Target pathname.
 * @param flags Zero or AT_REMOVEDIR.
 * @return Zero or -1 with errno set.
 */
extern "C" int unlinkat(int dirfd, const char* path, int flags) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::UNLINKAT, dirfd, reinterpret_cast<uintptr_t>(path), flags)));
}

/**
 * @brief Atomically replaces a pathname relative to the current directory.
 * @param old_path Existing pathname.
 * @param new_path Replacement pathname.
 * @return Zero or -1 with errno set.
 */
extern "C" int rename(const char* old_path, const char* new_path) noexcept {
    return renameat(AT_FDCWD, old_path, AT_FDCWD, new_path);
}

/**
 * @brief Atomically moves an entry using independent directory descriptors.
 * @param old_dirfd Source directory descriptor or AT_FDCWD.
 * @param old_path Source name.
 * @param new_dirfd Destination directory descriptor or AT_FDCWD.
 * @param new_path Replacement name.
 * @return Zero or -1 with errno set.
 */
extern "C" int
renameat(int old_dirfd, const char* old_path, int new_dirfd, const char* new_path) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::RENAMEAT,
        old_dirfd,
        reinterpret_cast<uintptr_t>(old_path),
        new_dirfd,
        reinterpret_cast<uintptr_t>(new_path))));
}

static_assert(sizeof(struct pollfd) == sizeof(XOS::MiniOS::Abi::PollEntry));
static_assert(offsetof(struct pollfd, revents) == offsetof(XOS::MiniOS::Abi::PollEntry, result_));
static_assert(sizeof(struct timespec) == sizeof(XOS::MiniOS::Abi::TimeValue));
static_assert(
    offsetof(struct timespec, tv_nsec) == offsetof(XOS::MiniOS::Abi::TimeValue, nanoseconds_));

/**
 * @brief Waits for descriptor readiness or the requested timeout.
 * @param descriptors Array of requested and returned events.
 * @param count Number of array entries.
 * @param timeout Milliseconds or a negative value to wait indefinitely.
 * @return Number ready or -1 with errno set.
 */
extern "C" int poll(struct pollfd* descriptors, nfds_t count, int timeout) noexcept {
    return static_cast<int>(PosixResult(
        Invoke(Syscall::POLL, reinterpret_cast<uintptr_t>(descriptors), count, timeout)));
}

/**
 * @brief Passes native pollfd entries and an optional signal mask to one wait syscall.
 * @param descriptors Array of current descriptor interests.
 * @param count Number of entries.
 * @param timeout Optional relative time.
 * @param mask Optional mask used only during the wait.
 * @return Ready descriptor count or -1 with errno set.
 */
extern "C" int ppoll(
    struct pollfd*         descriptors,
    nfds_t                 count,
    const struct timespec* timeout,
    const sigset_t*        mask) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::PPOLL,
        reinterpret_cast<uintptr_t>(descriptors),
        count,
        reinterpret_cast<uintptr_t>(timeout),
        reinterpret_cast<uintptr_t>(mask),
        sizeof(sigset_t))));
}

/**
 * @brief Submits an atomic signal-aware descriptor wait to the kernel.
 * @param count Highest inspected descriptor plus one.
 * @param readers Optional input readiness bitset.
 * @param writers Optional output readiness bitset.
 * @param exceptions Optional priority event bitset.
 * @param timeout Optional relative interval.
 * @param mask Optional temporary signal mask.
 * @return Total ready bits or -1 with errno set.
 */
extern "C" int pselect(
    int                    count,
    fd_set*                readers,
    fd_set*                writers,
    fd_set*                exceptions,
    const struct timespec* timeout,
    const sigset_t*        mask) noexcept {
    static_assert(FD_SETSIZE == XOS::MiniOS::Abi::kSelectSetSize);
    return static_cast<int>(PosixResult(Invoke(
        Syscall::PSELECT,
        count,
        reinterpret_cast<uintptr_t>(readers),
        reinterpret_cast<uintptr_t>(writers),
        reinterpret_cast<uintptr_t>(exceptions),
        reinterpret_cast<uintptr_t>(timeout),
        reinterpret_cast<uintptr_t>(mask))));
}

/**
 * @brief Converts select's microsecond interval and performs the same descriptor scan as pselect.
 * @param count Highest inspected descriptor plus one.
 * @param readers Optional input readiness bitset.
 * @param writers Optional output readiness bitset.
 * @param exceptions Optional priority event bitset.
 * @param timeout Optional relative interval in microseconds.
 * @return Total ready bits or -1 with errno set.
 */
extern "C" int select(
    int             count,
    fd_set*         readers,
    fd_set*         writers,
    fd_set*         exceptions,
    struct timeval* timeout) noexcept {
    if (timeout == nullptr) {
        return pselect(count, readers, writers, exceptions, nullptr, nullptr);
    }
    if (timeout->tv_sec < 0 || timeout->tv_usec < 0 || timeout->tv_usec >= 1000000) {
        errno = EINVAL;
        return -1;
    }

    const timespec interval{timeout->tv_sec, timeout->tv_usec * 1000};
    return pselect(count, readers, writers, exceptions, &interval, nullptr);
}

/**
 * @brief Reads a supported clock.
 * @param clock Clock ID.
 * @param time Writable current time.
 * @return Zero or -1 with errno set.
 */
extern "C" int clock_gettime(clockid_t clock, struct timespec* time) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::CLOCK_GETTIME, clock, reinterpret_cast<uintptr_t>(time))));
}

/**
 * @brief Reports a supported clock's resolution.
 * @param clock Clock ID.
 * @param resolution Optional writable resolution result.
 * @return Zero or -1 with errno set.
 */
extern "C" int clock_getres(clockid_t clock, struct timespec* resolution) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::CLOCK_GETRES, clock, reinterpret_cast<uintptr_t>(resolution))));
}

/**
 * @brief Sleeps on the monotonic clock for a relative time.
 * @param request Sleep duration.
 * @param remaining Optional remaining duration on interruption.
 * @return Zero or -1 with errno set.
 */
extern "C" int nanosleep(const struct timespec* request, struct timespec* remaining) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::CLOCK_NANOSLEEP,
        CLOCK_MONOTONIC,
        0,
        reinterpret_cast<uintptr_t>(request),
        reinterpret_cast<uintptr_t>(remaining))));
}

/**
 * @brief Waits until a relative or absolute timer expires.
 * @param clock Selected clock ID.
 * @param flags Relative or absolute mode.
 * @param request Duration or timestamp.
 * @param remaining Optional remaining relative duration.
 * @return Zero or an error number.
 */
extern "C" int clock_nanosleep(
    clockid_t              clock,
    int                    flags,
    const struct timespec* request,
    struct timespec*       remaining) noexcept {
    return static_cast<int>(-Invoke(
        Syscall::CLOCK_NANOSLEEP,
        clock,
        flags,
        reinterpret_cast<uintptr_t>(request),
        reinterpret_cast<uintptr_t>(remaining)));
}

/**
 * @brief Reads one socket option into a caller-owned buffer.
 * @param fd Socket descriptor.
 * @param level Socket option protocol level.
 * @param option Option identifier.
 * @param value Writable option bytes.
 * @param length Supplied capacity and returned byte count.
 * @return Zero or -1 with errno set.
 */
extern "C" int getsockopt(int fd, int level, int option, void* value, socklen_t* length) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::GETSOCKOPT,
        fd,
        level,
        option,
        reinterpret_cast<uintptr_t>(value),
        reinterpret_cast<uintptr_t>(length))));
}

/**
 * @brief Reads the local address of the socket.
 * @param fd Socket descriptor.
 * @param address Writable socket address.
 * @param length Supplied capacity and actual socket address length.
 * @return Zero or -1 with errno set.
 */
extern "C" int getsockname(int fd, sockaddr* address, socklen_t* length) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::GETSOCKNAME,
        fd,
        reinterpret_cast<uintptr_t>(address),
        reinterpret_cast<uintptr_t>(length))));
}

/**
 * @brief Returns the address of the connected peer.
 * @param fd Connected socket descriptor.
 * @param address Writable peer address.
 * @param length Supplied capacity and actual peer address length.
 * @return Zero or -1 with errno set.
 */
extern "C" int getpeername(int fd, sockaddr* address, socklen_t* length) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::GETPEERNAME,
        fd,
        reinterpret_cast<uintptr_t>(address),
        reinterpret_cast<uintptr_t>(length))));
}

extern "C" int minios_suspend(unsigned milliseconds) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::SYSTEM_SUSPEND, milliseconds)));
}

/**
 * @brief Forks the calling process with POSIX parent and child return values.
 */
extern "C" pid_t minios_container_fork() noexcept {
    return static_cast<pid_t>(PosixResult(Invoke(Syscall::CONTAINER_FORK)));
}

/**
 * @brief Creates a child in the current namespaces.
 */
extern "C" pid_t _Fork() noexcept {
    return static_cast<pid_t>(PosixResult(Invoke(Syscall::FORK)));
}

/**
 * @brief Returns the native identity of the calling thread.
 */
extern "C" pthread_t pthread_self() noexcept {
    return static_cast<pthread_t>(Invoke(Syscall::GETTID));
}

/**
 * @brief Clears all bits in the caller's set at set.
 */
extern "C" int sigemptyset(sigset_t* set) noexcept {
    *set = 0;
    return 0;
}

/**
 * @brief Sets all representable signal bits in set.
 */
extern "C" int sigfillset(sigset_t* set) noexcept {
    *set = UINT64_MAX;
    return 0;
}

/**
 * @brief Adds a validated signal number to set.
 */
extern "C" int sigaddset(sigset_t* set, int number) noexcept {
    if (number <= 0 || number > 64) {
        errno = EINVAL;
        return -1;
    }
    *set |= uint64_t{1} << (number - 1);
    return 0;
}

/**
 * @brief Removes a validated signal number from set.
 */
extern "C" int sigdelset(sigset_t* set, int number) noexcept {
    if (number <= 0 || number > 64) {
        errno = EINVAL;
        return -1;
    }
    *set &= ~(uint64_t{1} << (number - 1));
    return 0;
}

/**
 * @brief Tests the membership of a validated signal number in set.
 */
extern "C" int sigismember(const sigset_t* set, int number) noexcept {
    if (number <= 0 || number > 64) {
        errno = EINVAL;
        return -1;
    }

    return (*set >> (number - 1)) & 1;
}

/**
 * @brief Directs number to the process with the specified PID.
 */
extern "C" int kill(pid_t pid, int number) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::KILL, pid, number)));
}

/**
 * @brief Directs number to the current thread.
 */
extern "C" int raise(int number) noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::TGKILL, getpid(), pthread_self(), number)));
}

/**
 * @brief Directs number to a thread in this process, returning errors directly.
 */
extern "C" int pthread_kill(pthread_t thread, int number) noexcept {
    return static_cast<int>(-Invoke(Syscall::TGKILL, getpid(), thread, number));
}

/**
 * @brief Installs a disposition and returns the old action when requested.
 */
extern "C" int
sigaction(int number, const struct sigaction* action, struct sigaction* old) noexcept {
    using XOS::MiniOS::Abi::SignalAction;

    SignalAction setting{};
    SignalAction original{};
    if (action != nullptr) {
        setting.handler_ = (action->sa_flags & SA_SIGINFO) != 0
                               ? reinterpret_cast<uintptr_t>(action->sa_sigaction)
                               : reinterpret_cast<uintptr_t>(action->sa_handler);
        setting.flags_   = action->sa_flags;
        setting.mask_    = action->sa_mask;
    }
    const int result = static_cast<int>(PosixResult(Invoke(
        Syscall::SIGACTION,
        number,
        action != nullptr ? reinterpret_cast<uintptr_t>(&setting) : 0,
        old != nullptr ? reinterpret_cast<uintptr_t>(&original) : 0,
        sizeof(sigset_t))));
    if (result == 0 && old != nullptr) {
        old->sa_flags = static_cast<unsigned>(original.flags_);
        old->sa_mask  = original.mask_;
        if ((original.flags_ & SA_SIGINFO) != 0) {
            old->sa_sigaction = reinterpret_cast<decltype(old->sa_sigaction)>(original.handler_);
        } else {
            old->sa_handler = reinterpret_cast<minios_sighandler_t>(original.handler_);
        }
    }
    return result;
}

/**
 * @brief Provides the restartable compatibility form of sigaction.
 */
extern "C" minios_sighandler_t signal(int number, minios_sighandler_t handler) noexcept {
    struct sigaction setting{};
    struct sigaction original{};
    setting.sa_handler = handler;
    setting.sa_flags   = SA_RESTART;
    return sigaction(number, &setting, &original) == 0 ? original.sa_handler : SIG_ERR;
}

/**
 * @brief Applies a thread signal mask with the normal errno convention.
 */
extern "C" int sigprocmask(int operation, const sigset_t* set, sigset_t* old) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::SIGMASK,
        operation,
        reinterpret_cast<uintptr_t>(set),
        reinterpret_cast<uintptr_t>(old),
        sizeof(sigset_t))));
}

/**
 * @brief Applies a thread signal mask using pthread's direct error return.
 */
extern "C" int pthread_sigmask(int operation, const sigset_t* set, sigset_t* old) noexcept {
    return static_cast<int>(-Invoke(
        Syscall::SIGMASK,
        operation,
        reinterpret_cast<uintptr_t>(set),
        reinterpret_cast<uintptr_t>(old),
        sizeof(sigset_t)));
}

/**
 * @brief Copies the caller's pending blocked signals into set.
 */
extern "C" int sigpending(sigset_t* set) noexcept {
    return static_cast<int>(PosixResult(
        Invoke(Syscall::SIGPENDING, reinterpret_cast<uintptr_t>(set), sizeof(sigset_t))));
}

/**
 * @brief Waits with mask installed, then returns EINTR after a caught signal.
 */
extern "C" int sigsuspend(const sigset_t* mask) noexcept {
    if (mask == nullptr) {
        errno = EFAULT;
        return -1;
    }

    return static_cast<int>(PosixResult(
        Invoke(Syscall::SIGSUSPEND, reinterpret_cast<uintptr_t>(mask), sizeof(sigset_t))));
}

/**
 * @brief Sends the caller's sigval using the kernel's queued signal entry point.
 * @param pid Target process.
 * @param number Signal number.
 * @param value Opaque value delivered with the signal.
 * @return Zero or -1 with errno set.
 */
extern "C" int sigqueue(pid_t pid, int number, union sigval value) noexcept {
    uint64_t payload;
    static_assert(sizeof(payload) == sizeof(value));
    __builtin_memcpy(&payload, &value, sizeof(payload));
    return static_cast<int>(PosixResult(Invoke(Syscall::SIGQUEUE, pid, number, payload)));
}

/**
 * @brief Accepts a signal synchronously with an optional deadline.
 * @param set Set of acceptable signals.
 * @param info Optional signal metadata output.
 * @param timeout Optional relative interval.
 * @return Signal number or -1 with errno set.
 */
extern "C" int
sigtimedwait(const sigset_t* set, siginfo_t* info, const timespec* timeout) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::SIGTIMEDWAIT,
        reinterpret_cast<uintptr_t>(set),
        reinterpret_cast<uintptr_t>(info),
        reinterpret_cast<uintptr_t>(timeout),
        sizeof(sigset_t))));
}

/**
 * @brief Accepts a signal synchronously without a deadline.
 * @param set Set of acceptable signals.
 * @param info Optional signal metadata output.
 * @return Signal number or -1 with errno set.
 */
extern "C" int sigwaitinfo(const sigset_t* set, siginfo_t* info) noexcept {
    return sigtimedwait(set, info, nullptr);
}

/**
 * @brief Accepts a blocked signal and returns errors directly without changing errno.
 * @param set Set of acceptable signals.
 * @param number Writable accepted signal number.
 * @return Zero on success or a positive error.
 */
extern "C" int sigwait(const sigset_t* set, int* number) noexcept {
    if (number == nullptr) {
        return EINVAL;
    }
    int64_t result;
    do {
        result =
            Invoke(Syscall::SIGTIMEDWAIT, reinterpret_cast<uintptr_t>(set), 0, 0, sizeof(sigset_t));
    } while (result == -XOS::MiniOS::Abi::kInterrupted);
    if (result < 0) {
        return static_cast<int>(-result);
    }
    *number = static_cast<int>(result);
    return 0;
}

/**
 * @brief Waits atomically with the caller's current signal mask.
 */
extern "C" int pause() noexcept {
    return static_cast<int>(PosixResult(Invoke(Syscall::SIGSUSPEND, 0, sizeof(sigset_t))));
}

/**
 * @brief Installs or queries the caller's alternate handler stack.
 */
extern "C" int sigaltstack(const stack_t* stack, stack_t* old) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::SIGALTSTACK,
        reinterpret_cast<uintptr_t>(stack),
        reinterpret_cast<uintptr_t>(old))));
}

/**
 * @brief Returns the calling process's parent ID.
 */
extern "C" pid_t getppid() noexcept {
    return static_cast<pid_t>(Invoke(Syscall::GETPPID));
}

/**
 * @brief Returns the group of pid, using the caller for zero.
 */
extern "C" pid_t getpgid(pid_t pid) noexcept {
    return static_cast<pid_t>(PosixResult(Invoke(Syscall::GETPGID, pid)));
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
    return static_cast<int>(PosixResult(Invoke(Syscall::SETPGID, pid, group)));
}

/**
 * @brief Returns the session of pid, using the caller for zero.
 */
extern "C" pid_t getsid(pid_t pid) noexcept {
    return static_cast<pid_t>(PosixResult(Invoke(Syscall::GETSID, pid)));
}

/**
 * @brief Establishes a new session without a controlling terminal.
 */
extern "C" pid_t setsid() noexcept {
    return static_cast<pid_t>(PosixResult(Invoke(Syscall::SETSID)));
}

/**
 * @brief Sends a terminal control request to a descriptor.
 * @param fd Terminal descriptor.
 * @param request Ioctl number. An additional argument depends on the request.
 * @return Request result or -1 with errno set.
 */
extern "C" int ioctl(int fd, unsigned long request, ...) noexcept {
    using namespace XOS::MiniOS::Abi;
    uintptr_t value = 0;
    va_list   arguments;
    va_start(arguments, request);
    switch (request) {
    case EPIOCSPARAMS:
    case EPIOCGPARAMS:
        value = reinterpret_cast<uintptr_t>(va_arg(arguments, struct epoll_params*));
        break;
    case kTtySetControlling:
    case kTtyPtyPeer:
    case kTcBreak:
    case kTcFlush:           value = static_cast<unsigned>(va_arg(arguments, int)); break;
    case kTcGet:
    case kTcSet:
    case kTcSetDrain:
    case kTcSetFlush:
        value = reinterpret_cast<uintptr_t>(va_arg(arguments, struct termios*));
        break;
    case kTtyGetSize:
    case kTtySetSize:
        value = reinterpret_cast<uintptr_t>(va_arg(arguments, struct winsize*));
        break;
    case kTtyGetGroup:
    case kTtySetGroup:
    case kTtyGetSession:
    case kTtyBytes:
    case kTtyPtyLock:    value = reinterpret_cast<uintptr_t>(va_arg(arguments, int*)); break;
    case kTtyPtyNumber:  value = reinterpret_cast<uintptr_t>(va_arg(arguments, unsigned*)); break;
    default:             break;
    }
    va_end(arguments);
    return static_cast<int>(PosixResult(Invoke(Syscall::TERMINAL, fd, request, value)));
}

/**
 * @brief Opens a fresh pseudoterminal master.
 * @param flags File status flags such as O_RDWR and O_NOCTTY.
 * @return Master descriptor or -1 with errno set.
 */
extern "C" int posix_openpt(int flags) noexcept {
    const int fd = open("/dev/ptmx", flags);
    if (fd < 0 && errno == ENOSPC) {
        errno = EAGAIN;
    }
    return fd;
}

/**
 * @brief Verifies the master descriptor. Access to the slave is set on creation.
 * @param fd Master descriptor.
 * @return Zero or -1 with errno set.
 */
extern "C" int grantpt(int fd) noexcept {
    unsigned number;
    return ioctl(fd, TIOCGPTN, &number);
}

/**
 * @brief Unlocks a pseudoterminal slave so that it can be opened.
 * @param fd Master descriptor.
 * @return Zero or -1 with errno set.
 */
extern "C" int unlockpt(int fd) noexcept {
    int locked = 0;
    return ioctl(fd, TIOCSPTLCK, &locked);
}

/**
 * @brief Returns the pathname of the master descriptor's slave.
 * @param fd Master descriptor.
 * @param buffer Writable pathname buffer.
 * @param size Buffer bytes.
 * @return Zero or a positive errno value.
 */
extern "C" int ptsname_r(int fd, char* buffer, size_t size) noexcept {
    unsigned number;
    if (ioctl(fd, TIOCGPTN, &number) != 0) {
        return errno;
    }

    constexpr char prefix[] = "/dev/pts/";
    char           digits[10];
    size_t         count = 0;
    do {
        digits[count++] = static_cast<char>('0' + number % 10);
        number /= 10;
    } while (number != 0);
    if (buffer == nullptr || size < sizeof(prefix) + count) {
        return ERANGE;
    }
    size_t offset = 0;
    while (offset < sizeof(prefix) - 1) {
        buffer[offset] = prefix[offset];
        ++offset;
    }
    while (count != 0) {
        buffer[offset++] = digits[--count];
    }
    buffer[offset] = '\0';
    return 0;
}

/**
 * @brief Returns the slave pathname using storage valid until the next call.
 * @param fd Master descriptor.
 * @return Pathname or null with errno set.
 */
extern "C" char* ptsname(int fd) noexcept {
    static char path[sizeof("/dev/pts/") + 10];
    const int   error = ptsname_r(fd, path, sizeof(path));
    if (error != 0) {
        errno = error;
        return nullptr;
    }

    return path;
}

static_assert(sizeof(termios) == sizeof(XOS::MiniOS::Abi::TerminalAttributes));

/**
 * @brief Reads the active line discipline settings.
 * @param fd Terminal descriptor.
 * @param attributes Destination settings buffer.
 * @return Zero or -1 with errno.
 */
extern "C" int tcgetattr(int fd, struct termios* attributes) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::TERMINAL, fd, XOS::MiniOS::Abi::kTcGet, reinterpret_cast<uintptr_t>(attributes))));
}

/**
 * @brief Writes the current terminal settings using the requested queue policy.
 * @param fd Terminal descriptor.
 * @param action POSIX attribute update mode.
 * @param attributes Borrowed settings buffer.
 * @return Zero or -1 with errno.
 */
extern "C" int tcsetattr(int fd, int action, const struct termios* attributes) noexcept {
    if (action < TCSANOW || action > TCSAFLUSH) {
        errno = EINVAL;
        return -1;
    }

    return static_cast<int>(PosixResult(Invoke(
        Syscall::TERMINAL,
        fd,
        XOS::MiniOS::Abi::kTcSet + action,
        reinterpret_cast<uintptr_t>(attributes))));
}

/**
 * @brief Waits for queued UART output to drain.
 * @param fd Terminal descriptor.
 * @return Zero or -1 with errno.
 */
extern "C" int tcdrain(int fd) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::TERMINAL, fd, XOS::MiniOS::Abi::kTcBreak, 1)));
}

/**
 * @brief Discards pending bytes in the selected direction.
 * @param fd Terminal descriptor.
 * @param selector POSIX input or output queue selector.
 * @return Zero or -1 with errno.
 */
extern "C" int tcflush(int fd, int selector) noexcept {
    return static_cast<int>(
        PosixResult(Invoke(Syscall::TERMINAL, fd, XOS::MiniOS::Abi::kTcFlush, selector)));
}

/**
 * @brief Tests terminal membership through an ordinary attribute query.
 * @param fd Candidate descriptor.
 * @return One for a terminal or zero with errno.
 */
extern "C" int isatty(int fd) noexcept {
    termios attributes;
    return tcgetattr(fd, &attributes) == 0;
}

/**
 * @brief Reads the terminal's foreground process group.
 * @param fd Controlling terminal descriptor.
 * @return Group ID or -1 with errno.
 */
extern "C" pid_t tcgetpgrp(int fd) noexcept {
    pid_t         group;
    const int64_t result = PosixResult(Invoke(
        Syscall::TERMINAL,
        fd,
        XOS::MiniOS::Abi::kTtyGetGroup,
        reinterpret_cast<uintptr_t>(&group)));
    return result == 0 ? group : -1;
}

/**
 * @brief Changes the foreground process group.
 * @param fd Controlling terminal descriptor.
 * @param group New foreground group.
 * @return Zero or -1 with errno.
 */
extern "C" int tcsetpgrp(int fd, pid_t group) noexcept {
    return static_cast<int>(PosixResult(Invoke(
        Syscall::TERMINAL,
        fd,
        XOS::MiniOS::Abi::kTtySetGroup,
        reinterpret_cast<uintptr_t>(&group))));
}

/**
 * @brief Reads the terminal's controlling session ID.
 * @param fd Controlling terminal descriptor.
 * @return Session ID or -1 with errno.
 */
extern "C" pid_t tcgetsid(int fd) noexcept {
    pid_t         session;
    const int64_t result = PosixResult(Invoke(
        Syscall::TERMINAL,
        fd,
        XOS::MiniOS::Abi::kTtyGetSession,
        reinterpret_cast<uintptr_t>(&session)));
    return result == 0 ? session : -1;
}

namespace XOS::MiniOS::User {

/**
 * @brief Parks on a private word with an optional absolute expiration.
 * @param word Naturally aligned user word.
 * @param expected Value to compare before sleeping.
 * @param deadline Absolute expiration time, or null.
 * @param clock Clock of the optional deadline.
 * @return Zero or a positive error number.
 */
int WaitThreadWord(
    const uint32_t* word,
    uint32_t        expected,
    const timespec* deadline,
    clockid_t       clock,
    bool            shared,
    bool            cancellable) noexcept {
    const unsigned operation = Abi::kFutexWaitBitset | (shared ? 0 : Abi::kFutexPrivate) |
                               (clock == CLOCK_REALTIME ? Abi::kFutexRealtime : 0);
    return static_cast<int>(-Invoke(
        Abi::Syscall::FUTEX,
        reinterpret_cast<uintptr_t>(word),
        operation,
        expected,
        reinterpret_cast<uintptr_t>(deadline),
        cancellable,
        UINT32_MAX));
}

/**
 * @brief Wakes up to count threads parked on this word in the current process.
 * @param word Naturally aligned user word.
 * @param count Maximum number of threads to wake.
 */
void WakeThreadWord(const uint32_t* word, unsigned count, bool shared) noexcept {
    static_cast<void>(Invoke(
        Abi::Syscall::FUTEX,
        reinterpret_cast<uintptr_t>(word),
        Abi::kFutexWake | (shared ? 0 : Abi::kFutexPrivate),
        count));
}

/**
 * @brief Opens the exclusive desktop session and reads its geometry.
 * @param width Writable width result.
 * @param height Writable height result.
 * @return True when the caller owns the graphical devices.
 */
bool AcquireDisplay(int& width, int& height) noexcept {
    const int64_t dimensions = PosixResult(Invoke(Abi::Syscall::DISPLAY_ACQUIRE));
    if (dimensions < 0) {
        return false;
    }
    width  = static_cast<int>(dimensions >> 32);
    height = static_cast<int>(dimensions & 0xffffffff);
    return true;
}

/**
 * @brief Submits a rectangular change to the framebuffer.
 * @param pixels Borrowed pixels with a stride equal to the region width.
 * @param region Target rectangle.
 * @return True when the display accepted all rows.
 */
bool PresentPixels(const uint32_t* pixels, const Abi::DisplayRegion& region) noexcept {
    return PosixResult(Invoke(
               Abi::Syscall::DISPLAY_PRESENT,
               reinterpret_cast<uintptr_t>(pixels),
               reinterpret_cast<uintptr_t>(&region))) == 0;
}

/**
 * @brief Waits for keyboard and pointer events.
 * @param events Writable event array.
 * @param capacity Maximum events to fetch.
 * @param wakeFd Optional read descriptor whose readiness also resumes this call.
 * @return Received event count, zero when output is ready, or -1 with errno set.
 */
int ReadDisplayInput(Detail::InputEvent* events, unsigned capacity, int wakeFd) noexcept {
    const uint64_t watched = wakeFd < 0 ? 0 : static_cast<uint64_t>(wakeFd) + 1;
    return static_cast<int>(PosixResult(Invoke(
        Abi::Syscall::DISPLAY_INPUT, reinterpret_cast<uintptr_t>(events), capacity, watched)));
}

/**
 * @brief Waits for input or activity on any watched output descriptor.
 * @param events Writable event array.
 * @param capacity Maximum input events to receive.
 * @param wakeFds Borrowed output descriptors, valid until the call returns.
 * @param wakeCount Number of descriptors, or zero for input only.
 * @return Event count, zero for ready output, or -1 with errno set.
 */
int ReadDisplayInput(
    Detail::InputEvent* events,
    unsigned            capacity,
    const int*          wakeFds,
    unsigned            wakeCount) noexcept {
    if (wakeCount == 0) {
        return ReadDisplayInput(events, capacity);
    }

    return static_cast<int>(PosixResult(Invoke(
        Abi::Syscall::DISPLAY_INPUT,
        reinterpret_cast<uintptr_t>(events),
        capacity,
        reinterpret_cast<uintptr_t>(wakeFds),
        wakeCount)));
}

}  // namespace XOS::MiniOS::User

/**
 * @brief Creates a counter or semaphore.
 */
extern "C" int eventfd(unsigned initial, int flags) noexcept {
    return PosixResult(Invoke(Syscall::EVENTFD, initial, flags));
}

/**
 * @brief Reads one counter record.
 */
extern "C" int eventfd_read(int fd, eventfd_t* value) noexcept {
    return read(fd, value, sizeof(*value)) == sizeof(*value) ? 0 : -1;
}

/**
 * @brief Writes one counter record.
 */
extern "C" int eventfd_write(int fd, eventfd_t value) noexcept {
    return write(fd, &value, sizeof(value)) == sizeof(value) ? 0 : -1;
}

/**
 * @brief Opens a clock-backed timer.
 */
extern "C" int timerfd_create(int clock, int flags) noexcept {
    return PosixResult(Invoke(Syscall::TIMERFD_CREATE, clock, flags));
}

/**
 * @brief Installs a replacement timer.
 */
extern "C" int
timerfd_settime(int fd, int flags, const itimerspec* value, itimerspec* previous) noexcept {
    return PosixResult(Invoke(
        Syscall::TIMERFD_SETTIME,
        fd,
        flags,
        reinterpret_cast<uintptr_t>(value),
        reinterpret_cast<uintptr_t>(previous)));
}

/**
 * @brief Queries remaining time and repeat interval.
 */
extern "C" int timerfd_gettime(int fd, itimerspec* value) noexcept {
    return PosixResult(Invoke(Syscall::TIMERFD_GETTIME, fd, reinterpret_cast<uintptr_t>(value)));
}

/**
 * @brief Validates the legacy size hint.
 */
extern "C" int epoll_create(int size) noexcept {
    return size > 0 ? epoll_create1(0) : PosixResult(-EINVAL);
}

/**
 * @brief Opens a kernel readiness set.
 */
extern "C" int epoll_create1(int flags) noexcept {
    return PosixResult(Invoke(Syscall::EPOLL_CREATE, flags));
}

/**
 * @brief Updates a readiness subscription.
 */
extern "C" int epoll_ctl(int epfd, int operation, int fd, epoll_event* event) noexcept {
    return PosixResult(
        Invoke(Syscall::EPOLL_CTL, epfd, operation, fd, reinterpret_cast<uintptr_t>(event)));
}

/**
 * @brief Performs a millisecond wait with the current signal mask.
 */
extern "C" int epoll_wait(int epfd, epoll_event* events, int count, int timeout) noexcept {
    return epoll_pwait(epfd, events, count, timeout, nullptr);
}

/**
 * @brief Performs an atomic masked wait.
 */
extern "C" int
epoll_pwait(int epfd, epoll_event* events, int count, int timeout, const sigset_t* mask) noexcept {
    return PosixResult(Invoke(
        Syscall::EPOLL_PWAIT,
        epfd,
        reinterpret_cast<uintptr_t>(events),
        count,
        timeout,
        reinterpret_cast<uintptr_t>(mask),
        sizeof(sigset_t)));
}

/**
 * @brief Performs a high-resolution masked wait.
 */
extern "C" int epoll_pwait2(
    int             epfd,
    epoll_event*    events,
    int             count,
    const timespec* timeout,
    const sigset_t* mask) noexcept {
    return PosixResult(Invoke(
        Syscall::EPOLL_PWAIT2,
        epfd,
        reinterpret_cast<uintptr_t>(events),
        count,
        reinterpret_cast<uintptr_t>(timeout),
        reinterpret_cast<uintptr_t>(mask),
        sizeof(sigset_t)));
}

extern "C" sem_t* sem_open(const char* name, int flags, ...) noexcept {
    unsigned initial = 0;
    if (flags & O_CREAT) {
        va_list options;
        va_start(options, flags);
        static_cast<void>(va_arg(options, unsigned));
        initial = va_arg(options, unsigned);
        va_end(options);
    }
    const auto result =
        PosixResult(Invoke(Syscall::SEM_OPEN, reinterpret_cast<uintptr_t>(name), flags, initial));
    return result < 0 ? SEM_FAILED : reinterpret_cast<sem_t*>(result);
}

extern "C" int sem_close(sem_t* value) noexcept {
    return PosixResult(Invoke(Syscall::SEM_CLOSE, reinterpret_cast<uintptr_t>(value)));
}

extern "C" int sem_unlink(const char* name) noexcept {
    return PosixResult(Invoke(Syscall::SEM_UNLINK, reinterpret_cast<uintptr_t>(name)));
}

extern "C" mqd_t mq_open(const char* name, int flags, ...) noexcept {
    const mq_attr* attr = nullptr;
    if (flags & O_CREAT) {
        va_list options;
        va_start(options, flags);
        static_cast<void>(va_arg(options, unsigned));
        attr = va_arg(options, const mq_attr*);
        va_end(options);
    }
    return PosixResult(Invoke(
        Syscall::MQ_OPEN,
        reinterpret_cast<uintptr_t>(name),
        flags,
        reinterpret_cast<uintptr_t>(attr)));
}

extern "C" int mq_notify(mqd_t queue, const sigevent* event) noexcept {
    return PosixResult(Invoke(Syscall::MQ_NOTIFY, queue, reinterpret_cast<uintptr_t>(event)));
}

extern "C" int mq_close(mqd_t queue) noexcept {
    return close(queue);
}

extern "C" int mq_unlink(const char* name) noexcept {
    return PosixResult(Invoke(Syscall::MQ_UNLINK, reinterpret_cast<uintptr_t>(name)));
}

extern "C" int mq_send(mqd_t queue, const char* data, size_t size, unsigned priority) noexcept {
    return PosixResult(
        Invoke(Syscall::MQ_SEND, queue, reinterpret_cast<uintptr_t>(data), size, priority));
}

extern "C" ssize_t mq_receive(mqd_t queue, char* data, size_t size, unsigned* priority) noexcept {
    return PosixResult(Invoke(
        Syscall::MQ_RECEIVE,
        queue,
        reinterpret_cast<uintptr_t>(data),
        size,
        reinterpret_cast<uintptr_t>(priority)));
}

extern "C" int mq_timedsend(
    mqd_t           queue,
    const char*     data,
    size_t          size,
    unsigned        priority,
    const timespec* deadline) noexcept {
    return PosixResult(Invoke(
        Syscall::MQ_SEND,
        queue,
        reinterpret_cast<uintptr_t>(data),
        size,
        priority,
        reinterpret_cast<uintptr_t>(deadline)));
}

extern "C" ssize_t mq_timedreceive(
    mqd_t           queue,
    char*           data,
    size_t          size,
    unsigned*       priority,
    const timespec* deadline) noexcept {
    return PosixResult(Invoke(
        Syscall::MQ_RECEIVE,
        queue,
        reinterpret_cast<uintptr_t>(data),
        size,
        reinterpret_cast<uintptr_t>(priority),
        reinterpret_cast<uintptr_t>(deadline)));
}

extern "C" int shm_open(const char* name, int flags, mode_t mode) noexcept {
    return PosixResult(Invoke(Syscall::SHM_OPEN, reinterpret_cast<uintptr_t>(name), flags, mode));
}

extern "C" int shm_unlink(const char* name) noexcept {
    return PosixResult(Invoke(Syscall::SHM_UNLINK, reinterpret_cast<uintptr_t>(name)));
}

extern "C" int mq_getattr(mqd_t queue, mq_attr* attr) noexcept {
    return PosixResult(Invoke(Syscall::MQ_ATTR, queue, 0, reinterpret_cast<uintptr_t>(attr)));
}

extern "C" int mq_setattr(mqd_t queue, const mq_attr* attr, mq_attr* old) noexcept {
    return PosixResult(Invoke(
        Syscall::MQ_ATTR,
        queue,
        reinterpret_cast<uintptr_t>(attr),
        reinterpret_cast<uintptr_t>(old)));
}

/**
 * @brief Attaches a volume in the current namespace.
 * @param source Backing file, ignored for temporary mounts.
 * @param target Empty mount point.
 * @param type Filesystem name.
 * @param flags Reserved flags.
 * @param data Reserved options pointer.
 * @return Zero or minus one with errno set.
 */
extern "C" int mount(
    const char*   source,
    const char*   target,
    const char*   type,
    unsigned long flags,
    const void*   data) noexcept {
    return PosixResult(Invoke(
        Syscall::MOUNT,
        reinterpret_cast<uintptr_t>(source),
        reinterpret_cast<uintptr_t>(target),
        reinterpret_cast<uintptr_t>(type),
        flags,
        reinterpret_cast<uintptr_t>(data)));
}

/**
 * @brief Requests synchronous unmount.
 * @param target Mounted directory.
 * @param flags Reserved flags.
 * @return Zero or minus one with errno set.
 */
extern "C" int umount2(const char* target, int flags) noexcept {
    return PosixResult(Invoke(Syscall::UMOUNT, reinterpret_cast<uintptr_t>(target), flags));
}

/**
 * @brief Requests synchronous unmount without flags.
 * @param target Mounted directory.
 * @return Zero or minus one with errno set.
 */
extern "C" int umount(const char* target) noexcept {
    return umount2(target, 0);
}
