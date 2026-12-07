/**
 * @file posix.cc
 * @brief AArch64 POSIX syscall wrappers and user thread startup.
 */

#include "abi/syscall.h"
#include "abi/directory.h"
#include "abi/file.h"
#include "user/include/dirent.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/spawn.h"
#include "user/include/stdio.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/socket.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

#include <stdarg.h>

namespace {

using XOS::MiniOS::Abi::Syscall;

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
    if (attributes != nullptr) {
        return ENOTSUP;
    }
    return static_cast<int>(-Invoke(
        Syscall::CREATE_THREAD,
        reinterpret_cast<uintptr_t>(thread),
        reinterpret_cast<uintptr_t>(EnterThread),
        reinterpret_cast<uintptr_t>(start),
        reinterpret_cast<uintptr_t>(argument)));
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
 * @brief Finishes the caller while retaining its result for collection.
 * @param result User pointer value to return to the joiner.
 */
extern "C" [[noreturn]] void pthread_exit(void* result) noexcept {
    Invoke(Syscall::EXIT_THREAD, reinterpret_cast<uintptr_t>(result));
    __builtin_unreachable();
}

/**
 * @brief Starts an embedded ELF executable with default attributes.
 * @param pid Writable child ID.
 * @param path Program path.
 * @param actions Optional ordered descriptor actions.
 * @param attributes Optional process attributes, currently required to be null.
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
    if (attributes != nullptr) {
        return ENOTSUP;
    }
    return static_cast<int>(-Invoke(
        Syscall::SPAWN,
        reinterpret_cast<uintptr_t>(pid),
        reinterpret_cast<uintptr_t>(path),
        reinterpret_cast<uintptr_t>(argv),
        reinterpret_cast<uintptr_t>(envp),
        reinterpret_cast<uintptr_t>(actions)));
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
 * @brief Requests an anonymous private mapping.
 * @param address Null address for placement chosen by the kernel.
 * @param length Size in bytes.
 * @param protection POSIX protection bits.
 * @param flags POSIX mapping flags.
 * @param fd -1 for an anonymous mapping.
 * @param offset Zero for an anonymous mapping.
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
 * @brief Releases anonymous pages.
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

/**
 * @brief One owned POSIX directory stream and its last decoded entry.
 */
struct MiniOSDir {
    /**
     * @brief Open directory descriptor.
     */
    int fd_;
    /**
     * @brief Borrowed by readdir until refreshed.
     */
    dirent entry_;
};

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
 * @brief Creates a directory stream after checking that path is a directory.
 * @param path NUL-terminated directory path.
 * @return New directory stream or null with errno set.
 */
extern "C" DIR* opendir(const char* path) noexcept {
    const int fd = open(path, O_RDONLY | O_DIRECTORY);
    if (fd < 0) {
        return nullptr;
    }
    auto* directory = static_cast<DIR*>(
        mmap(nullptr, sizeof(DIR), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (directory == MAP_FAILED) {
        const int saved = errno;
        static_cast<void>(close(fd));
        errno = saved;
        return nullptr;
    }
    directory->fd_ = fd;
    return directory;
}

/**
 * @brief Returns the next borrowed entry of an open directory stream.
 * @param directory Live stream pointer.
 * @return Entry or null at EOF or after errno is set.
 */
extern "C" dirent* readdir(DIR* directory) noexcept {
    const int64_t result = PosixResult(
        Invoke(Syscall::READDIR, directory->fd_, reinterpret_cast<uintptr_t>(&directory->entry_)));
    return result == 1 ? &directory->entry_ : nullptr;
}

/**
 * @brief Releases a directory descriptor and its associated userspace buffer.
 * @param directory Live stream.
 * @return Zero or -1 with errno set.
 */
extern "C" int closedir(DIR* directory) noexcept {
    const int result   = close(directory->fd_);
    const int saved    = errno;
    const int released = munmap(directory, sizeof(DIR));
    if (result != 0) {
        errno = saved;
        return result;
    }
    return released;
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
 * @brief Controls descriptor flags or requests descriptor duplication.
 * @param fd Open descriptor.
 * @param command Supported fcntl operation.
 * @return Command result or -1 with errno set.
 */
extern "C" int fcntl(int fd, int command, ...) noexcept {
    int argument = 0;
    switch (command) {
    case F_GETFD:         break;
    case F_SETFD:
    case F_DUPFD:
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
