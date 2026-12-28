/**
 * @file syscall.h
 * @brief Shared numbers, error values and types in the MiniOS user ABI.
 */

#ifndef MINIOS_ABI_SYSCALL_H
#define MINIOS_ABI_SYSCALL_H

#include <stdint.h>

namespace XOS::MiniOS::Abi {

/*
 * Native thread-local prefix after errno, dynamic error state and allocator bins.
 */
constexpr uintptr_t kCancellationPendingOffset = 120;
constexpr uintptr_t kCleanupHeadOffset         = 128;

/**
 * @brief End of locale data and start of the optional compiler TLS pointer.
 */
constexpr uintptr_t kThreadStorageOffset = 304;

/**
 * @brief System call ID in x8. Arguments and the signed result use x0 through x5.
 */
enum class Syscall : uint64_t {
    /**
     * @brief Write to a standard stream.
     */
    WRITE,

    /**
     * @brief Read the current process ID.
     */
    GETPID,

    /**
     * @brief Allow another runnable thread to execute.
     */
    YIELD,

    /**
     * @brief Terminate the process and all its threads.
     */
    EXIT_PROCESS,

    /**
     * @brief Start a registered ELF program in a new address space.
     */
    SPAWN,

    /**
     * @brief Wait for or reap an exited child process.
     */
    WAITPID,

    /**
     * @brief Start a thread in the current process.
     */
    CREATE_THREAD,

    /**
     * @brief Collect a thread's return value.
     */
    JOIN_THREAD,

    /**
     * @brief Terminate the calling thread.
     */
    EXIT_THREAD,

    /**
     * @brief Allocate anonymous pages in the current process.
     */
    MMAP,

    /**
     * @brief Remove a range of anonymous mappings.
     */
    MUNMAP,

    /**
     * @brief Create a socket descriptor in the current process.
     */
    SOCKET,

    /**
     * @brief Attach a local address to a socket.
     */
    BIND,

    /**
     * @brief Send a datagram.
     */
    SENDTO,

    /**
     * @brief Read a datagram and its optional source address.
     */
    RECVFROM,

    /**
     * @brief Release an open descriptor.
     */
    CLOSE,

    /**
     * @brief Open a filesystem path.
     */
    OPEN,

    /**
     * @brief Read from an open descriptor.
     */
    READ,

    /**
     * @brief Change the regular-file position.
     */
    LSEEK,

    /**
     * @brief Create a directory at a path.
     */
    MKDIR,

    /**
     * @brief Remove a regular-file directory entry.
     */
    UNLINK,

    /**
     * @brief Commit dirty filesystem data.
     */
    FSYNC,

    /**
     * @brief Read metadata for a pathname.
     */
    STAT,

    /**
     * @brief Read metadata for an open descriptor.
     */
    FSTAT,

    /**
     * @brief Read the next entry from an open directory.
     */
    READDIR,

    /**
     * @brief Remove an empty directory.
     */
    RMDIR,

    /**
     * @brief Starts a transport connection.
     */
    CONNECT,

    /**
     * @brief Enables passive opens on a socket.
     */
    LISTEN,

    /**
     * @brief Accepts a connected transport child.
     */
    ACCEPT,

    /**
     * @brief Writes to a connected stream.
     */
    SEND,

    /**
     * @brief Reads from a connected stream.
     */
    RECV,

    /**
     * @brief Closes one or both directions of a stream.
     */
    SHUTDOWN,

    /**
     * @brief Sets a supported socket option.
     */
    SETSOCKOPT,

    /**
     * @brief Creates a pair of anonymous pipe descriptors.
     */
    PIPE2,

    /**
     * @brief Duplicates a descriptor at the lowest available number.
     */
    DUP,

    /**
     * @brief Duplicates a descriptor at an explicit number.
     */
    DUP2,

    /**
     * @brief Reads or modifies descriptor flags.
     */
    FCNTL,

    /**
     * @brief Replaces the current program with a static executable.
     */
    EXECVE,

    /**
     * @brief Changes the process working directory by path.
     */
    CHDIR,

