/**
 * @file disk-usage.h
 * @brief Describes capacity, used space and user-available space for a filesystem.
 */

#ifndef COMMON_FILES_SHUTIL_DISK_USAGE_H
#define COMMON_FILES_SHUTIL_DISK_USAGE_H

#include <cstdint>

namespace XOS::Common::Shutil {

/**
 * @brief Disk space counters measured in bytes.
 */
struct DiskUsageInfo {
    /**
     * @brief Total filesystem bytes.
     */
    std::uintmax_t total_ = 0;

    /**
     * @brief Occupied bytes, computed before subtracting reserved free space.
     */
    std::uintmax_t used_ = 0;

    /**
     * @brief Free bytes available to the caller.
     */
    std::uintmax_t free_ = 0;
};

}  // namespace XOS::Common::Shutil

#endif  // COMMON_FILES_SHUTIL_DISK_USAGE_H
