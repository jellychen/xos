/**
 * @file foreground-posix.cc
 * @brief Native C linkage for the foreground process and descriptor ABI.
 */

#include "arch/foreground.h"
#include "abi/file.h"
#include "abi/foreground-spawn.h"
#include "abi/foreground-mapping.h"
#include "user/launch.h"
#include "abi/path-arguments.h"
#include "abi/positioned-io.h"
#include "user/directory-stream.h"
#include "user/foreground-call.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/poll.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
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

}  // namespace

/**
 * @brief Locates the reserved first word below each downward-growing foreground stack.
 * @return Zero-initialized storage private to this thread, copied on fork.
 */
extern "C" int* MiniOSErrno() noexcept {
    using namespace XOS::MiniOS::Detail;
    unsigned   marker;
    const auto page =
        (reinterpret_cast<uintptr_t>(&marker) - kForegroundBase) / kForegroundPageBytes;
    const auto first = page - page % kForegroundStackStride;
    return reinterpret_cast<int*>(kForegroundBase + first * kForegroundPageBytes);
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
 * @param remaining Reserved for interrupted relative sleeps.
 * @return Zero or a positive error number without changing errno.
 */
extern "C" int clock_nanosleep(
    clockid_t                  clock,
    int                        flags,
    const timespec*            request,
    [[maybe_unused]] timespec* remaining) noexcept {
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
    case _SC_OPEN_MAX:                     return XOS::MiniOS::Abi::kInitialDescriptorLimit;
    case _SC_SEM_VALUE_MAX:                return SEM_VALUE_MAX;
    case _SC_THREAD_DESTRUCTOR_ITERATIONS: return PTHREAD_DESTRUCTOR_ITERATIONS;
    case _SC_THREAD_KEYS_MAX:              return PTHREAD_KEYS_MAX;
    case _SC_PAGESIZE:                     return XOS::MiniOS::Detail::kForegroundPageBytes;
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
 * @param pid Child identifier or -1 for any child.
 * @param status Optional wait status destination.
 * @param options Zero or WNOHANG.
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
