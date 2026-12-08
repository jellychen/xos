/**
 * @file linux-dirent.h
 * @brief Linux getdents64 record layout for AArch64.
 */

#ifndef MINIOS_ABI_LINUX_DIRENT_H
#define MINIOS_ABI_LINUX_DIRENT_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Abi {

/**
 * @brief Maximum local directory entry buffer, copied using its actual aligned byte count.
 */
struct LinuxDirent {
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

static_assert(offsetof(LinuxDirent, name_) == 19);
static_assert(sizeof(LinuxDirent) == 56);

}  // namespace XOS::MiniOS::Abi

#endif
