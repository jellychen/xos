/**
 * @file directory-stream.h
 * @brief Private state of a native directory stream.
 */

#ifndef MINIOS_USER_DIRECTORY_STREAM_H
#define MINIOS_USER_DIRECTORY_STREAM_H

#include "user/include/dirent.h"

/**
 * @brief One owned POSIX directory stream and its last decoded entry.
 */
struct MiniOSDir {
    /**
     * @brief Open directory descriptor.
     */
    int fd_;

#if defined(MINIOS_FOREGROUND_USER)
    /**
     * @brief Atomic reservation held until the backing descriptor is closed.
     */
    unsigned reserved_;
#endif

    /**
     * @brief Borrowed by readdir until refreshed.
     */
    dirent entry_;
};

namespace XOS::MiniOS::User {

/**
 * @brief Reads directly into caller-owned storage without touching errno.
 * @param directory Live stream with a shared kernel cursor.
 * @param entry Writable output valid for one native directory record.
 * @return One record, zero at end or a negative error number.
 */
[[nodiscard]] int ReadDirectoryEntry(DIR* directory, dirent* entry) noexcept;

}  // namespace XOS::MiniOS::User

#endif
