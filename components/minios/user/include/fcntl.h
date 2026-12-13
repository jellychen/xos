/**
 * @file fcntl.h
 * @brief POSIX path opening and creation flags.
 */

#ifndef MINIOS_USER_FCNTL_H
#define MINIOS_USER_FCNTL_H

#include "user/include/features.h"

#include "user/include/sys/types.h"

#define AT_FDCWD (-100)
#define AT_SYMLINK_NOFOLLOW 0x100
#define AT_REMOVEDIR 0x200

#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_ACCMODE 3
#define O_CREAT 0x40
#define O_EXCL 0x80
#define O_NOCTTY 0x100
#define O_TRUNC 0x200
#define O_APPEND 0x400
#define O_DIRECTORY 0x10000
#define O_NOFOLLOW 0x20000
#define O_NONBLOCK 0x800
#define O_CLOEXEC 0x80000
#define O_CLOFORK 0x1000000
#define FD_CLOEXEC 1
#define FD_CLOFORK 2
#define F_DUPFD_CLOFORK 1039
#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define F_GETLK 5
#define F_SETLK 6
#define F_RDLCK 0
#define F_WRLCK 1
#define F_UNLCK 2

/**
 * @brief Byte range used to query or change process-owned advisory locks.
 */
struct flock {
    /**
     * @brief Shared read, exclusive write or unlock request.
     */
    short l_type;

    /**
     * @brief Origin for the byte displacement, currently SEEK_SET.
     */
    short l_whence;

    /**
     * @brief First byte relative to the selected origin.
     */
    off_t l_start;

    /**
     * @brief Byte length, zero extends through all future growth.
     */
    off_t l_len;

    /**
     * @brief Conflicting process identifier returned by F_GETLK.
     */
    pid_t l_pid;
};

#define F_DUPFD_CLOEXEC 1030
#define F_SETPIPE_SZ 1031
#define F_GETPIPE_SZ 1032

#define SPLICE_F_MOVE 1
#define SPLICE_F_NONBLOCK 2
#define SPLICE_F_MORE 4
#define SPLICE_F_GIFT 8

/**
 * @brief Moves up to length bytes between pipes. Both offsets must be null.
 */
MINIOS_POSIX_EXTERN ssize_t
splice(int input, off_t* in_offset, int output, off_t* out_offset, size_t length, unsigned flags)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Duplicates queued bytes into another pipe without consuming the input.
 */
MINIOS_POSIX_EXTERN ssize_t tee(int input, int output, size_t length, unsigned flags)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Opens an existing object or creates a regular file.
 * @param path NUL-terminated pathname.
 * @param flags Access and creation flags.
 * @return Lowest available process descriptor, or -1 with errno set.
 */
MINIOS_POSIX_EXTERN int open(const char* path, int flags, ...) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Opens a write-only file, creating it or truncating existing contents.
 * @param path NUL-terminated pathname.
 * @param mode Creation permissions where supported.
 * @return New descriptor or -1 with errno set.
 */
MINIOS_POSIX_EXTERN int creat(const char* path, mode_t mode) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Opens a path relative to a directory descriptor.
 * @param dirfd Directory descriptor or AT_FDCWD for relative paths.
 * @param path NUL-terminated pathname.
 * @param flags Open flags. O_CREAT accepts an additional mode_t argument.
 * @return New descriptor or -1 with errno set.
 */
MINIOS_POSIX_EXTERN int openat(int dirfd, const char* path, int flags, ...) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Applies a supported descriptor flag or duplication command.
 * @param fd File descriptor.
 * @param command Descriptor flags, file status flags or descriptor duplication operation.
 * @return Command result, or -1 with errno set.
 */
MINIOS_POSIX_EXTERN int fcntl(int fd, int command, ...) MINIOS_POSIX_NOEXCEPT;

#endif
