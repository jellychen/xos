/**
 * @file storage-volume-info.h
 * @brief Describes a volume and its mount paths as visible to the current process.
 */

#ifndef NXR_PLATFORM_BACKEND_SYSTEM_STORAGE_VOLUME_INFO_H
#define NXR_PLATFORM_BACKEND_SYSTEM_STORAGE_VOLUME_INFO_H

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace XOS::Platform {

/**
 * @brief Holds storage mount metadata without probing filesystem capacity.
 */
struct StorageVolumeInfo {
    /**
     * @brief Opaque volume or mount identifier. The system may reuse it.
     */
    std::string id_;
    /**
     * @brief Native source name, such as a device path or volume GUID.
     */
    std::string source_;
    /**
     * @brief Filesystem type, empty when the provider does not report it.
     */
    std::string filesystem_;
    /**
     * @brief Reported mount points, which may be empty for unmounted or inaccessible volumes.
     */
    std::vector<std::filesystem::path> mount_points_;
    /**
     * @brief User-visible volume label, when the platform supplies it.
     */
    std::optional<std::string> label_;
    /**
     * @brief True when the filesystem is mounted read-only, if known.
     */
    std::optional<bool> read_only_;
    /**
     * @brief True for locally mounted storage, when the provider can determine this.
     */
    std::optional<bool> local_;
    /**
     * @brief True for removable media when the platform identifies its drive type.
     */
    std::optional<bool> removable_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_SYSTEM_STORAGE_VOLUME_INFO_H