    /**
     * @brief Changes the process working directory by file descriptor.
     */
    FCHDIR,

    /**
     * @brief Copies the process's absolute working directory.
     */
    GETCWD,

    /**
     * @brief Opens a path relative to a directory descriptor.
     */
    OPENAT,

    /**
     * @brief Creates a directory relative to a directory descriptor.
     */
    MKDIRAT,

    /**
     * @brief Reads metadata relative to a directory descriptor.
     */
    FSTATAT,

    /**
     * @brief Removes a name relative to a directory descriptor.
     */
    UNLINKAT,

    /**
     * @brief Atomically changes a file or directory name.
     */
    RENAMEAT,

    /**
     * @brief Waits on a bounded array of file descriptors.
     */
    POLL,

    /**
     * @brief Reads a supported clock.
     */
    CLOCK_GETTIME,

    /**
     * @brief Reports the granularity of a supported clock.
     */
    CLOCK_GETRES,

    /**
     * @brief Sleeps until a relative or monotonic absolute deadline.
     */
    CLOCK_NANOSLEEP,

    /**
     * @brief Reads a supported socket option.
     */
    GETSOCKOPT,

    /**
     * @brief Reads the local socket address.
     */
    GETSOCKNAME,

    /**
     * @brief Reads the connected peer address.
     */
    GETPEERNAME,

    /**
     * @brief Copies the calling process and its open descriptions.
     */
    FORK,

    /**
     * @brief Reads the calling thread ID.
     */
    GETTID,

    /**
     * @brief Sends a process-directed signal.
     */
    KILL,

    /**
     * @brief Sends a thread-directed signal.
     */
    TGKILL,

    /**
     * @brief Queries or installs a signal disposition.
     */
    SIGACTION,

    /**
     * @brief Queries or updates the calling thread's signal mask.
     */
    SIGMASK,

    /**
     * @brief Queries blocked pending signals.
     */
    SIGPENDING,

    /**
     * @brief Configures an alternate signal stack.
     */
    SIGALTSTACK,

    /**
     * @brief Restores a validated handler context.
     */
    SIGRETURN,

    /**
     * @brief Atomically changes the signal mask and waits.
     */
    SIGSUSPEND,

    /**
     * @brief Returns the parent process ID.
     */
    GETPPID,

    /**
     * @brief Returns a process group ID.
     */
    GETPGID,

    /**
     * @brief Changes the process group of self or an eligible child.
     */
    SETPGID,

    /**
     * @brief Returns a process's session ID.
     */
    GETSID,

    /**
     * @brief Starts a session without a controlling terminal.
     */
    SETSID,

    /**
     * @brief Reads a regular file at an explicit offset.
     */
    PREAD,

    /**
     * @brief Writes a regular file at an explicit offset.
     */
    PWRITE,

    /**
     * @brief Changes the length of a regular file by path.
     */
    TRUNCATE,

    /**
     * @brief Changes the length of a writable open file.
     */
    FTRUNCATE,

    /**
     * @brief Obtains a short buffer of host-backed entropy.
     */
    GETENTROPY,

    /**
     * @brief Waits on descriptor sets with a timespec and an optional temporary mask.
     */
    PSELECT,

    /**
     * @brief Waits on pollfd entries with a timespec and an optional temporary mask.
     */
    PPOLL,

    /**
     * @brief Queues a signal and a user value for a process.
     */
    SIGQUEUE,

    /**
     * @brief Accepts a signal synchronously with an optional deadline.
     */
    SIGTIMEDWAIT,

    /**
     * @brief Controls a serial terminal using the fixed AArch64 ioctl records.
     */
    TERMINAL,

    /**
     * @brief Acquires the graphical devices for one process.
     */
    DISPLAY_ACQUIRE,

    /**
     * @brief Presents a rectangle from a caller-owned pixel buffer.
     */
    DISPLAY_PRESENT,

    /**
     * @brief Waits for input from the graphical session.
     */
    DISPLAY_INPUT,

    /**
     * @brief Creates a symbolic link relative to a directory descriptor.
     */
    SYMLINKAT,

