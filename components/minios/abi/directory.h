/**
 * @file directory.h
 * @brief Directory entries transferred across the user/kernel boundary.
 */

#ifndef MINIOS_ABI_DIRECTORY_H
#define MINIOS_ABI_DIRECTORY_H

#include <stdint.h>

namespace XOS::MiniOS::Abi {

/**
 * @brief Fixed-width directory entry produced by a directory read.
 */
struct DirectoryInfo {
    /**
     * @brief Stable inode number while the entry is live.
     */
    uint64_t inode_;

    /**
     * @brief DT_DIR or DT_REG.
     */
    uint8_t type_;

    /**
     * @brief NUL-terminated basename.
     */
    char name_[32];
};

}  // namespace XOS::MiniOS::Abi

#endif
