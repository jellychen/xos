/**
 * @file unistd.h
 * @brief Standard descriptor I/O and process operations.
 */

#ifndef MINIOS_USER_UNISTD_H
#define MINIOS_USER_UNISTD_H

#include "user/include/features.h"

#include "user/include/sys/types.h"

#define _SC_OPEN_MAX 4
#define _SC_MQ_OPEN_MAX 27
#define _SC_MQ_PRIO_MAX 28
#define _SC_PAGESIZE 30
#define _SC_PAGE_SIZE _SC_PAGESIZE
#define _SC_SEM_VALUE_MAX 33
#define _SC_IOV_MAX 60
#define _SC_TTY_NAME_MAX 72
#define _SC_THREAD_DESTRUCTOR_ITERATIONS 73
#define _SC_THREAD_KEYS_MAX 74
#define _SC_NPROCESSORS_CONF 83
#define _SC_NPROCESSORS_ONLN 84
#define _SC_HOST_NAME_MAX 180

#define _POSIX_VDISABLE 0
#define CLOSE_RANGE_CLOEXEC 4
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

MINIOS_POSIX_BEGIN

/**
 * @brief Reads the node name, truncating without a terminator when the buffer is too short.
 * @param name Writable destination, unused when namelen is zero.
 * @param namelen Number of writable bytes in name.
 * @return Zero on success, including truncation, or -1 with errno set.
 */
int gethostname(char* name, size_t namelen) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Adds a signed adjustment to the current process's nice value.
 * @param increment Requested change, saturated at the scheduler bounds.
 * @return The new nice value, or minus one with errno set on failure.
 */
int nice(int increment) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Initial environment installed by the native entry shim.
 */
extern char** environ;

/**
 * @brief Replace the caller using a vector or a null-terminated argument list.
 */
int execv(const char* path, char* const argv[]) MINIOS_POSIX_NOEXCEPT;
int execvp(const char* file, char* const argv[]) MINIOS_POSIX_NOEXCEPT;
int execl(const char* path, const char* first, ...) MINIOS_POSIX_NOEXCEPT;
int execlp(const char* file, const char* first, ...) MINIOS_POSIX_NOEXCEPT;
int execle(const char* path, const char* first, ...) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Queries supported runtime limits and CPU topology.
 * @return Current value, or -1 with EINVAL for an unknown name.
 */
long sysconf(int name) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Closes or marks all open descriptors in the inclusive range.
 */
int close_range(unsigned first, unsigned last, int flags) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Writes bytes from a user buffer to a descriptor.
 * @param fd Open output descriptor.
 * @param buffer Borrowed readable bytes.
 * @param count Number of requested bytes.
 * @return Bytes written, or -1 with errno set.
 */
