/**
 * @file compat-dirent.h
 * @brief Compatibility getdents64 record layout for AArch64.
 */

#ifndef MINIOS_ABI_COMPAT_DIRENT_H
#define MINIOS_ABI_COMPAT_DIRENT_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Abi {

/**
 * @brief Maximum local directory entry buffer, copied using its actual aligned byte count.
 */
struct CompatDirent {
    /**
     * @brief Node number.
     */
    uint64_t inode_;

    /**
     * @brief Cookie for the position after this entry.
     */
    int64_t next_;

    /**
     * @brief Aligned record length in bytes.
     */
    uint16_t size_;

    /**
     * @brief DT_DIR or DT_REG.
     */
    uint8_t type_;

    /**
     * @brief NUL-terminated name followed by zero padding.
     */
    char name_[32];
};

static_assert(offsetof(CompatDirent, name_) == 19);
static_assert(sizeof(CompatDirent) == 56);

}  // namespace XOS::MiniOS::Abi

#endif
