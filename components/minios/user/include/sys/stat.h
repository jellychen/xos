/**
 * @file stat.h
 * @brief POSIX filesystem metadata and directory creation.
 */

#ifndef MINIOS_USER_SYS_STAT_H
#define MINIOS_USER_SYS_STAT_H

#include "user/include/features.h"

#include "user/include/sys/types.h"
#include "user/include/time.h"

#define S_IFSOCK 0140000
#define S_ISSOCK(mode) (((mode) & S_IFMT) == S_IFSOCK)
#define S_IFMT 0170000
#define S_IFDIR 0040000
#define S_IFIFO 0010000
#define S_ISFIFO(mode) (((mode) & S_IFMT) == S_IFIFO)
#define S_IFCHR 0020000
#define S_IFREG 0100000
#define S_IFLNK 0120000
#define S_ISCHR(mode) (((mode) & S_IFMT) == S_IFCHR)
#define S_ISDIR(mode) (((mode) & S_IFMT) == S_IFDIR)
#define S_ISREG(mode) (((mode) & S_IFMT) == S_IFREG)
#define S_ISLNK(mode) (((mode) & S_IFMT) == S_IFLNK)

/**
 * @brief File attributes copied from the kernel's filesystem object.
 */
struct stat {
    /**
     * @brief Filesystem-local inode.
     */
    ino_t st_ino;

    /**
     * @brief Content size in bytes.
     */
    off_t st_size;

    /**
     * @brief Type and permission bits.
     */
    mode_t st_mode;

    /**
     * @brief Visible directory link count.
     */
    nlink_t st_nlink;

    /**
     * @brief Filesystem device.
     */
    dev_t st_dev;

    /**
     * @brief Device ID for special nodes.
     */
    dev_t st_rdev;

    /**
     * @brief Owning user.
     */
    uid_t st_uid;

    /**
     * @brief Owning group.
     */
    gid_t st_gid;

    /**
     * @brief Preferred I/O block size.
     */
    blksize_t st_blksize;

    /**
     * @brief Allocated 512-byte blocks.
     */
    blkcnt_t st_blocks;

    /**
     * @brief Last-access timestamp.
     */
    struct timespec st_atim;

    /**
     * @brief Last data modification timestamp.
     */
    struct timespec st_mtim;

    /**
     * @brief Last metadata modification timestamp.
     */
    struct timespec st_ctim;
};

#define st_atime st_atim.tv_sec
#define st_mtime st_mtim.tv_sec
#define st_ctime st_ctim.tv_sec

MINIOS_POSIX_BEGIN

/**
 * @brief Creates a directory.
 * @param path NUL-terminated pathname.
 * @param mode Permission bits.
 * @return Zero or -1 with errno set.
 */
int mkdir(const char* path, mode_t mode) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Retrieves metadata by path.
 * @param path NUL-terminated pathname.
 * @param output Writable stat record.
 * @return Zero or -1 with errno set.
 */
int stat(const char* path, struct stat* output) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Retrieves pathname metadata without following its final symbolic link.
 * @param path NUL-terminated pathname.
 * @param output Writable stat record.
 * @return Zero or -1 with errno set.
 */
int lstat(const char* path, struct stat* output) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Retrieves metadata from an open file description.
 * @param fd Open file descriptor.
 * @param output Writable stat record.
 * @return Zero or -1 with errno set.
 */
int fstat(int fd, struct stat* output) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Creates a directory relative to an open directory.
 * @param dirfd Directory descriptor or AT_FDCWD.
 * @param path Pathname for the new directory.
 * @param mode Requested permission bits.
 * @return Zero or -1 with errno set.
 */
int mkdirat(int dirfd, const char* path, mode_t mode) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads metadata for a directory-relative path.
 * @param dirfd Directory descriptor or AT_FDCWD.
 * @param path Pathname to inspect.
 * @param output Writable POSIX stat record.
 * @param flags Zero or AT_SYMLINK_NOFOLLOW.
 * @return Zero or -1 with errno set.
 */
int fstatat(int dirfd, const char* path, struct stat* output, int flags) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
