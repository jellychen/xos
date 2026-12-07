/**
 * @file node.h
 * @brief Fixed-size on-disk inode format for the MiniOS snapshot filesystem.
 */

#ifndef MINIOS_FS_NODE_H
#define MINIOS_FS_NODE_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

// Root occupies entry zero. One regular file uses at most one 4 KiB data block.
constexpr unsigned kInodeCount = 16;
constexpr unsigned kNameBytes  = 32;
constexpr unsigned kFileBytes  = 4096;
constexpr uint8_t  kRegular    = 1;
constexpr uint8_t  kDirectory  = 2;

/**
 * @brief Version-one little-endian inode record stored as nine 512-byte sectors.
 */
struct alignas(512) Inode {
    /**
     * @brief Number of meaningful data bytes.
     */
    uint32_t size_;
    /**
     * @brief Directory inode index.
     */
    uint16_t parent_;
    /**
     * @brief Permission bits.
     */
    uint16_t mode_;
    /**
     * @brief Zero, regular file, or directory.
     */
    uint8_t kind_;
    /**
     * @brief Whether a visible directory entry refers to this inode.
     */
    uint8_t linked_;
    /**
     * @brief NUL-terminated basename.
     */
    char name_[kNameBytes];
    /**
     * @brief File data with unused bytes cleared.
     */
    uint8_t content_[kFileBytes];
};

static_assert(sizeof(Inode) == 9 * 512);

}  // namespace XOS::MiniOS::Detail

#endif
