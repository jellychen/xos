/**
 * @file storage-info.h
 * @brief Reports capacity of the volume containing a path.
 */

#ifndef NXR_PLATFORM_BACKEND_SYSTEM_STORAGE_INFO_H
#define NXR_PLATFORM_BACKEND_SYSTEM_STORAGE_INFO_H

#include <cstdint>
#include <optional>

namespace XOS::Platform {

/**
 * @brief Reports capacity of the volume containing a path.
 */
struct StorageInfo {
    /**
     * @brief Total volume capacity in bytes.
     */
    std::uint64_t total_bytes_ = 0;
    /**
     * @brief Bytes available to the calling user.
     */
    std::uint64_t available_bytes_ = 0;
    /**
     * @brief Total unused bytes reported by the filesystem, including reserved space.
     */
    std::optional<std::uint64_t> free_bytes_;
    /**
     * @brief Capacity minus free bytes when the provider reports comparable figures.
     */
    std::optional<std::uint64_t> used_bytes_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_SYSTEM_STORAGE_INFO_H
