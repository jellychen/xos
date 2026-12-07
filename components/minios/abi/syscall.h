/**
 * @file syscall.h
 * @brief Shared numbers, error values and types in the MiniOS user ABI.
 */

#ifndef MINIOS_ABI_SYSCALL_H
#define MINIOS_ABI_SYSCALL_H

#include <stdint.h>

namespace XOS::MiniOS::Abi {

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
};

// Positive error values returned negated by syscalls.
constexpr int kNoEntry            = 2;
constexpr int kExecFormat         = 8;
constexpr int kArgsTooBig         = 7;
constexpr int kReadOnlyFs         = 30;
constexpr int kAccess             = 13;
constexpr int kIo                 = 5;
constexpr int kNoThread           = 3;
constexpr int kBadDescriptor      = 9;
constexpr int kNoChild            = 10;
constexpr int kAgain              = 11;
constexpr int kNoMemory           = 12;
constexpr int kFault              = 14;
constexpr int kBusy               = 16;
constexpr int kExists             = 17;
constexpr int kCrossDevice        = 18;
constexpr int kNotDirectory       = 20;
constexpr int kIsDirectory        = 21;
constexpr int kInvalid            = 22;
constexpr int kFileLimit          = 24;
constexpr int kFileTooLarge       = 27;
constexpr int kNoSpace            = 28;
constexpr int kBrokenPipe         = 32;
constexpr int kRange              = 34;
constexpr int kDeadlock           = 35;
constexpr int kNameTooLong        = 36;
constexpr int kNotImplemented     = 38;
constexpr int kNotEmpty           = 39;
constexpr int kMessageSize        = 90;
constexpr int kNoProtocolOption   = 92;
constexpr int kUnsupported        = 95;
constexpr int kAddressInUse       = 98;
constexpr int kAddressUnavailable = 99;
constexpr int kNetworkUnreachable = 101;
constexpr int kConnectionReset    = 104;
constexpr int kIsConnected        = 106;
constexpr int kNotConnected       = 107;
constexpr int kTimedOut           = 110;
constexpr int kConnectionRefused  = 111;
constexpr int kAlready            = 114;

// POSIX argument values supported by the MiniOS runtime on its AArch64 ABI.
constexpr int kWaitNoHang   = 1;
constexpr int kProtRead     = 1;
constexpr int kProtWrite    = 2;
constexpr int kMapPrivate   = 2;
constexpr int kMapAnonymous = 0x20;
constexpr int kInet         = 2;
constexpr int kStream       = 1;
constexpr int kTcp          = 6;
constexpr int kSocketLevel  = 1;
constexpr int kReuseAddress = 2;
constexpr int kDatagram     = 2;
constexpr int kUdp          = 17;
constexpr int kDontWait     = 0x40;

}  // namespace XOS::MiniOS::Abi

#endif