    /**
     * @brief Copies a symbolic link's target without dereferencing the final link.
     */
    READLINKAT,

    /**
     * @brief Waits on or wakes a word in the calling process.
     */
    FUTEX,

    /**
     * @brief Starts a process with explicit POSIX spawn attributes in x5.
     */
    SPAWN_WITH_ATTRIBUTES,

    /**
     * @brief Starts a detached thread whose stack is reclaimed at exit.
     */
    CREATE_DETACHED_THREAD,

    /**
     * @brief Marks an existing native thread as detached.
     */
    DETACH_THREAD,

    /**
     * @brief Updates a thread's priority in its current scheduling policy.
     */
    SCHED_SETPARAM,

    /**
     * @brief Sets a thread's scheduling policy and priority together.
     */
    SCHED_SETSCHEDULER,

    /**
     * @brief Reads a thread's scheduling policy.
     */
    SCHED_GETSCHEDULER,

    /**
     * @brief Reads a thread's scheduling priority.
     */
    SCHED_GETPARAM,

    /**
     * @brief Reads the maximum priority of the selected policy.
     */
    SCHED_GET_PRIORITY_MAX,

    /**
     * @brief Reads the minimum priority of the selected policy.
     */
    SCHED_GET_PRIORITY_MIN,

    /**
     * @brief Reads the round-robin quantum.
     */
    SCHED_RR_GET_INTERVAL,

    /**
     * @brief Creates a native thread with priority in x4 and detach state in x5.
     */
    CREATE_THREAD_SCHEDULED,

    /**
     * @brief Starts a process using the extended spawn attribute record in x5.
     */
    SPAWN_WITH_SCHEDULING,

    /**
     * @brief Scatters descriptor input across user buffers.
     */
    READV,

    /**
     * @brief Gathers descriptor output from user buffers.
     */
    WRITEV,
    EVENTFD,
    TIMERFD_CREATE,
    TIMERFD_SETTIME,
    TIMERFD_GETTIME,
    EPOLL_CREATE,
    EPOLL_CTL,
    EPOLL_PWAIT,
    EPOLL_PWAIT2,
    SPLICE,
    TEE,
    IO_URING_SETUP,
    IO_URING_ENTER,
    MPROTECT,
    KQUEUE,
    KEVENT,
    PRLIMIT,
    CLOSE_RANGE,
    MSYNC,
    CPU_COUNT,
    SOCKETPAIR,
    SYSCTLBYNAME,
    MADVISE,
    CONTAINER_FORK,
    SEM_OPEN,
    SEM_CLOSE,
    SEM_UNLINK,
    MQ_OPEN,
    MQ_UNLINK,
    MQ_SEND,
    MQ_RECEIVE,
    MQ_ATTR,
    SYSTEM_SUSPEND,
    SENDMSG,
    RECVMSG,
    ACCEPT4,
    IO_URING_REGISTER,
    SENDFILETO,
    MOUNT,
    UMOUNT,
    THREAD_CANCEL,

    /**
     * @brief Positive lookup errors allow PATH retry. Negative setup errors are final.
     */
    SPAWN_CANDIDATE,
    SHM_OPEN,
    SHM_UNLINK,
    MQ_NOTIFY,
    GET_PRIORITY,
    SET_PRIORITY,
    MLOCK,
    MUNLOCK,
    CREATE_FOREGROUND_THREAD,
    FOREGROUND_LOCAL_BASE,

    /**
     * @brief Closes a queue descriptor only after verifying its type.
     */
    MQ_CLOSE,

    /**
     * @brief Atomically increments the calling process's scheduling adjustment.
     */
    NICE,

    /**
     * @brief Copies the native system identity into a caller-owned record.
     */
    UNAME,

    /**
     * @brief Copies at most the requested number of bytes of the node name.
     */
    GET_HOST_NAME,

