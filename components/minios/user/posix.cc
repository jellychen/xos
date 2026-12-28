/**
 * @file posix.cc
 * @brief AArch64 POSIX syscall wrappers and user thread startup.
 */

#include "abi/syscall.h"
#include "arch/arm64/user-call.h"
#include "abi/scheduler.h"
#include "abi/futex.h"
#include "user/display.h"
#include "user/thread-word.h"
#include "user/thread-attributes.h"
#include "abi/signal.h"
#include "abi/poll.h"
#include "abi/time.h"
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
#include "user/include/limits.h"
#include "user/include/fcntl.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/signal.h"
#include "user/include/spawn.h"
#include "user/launch.h"
#include "user/include/stdio.h"
#include "user/include/stdlib.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/select.h"
#include "user/include/sys/resource.h"
#include "user/include/sys/socket.h"
#include "user/include/sys/sysctl.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/uio.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

#include <stdarg.h>

namespace {

using XOS::MiniOS::Abi::IsSchedulingPriority;
using XOS::MiniOS::Abi::Syscall;
using XOS::MiniOS::User::Invoke;

using namespace XOS::MiniOS::User::ThreadAttributes;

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
    case _SC_PAGESIZE:                     return 4096;
    case _SC_TTY_NAME_MAX:                 return TTY_NAME_MAX;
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
#if MINIOS_MODULE_c_threads
/**
 * @brief Present only when a program uses compiler-provided thread-local variables.
 */
extern "C" void MiniOSReleaseStaticTls() noexcept __attribute__((weak));
#endif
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
#if MINIOS_MODULE_c_threads
    if (MiniOSReleaseStaticTls) {
        MiniOSReleaseStaticTls();
    }
#endif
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

/**
 * @brief Tries one spawn candidate while preserving the origin of errors.
 * @param pid Receives the child identifier on success.
 * @param path Executable path.
 * @param actions Optional descriptor actions.
 * @param attributes Optional initial process attributes.
 * @param argv Null-terminated argument strings.
 * @param envp Optional environment strings.
 * @return Zero, a positive lookup error or a negative setup error.
 */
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
 * @brief Requests a private or shared anonymous or file-backed mapping.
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
 * @brief Synchronizes shared pages and checks for locks before cache invalidation.
 * @param address Page-aligned beginning of the mapping.
 * @param length Number of bytes, rounded up to include the final page.
 * @param flags MS_SYNC or MS_ASYNC, optionally combined with MS_INVALIDATE.
 * @return Zero on success or -1 with errno set.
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

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_network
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
#endif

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

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_symlinks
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
#endif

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

#if MINIOS_MODULE_select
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
#endif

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

#if MINIOS_MODULE_named_memory
/**
 * @brief Opens shared storage outside the regular directory namespace.
 * @param name Slash-prefixed single-component object name.
 * @param flags Access and creation flags.
 * @param mode Permissions recorded at creation.
 * @return Close-on-exec descriptor or minus one with errno set.
 */
extern "C" int shm_open(const char* name, int flags, mode_t mode) noexcept {
    return PosixResult(Invoke(Syscall::SHM_OPEN, reinterpret_cast<uintptr_t>(name), flags, mode));
}

/**
 * @brief Detaches a name while retaining existing views and descriptors.
 * @param name Slash-prefixed object name.
 * @return Zero or minus one with errno set.
 */
extern "C" int shm_unlink(const char* name) noexcept {
    return PosixResult(Invoke(Syscall::SHM_UNLINK, reinterpret_cast<uintptr_t>(name)));
}
#endif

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
