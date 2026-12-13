/**
 * @file media-entry.h
 * @brief Common metadata for on-disk files.
 */

#ifndef MINIOS_FS_MEDIA_ENTRY_H
#define MINIOS_FS_MEDIA_ENTRY_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief A resolved object on the current disk.
 */
struct MediaEntry {
    /**
     * @brief First cluster or inode number.
     */
    uint32_t id_;

    /**
     * @brief Logical file length, limited to the supported 32-bit range.
     */
    uint32_t size_;

    /**
     * @brief True for searchable directories.
     */
    bool directory_;

    /**
     * @brief Media attributes allow overwriting allocated bytes.
     */
    bool writable_;

    /**
     * @brief Contiguous exFAT allocations bypass the cluster chain.
     */
    bool contiguous_ = false;
};

}  // namespace XOS::MiniOS::Detail

#endif