    /**
     * @brief Relative sleep with a remainder on gates carrying three arguments.
     */
    FOREGROUND_RELATIVE_SLEEP,
};

/*
 * Positive error values returned negated by syscalls.
 */
constexpr int kPermission            = 1;
constexpr int kNoEntry               = 2;
constexpr int kExecFormat            = 8;
constexpr int kArgsTooBig            = 7;
constexpr int kIllegalSeek           = 29;
constexpr int kReadOnlyFs            = 30;
constexpr int kAccess                = 13;
constexpr int kInterrupted           = 4;
constexpr int kIo                    = 5;
constexpr int kNoThread              = 3;
constexpr int kBadDescriptor         = 9;
constexpr int kNoChild               = 10;
constexpr int kAgain                 = 11;
constexpr int kNoMemory              = 12;
constexpr int kFault                 = 14;
constexpr int kBusy                  = 16;
constexpr int kExists                = 17;
constexpr int kCrossDevice           = 18;
constexpr int kNoDevice              = 19;
constexpr int kNotDirectory          = 20;
constexpr int kIsDirectory           = 21;
constexpr int kInvalid               = 22;
constexpr int kFileLimit             = 24;
constexpr int kNotTty                = 25;
constexpr int kFileTooLarge          = 27;
constexpr int kNoSpace               = 28;
constexpr int kBrokenPipe            = 32;
constexpr int kRange                 = 34;
constexpr int kDeadlock              = 35;
constexpr int kNameTooLong           = 36;
constexpr int kNotImplemented        = 38;
constexpr int kNotEmpty              = 39;
constexpr int kLinkLoop              = 40;
constexpr int kDomainError           = 33;
constexpr int kOverflow              = 75;
constexpr int kDestinationRequired   = 89;
constexpr int kMessageSize           = 90;
constexpr int kNoProtocolOption      = 92;
constexpr int kProtocolUnsupported   = 93;
constexpr int kNotSocket             = 88;
constexpr int kSocketTypeUnsupported = 94;
constexpr int kUnsupported           = 95;
constexpr int kFamilyUnsupported     = 97;
constexpr int kAddressInUse          = 98;
constexpr int kAddressUnavailable    = 99;
constexpr int kNetworkUnreachable    = 101;
constexpr int kConnectionReset       = 104;
constexpr int kIsConnected           = 106;
constexpr int kNotConnected          = 107;
constexpr int kTimedOut              = 110;
constexpr int kConnectionRefused     = 111;
constexpr int kAlready               = 114;
constexpr int kInProgress            = 115;

/*
 * POSIX argument values supported by the MiniOS runtime on its AArch64 ABI.
 */
constexpr int kWaitNoHang        = 1;
constexpr int kWaitStopped       = 2;
constexpr int kWaitContinued     = 8;
constexpr int kProtRead          = 1;
constexpr int kProtWrite         = 2;
constexpr int kMapShared         = 1;
constexpr int kMapNoReserve      = 0x4000;
constexpr int kAdviseNormal      = 0;
constexpr int kAdviseWillNeed    = 3;
constexpr int kAdviseCold        = 20;
constexpr int kAdvisePageOut     = 21;
constexpr int kMapPrivate        = 2;
constexpr int kMapAnonymous      = 0x20;
constexpr int kUnix              = 1;
constexpr int kSequencePacket    = 5;
constexpr int kPeek              = 2;
constexpr int kWaitAll           = 0x100;
constexpr int kTruncated         = 0x20;
constexpr int kNoSignal          = 0x4000;
constexpr int kInet              = 2;
constexpr int kInet6             = 10;
constexpr int kStream            = 1;
constexpr int kTcp               = 6;
constexpr int kSocketLevel       = 1;
constexpr int kReuseAddress      = 2;
constexpr int kSocketType        = 3;
constexpr int kSocketError       = 4;
constexpr int kReceiveBuffer     = 8;
constexpr int kReceiveTimeout    = 20;
constexpr int kSendTimeout       = 21;
constexpr int kAcceptConnections = 30;
constexpr int kSocketProtocol    = 38;
constexpr int kSocketDomain      = 39;
constexpr int kMaxBacklog        = 4096;
constexpr int kDatagram          = 2;
constexpr int kUdp               = 17;
constexpr int kDontWait          = 0x40;

}  // namespace XOS::MiniOS::Abi

#endif
