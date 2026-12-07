/**
 * @file camera-status.h
 * @brief Describes video capture devices exposed to the application.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_CAMERA_STATUS_H
#define NXR_PLATFORM_BACKEND_STATUS_CAMERA_STATUS_H

#include <string>
#include <vector>

namespace XOS::Platform {

/**
 * @brief Snapshot of the cameras the current provider can enumerate.
 */
struct CameraStatus {
    /**
     * @brief Opaque identifiers for distinct visible cameras or video capture endpoints.
     */
    std::vector<std::string> device_ids_;

    /**
     * @brief Compares successive camera inventories.
     * @return True when the enumerated endpoints match.
     */
    bool operator==(const CameraStatus&) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_CAMERA_STATUS_H
