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

/**
 * @brief Takes ownership of a readable directory descriptor on success only.
 * @param fd Open descriptor whose current position is retained.
 * @return Owned stream or null with errno set.
 */
DIR* fdopendir(int fd) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Borrows the descriptor until the stream closes.
 * @param directory Live directory stream.
 * @return Descriptor owned by the stream.
 */
int dirfd(DIR* directory) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Queries the next entry position.
 * @param directory Live directory stream.
 * @return Opaque position or -1 with errno set.
 */
long telldir(DIR* directory) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Restores a saved position on the same stream.
 * @param directory Live directory stream.
 * @param position Cookie returned by telldir before any subsequent rewind.
 */
void seekdir(DIR* directory, long position) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the stream to its initial position.
 * @param directory Live directory stream.
 */
void rewinddir(DIR* directory) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads a single entry into caller-owned storage.
 * @param directory Live stream whose cursor advances only after delivery.
 * @param entry Writable record large enough for any supported basename.
 * @param result Receives entry on success or null at end or on error.
 * @return Zero for an entry or end of stream, otherwise a positive error number.
 */
int readdir_r(DIR* directory, struct dirent* entry, struct dirent** result) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