ssize_t write(int fd, const void* buffer, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads from a regular file descriptor.
 * @param fd Open descriptor.
 * @param buffer Writable byte destination.
 * @param count Requested length.
 * @return Byte count, zero at EOF, or -1 with errno set.
 */
ssize_t read(int fd, void* buffer, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads at a file position without changing the shared offset.
 * @param fd Open regular file.
 * @param buffer Writable destination.
 * @param count Number of bytes requested.
 * @param offset Nonnegative file offset in bytes.
 * @return Bytes read, zero at EOF, or -1 with errno set.
 */
ssize_t pread(int fd, void* buffer, size_t count, off_t offset) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Writes at a file position without changing the shared offset.
 * @param fd Open regular file with write access.
 * @param buffer Readable source.
 * @param count Number of bytes requested.
 * @param offset Nonnegative file offset in bytes.
 * @return Bytes written or -1 with errno set.
 */
ssize_t pwrite(int fd, const void* buffer, size_t count, off_t offset) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Sets a named regular file's length.
 * @param path NUL-terminated pathname.
 * @param length Nonnegative size in bytes.
 * @return Zero or -1 with errno set.
 */
int truncate(const char* path, off_t length) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Sets an open regular file's length without changing its shared offset.
 * @param fd Open file with write access.
 * @param length Nonnegative size in bytes.
 * @return Zero or -1 with errno set.
 */
int ftruncate(int fd, off_t length) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Commits writes and necessary metadata for the descriptor.
 * @param fd Open filesystem descriptor.
 * @return Zero or -1 with errno set.
 */
int fdatasync(int fd) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Fills a small buffer with bytes from the system entropy source.
 * @param buffer Writable output buffer.
 * @param length Requested number of bytes, at most 256.
 * @return Zero on success or -1 with errno set.
 */
int getentropy(void* buffer, size_t length) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Changes the current byte position of a regular file description.
 * @param fd Open descriptor.
 * @param offset Signed offset in bytes.
 * @param whence SEEK_SET, SEEK_CUR, or SEEK_END.
 * @return New position or -1 with errno set.
 */
off_t lseek(int fd, off_t offset, int whence) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Commits dirty data for the descriptor's filesystem.
 * @param fd Open filesystem descriptor.
 * @return Zero or -1 with errno set.
 */
int fsync(int fd) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Removes a regular-file name without disturbing existing open descriptions.
 * @param path NUL-terminated name.
 * @return Zero or -1 with errno set.
 */
int unlink(const char* path) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Removes an empty directory.
 * @param path NUL-terminated name.
 * @return Zero or -1 with errno set.
 */
int rmdir(const char* path) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Creates an anonymous pipe.
 * @param fds Writable array receiving the read end and then the write end.
 * @return Zero or -1 with errno set.
 */
int pipe(int fds[2]) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Creates a pipe with optional nonblocking and inheritance flags.
 * @param fds Writable array receiving the read end and then the write end.
 * @param flags Combination of O_NONBLOCK, O_CLOEXEC and O_CLOFORK.
 * @return Zero or -1 with errno set.
 */
int pipe2(int fds[2], int flags) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Aliases the descriptor at the lowest available number.
 * @param fd Open file descriptor.
 * @return New descriptor or -1 with errno set.
 */
int dup(int fd) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Aliases a descriptor at a specified number.
 * @param fd Open file descriptor.
 * @param target Destination descriptor number.
 * @return Target descriptor or -1 with errno set.
 */
int dup2(int fd, int target) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Replaces the process image with a filesystem executable.
 * @param path Executable path.
 * @param argv Null-terminated argument vector.
 * @param envp Null-terminated environment vector.
 * @return -1 with errno set on error. A successful call enters the new program.
 */
int execve(const char* path, char* const argv[], char* const envp[]) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Creates a process with copied memory and shared open descriptions.
 * @return The child PID in the parent, zero in the child or -1 on failure.
 */
pid_t fork(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Create a child without running pthread_atfork callbacks.
 */
pid_t _Fork(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Forks PID 1 in a private PID namespace and an ephemeral writable root.
 */
pid_t minios_container_fork(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Suspend to idle for 1 to 60000 ms and resume all bound transports.
 */
int minios_suspend(unsigned milliseconds) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits until a caught signal returns.
 * @return -1 with errno set to EINTR after a handler.
 */
int pause(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the calling process's parent ID.
 */
pid_t getppid(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the calling process's group ID.
 */
pid_t getpgrp(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns pid's group ID, using the caller when pid is zero.
 */
pid_t getpgid(pid_t pid) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Assigns pid to group, using POSIX zero defaults for either argument.
 */
int setpgid(pid_t pid, pid_t group) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns pid's session ID, using the caller when pid is zero.
 */
pid_t getsid(pid_t pid) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Makes the caller the leader of a new session and process group.
 */
pid_t setsid(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the caller's process ID.
 * @return Positive process ID.
 */
pid_t getpid() MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Closes a descriptor belonging to the calling process.
 * @param fd Open descriptor.
 * @return Zero or -1 with errno set.
 */
int close(int fd) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Terminates the process and all its threads.
 * @param status Exit value returned in the wait status.
 */
MINIOS_POSIX_NORETURN void _exit(int status) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Changes the process working directory to a pathname.
 * @param path NUL-terminated directory path.
 * @return Zero or -1 with errno set.
 */
int chdir(const char* path) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Changes the working directory to the inode held by an open descriptor.
 * @param fd Open directory descriptor.
 * @return Zero or -1 with errno set.
 */
int fchdir(int fd) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Writes the current physical absolute pathname.
 * @param buffer Caller-owned writable buffer.
 * @param size Buffer capacity including the NUL terminator.
 * @return Buffer on success, or null with errno set.
 */
char* getcwd(char* buffer, size_t size) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Creates a symbolic link whose target is resolved when subsequently accessed.
 * @param target Literal pathname stored in the link.
 * @param path NUL-terminated name of the new link.
 * @return Zero or -1 with errno set.
 */
int symlink(const char* target, const char* path) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Creates a symbolic link relative to an open directory.
 * @param target Literal pathname stored in the link.
 * @param dirfd Directory descriptor or AT_FDCWD for the new link name.
 * @param path NUL-terminated name of the new link.
 * @return Zero or -1 with errno set.
 */
int symlinkat(const char* target, int dirfd, const char* path) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads a link target without adding a terminating NUL.
 * @param path NUL-terminated symbolic link pathname.
 * @param output Writable destination bytes.
 * @param capacity Maximum number of bytes to copy.
 * @return Byte count or -1 with errno set.
 */
ssize_t readlink(const char* path, char* output, size_t capacity) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads a link target relative to an open directory.
 * @param dirfd Directory descriptor or AT_FDCWD.
 * @param path NUL-terminated symbolic link pathname.
 * @param output Writable destination bytes.
 * @param capacity Maximum number of bytes to copy.
 * @return Byte count or -1 with errno set.
 */
ssize_t readlinkat(int dirfd, const char* path, char* output, size_t capacity)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Unlinks a file or removes a directory relative to a directory descriptor.
 * @param dirfd Directory descriptor or AT_FDCWD.
 * @param path Pathname to remove.
 * @param flags Zero to unlink or AT_REMOVEDIR to remove an empty directory.
 * @return Zero or -1 with errno set.
 */
int unlinkat(int dirfd, const char* path, int flags) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Resolves a terminal descriptor into a caller-owned pathname.
 * @param fd Open terminal.
 * @param buffer Destination for a terminated path.
 * @param size Available bytes including the terminator.
 * @return Zero or an error number without changing errno.
 */
int ttyname_r(int fd, char* buffer, size_t size) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the terminal device name in reusable storage.
 * @param fd Open terminal.
 * @return Terminal pathname or null with errno.
 */
char* ttyname(int fd) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests whether a descriptor represents a terminal.
 * @param fd Candidate descriptor.
 * @return One for a terminal, zero with errno otherwise.
 */
int isatty(int fd) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the process group in the foreground of the controlling terminal.
 * @param fd Open terminal descriptor.
 * @return Process group ID or -1 with errno.
 */
pid_t tcgetpgrp(int fd) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Assigns a same-session process group to the controlling terminal's foreground.
 * @param fd Open terminal descriptor.
 * @param group Live process group ID in the controlling session.
 * @return Zero or -1 with errno.
 */
int tcsetpgrp(int fd, pid_t group) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
