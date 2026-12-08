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
#define FD_CLOEXEC 1
#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define F_DUPFD_CLOEXEC 1030

/**
 * @brief Opens an existing object or creates a regular file.
 * @param path NUL-terminated pathname.
 * @param flags Access and creation flags.
 * @return Lowest available process descriptor, or -1 with errno set.
 */
MINIOS_POSIX_EXTERN int open(const char* path, int flags, ...) MINIOS_POSIX_NOEXCEPT;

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
