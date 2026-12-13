/**
 * @file legacy-node.h
 * @brief On-disk compatibility record for the original MiniOS data volume.
 */

#ifndef MINIOS_FS_LEGACY_NODE_H
#define MINIOS_FS_LEGACY_NODE_H

#include "fs/node.h"

namespace XOS::MiniOS::Detail {

/*
 * Version one allocates nine sectors per inode, including one 4 KiB data area.
 */
constexpr unsigned kLegacyInodeCount = 16;
constexpr unsigned kLegacyFileBytes  = 4096;

/**
 * @brief Fixed version-one little-endian inode with inline payload.
 */
struct alignas(512) LegacyInode {
    /**
     * @brief Logical data length in bytes.
     */
    uint32_t size_;

    /**
     * @brief Parent directory inode index.
     */
    uint16_t parent_;

    /**
     * @brief Recorded permission bits.
     */
    uint16_t mode_;

    /**
     * @brief Stored inode kind, or zero for a free slot.
     */
    uint8_t kind_;

    /**
     * @brief Whether the snapshot contains this inode.
     */
    uint8_t linked_;

    /**
     * @brief NUL-terminated basename.
     */
    char name_[kNameBytes];

    /**
     * @brief Regular file bytes or a NUL-terminated symlink target.
     */
    uint8_t content_[kLegacyFileBytes];

    /**
     * @brief Historical alignment padding included in the payload checksum.
     */
    uint8_t padding_[9 * 512 - 10 - kNameBytes - kLegacyFileBytes];
};

static_assert(sizeof(LegacyInode) == 9 * 512);

}  // namespace XOS::MiniOS::Detail

#endif
