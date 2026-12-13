/**
 * @file node.h
 * @brief Compact inode table and payload limits for the MiniOS snapshot filesystem.
 */

#ifndef MINIOS_FS_NODE_H
#define MINIOS_FS_NODE_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/*
 * Root occupies entry zero. File and symlink payloads share a bounded arena.
 */
constexpr unsigned kInodeCount   = 64;
constexpr unsigned kNameBytes    = 32;
constexpr unsigned kStorageBytes = 256 * 1024;
constexpr unsigned kFileBlock    = 4096;
constexpr uint8_t  kRegular      = 1;
constexpr uint8_t  kDirectory    = 2;
constexpr uint8_t  kSymbolicLink = 3;
constexpr uint8_t  kSocketNode   = 4;
constexpr unsigned kLinkBytes    = 256;

using FileArena = uint8_t[kStorageBytes];

/**
 * @brief Version-two little-endian inode record, separate from the payload bytes.
 */
struct Inode {
    /**
     * @brief Number of meaningful data bytes.
     */
    uint32_t size_;

    /**
     * @brief Byte offset into the runtime or snapshot arena, zero for empty entries.
     */
    uint32_t data_offset_;

    /**
     * @brief Directory inode index.
     */
    uint16_t parent_;

    /**
     * @brief Permission bits.
     */
    uint16_t mode_;

    /**
     * @brief Zero, regular file, directory or symbolic link.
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
     * @brief Private mount root in memory. Private nodes are omitted on disk, where this is zero.
     */
    uint16_t reserved_;
};

static_assert(sizeof(Inode) == 48);

}  // namespace XOS::MiniOS::Detail

#endif
