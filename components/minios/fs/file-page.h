/**
 * @file file-page.h
 * @brief Shared cache record for one inode extent and its physical aliases.
 */

#ifndef MINIOS_FS_FILE_PAGE_H
#define MINIOS_FS_FILE_PAGE_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief A live mapping pins both the inode number and the cache frame.
 */
struct FilePage {
    /**
     * @brief Inode identifying the cached file.
     */
    unsigned inode_;

    /**
     * @brief File byte offset of the cached page.
     */
    unsigned offset_;

    /**
     * @brief Physical frame backing the cached data.
     */
    uintptr_t frame_;

    /**
     * @brief Next entry in the file lookup chain.
     */
    FilePage* next_;

    /**
     * @brief Next entry in the reverse frame lookup.
     */
    FilePage* by_frame_;
};

}  // namespace XOS::MiniOS::Detail

#endif
