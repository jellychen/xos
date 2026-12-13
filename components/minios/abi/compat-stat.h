/**
 * @file compat-stat.h
 * @brief Fixed compatibility AArch64 UAPI layout for fstat and newfstatat.
 */

#ifndef MINIOS_ABI_COMPAT_STAT_H
#define MINIOS_ABI_COMPAT_STAT_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Abi {

/**
 * @brief AArch64 asm-generic stat record with explicit padding.
 */
struct CompatStat {
    /**
     * @brief Containing filesystem.
     */
    uint64_t device_;

    /**
     * @brief Node number in the filesystem.
     */
    uint64_t inode_;

    /**
     * @brief File kind and permissions.
     */
    uint32_t mode_;

    /**
     * @brief Visible link count.
     */
    uint32_t links_;

    /**
     * @brief Owner identity.
     */
    uint32_t uid_;

    /**
     * @brief Owner group.
     */
    uint32_t gid_;

    /**
     * @brief Device identity for special nodes.
     */
    uint64_t raw_;

    /**
     * @brief Reserved word keeping the file size at ABI byte offset 48.
     */
    uint64_t pad_;

    /**
     * @brief File length in bytes.
     */
    int64_t size_;

    /**
     * @brief Preferred I/O block size.
     */
    int32_t block_size_;

    /**
     * @brief Alignment padding before the 64-bit block count.
     */
    int32_t pad2_;

    /**
     * @brief Allocated 512-byte blocks.
     */
    int64_t blocks_;

    /**
     * @brief Access, modification and status change times as seconds and nanoseconds pairs.
     */
    int64_t timestamps_[6];

    /**
     * @brief Trailing reserved words preserving the 128-byte stat layout.
     */
    uint32_t unused_[2];
};

static_assert(sizeof(CompatStat) == 128);
static_assert(offsetof(CompatStat, size_) == 48);
static_assert(offsetof(CompatStat, timestamps_) == 72);

}  // namespace XOS::MiniOS::Abi

#endif
