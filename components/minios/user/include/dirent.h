/**
 * @file dirent.h
 * @brief POSIX directory stream entry points.
 */

#ifndef MINIOS_USER_DIRENT_H
#define MINIOS_USER_DIRENT_H

#include "user/include/features.h"

#include "user/include/sys/types.h"

#define DT_DIR 4
#define DT_REG 8
#define DT_LNK 10
#define DT_SOCK 12

typedef struct MiniOSDir DIR;

/**
 * @brief Filesystem entry returned by readdir.
 */
struct dirent {
    /**
     * @brief Inode of the entry.
     */
    ino_t d_ino;
    /**
     * @brief Directory or regular-file type.
     */
    unsigned char d_type;
    /**
     * @brief NUL-terminated basename.
     */
    char d_name[32];
};

MINIOS_POSIX_BEGIN

/**
 * @brief Opens a directory for iteration.
 * @param path NUL-terminated pathname.
 * @return New owned directory stream, or null with errno set.
 */
DIR* opendir(const char* path) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the next directory entry.
 * @param directory Live directory stream.
 * @return Borrowed entry until the next call on the stream, or null at EOF or error.
 */
struct dirent* readdir(DIR* directory) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Closes a directory stream and releases its storage.
 * @param directory Live stream owned by the caller.
 * @return Zero or -1 with errno set.
 */
int closedir(DIR* directory) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
