/**
 * @file display-status.h
 * @brief Brightness of the display selected by the native backend.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_DISPLAY_STATUS_H
#define NXR_PLATFORM_BACKEND_STATUS_DISPLAY_STATUS_H

#include <optional>
#include <string>

namespace XOS::Platform {

/**
 * @brief Brightness of the display selected by the native backend.
 */
struct DisplayStatus {
    /**
     * @brief Brightness as a percentage from 0 to 100.
     */
    std::optional<int> brightness_percent_;
    /**
     * @brief Native display identity, if reported.
     */
    std::optional<std::string> display_;
    /**
     * @brief True when the native provider exposes brightness through the application environment.
     */
    bool application_scope_ = false;

    /**
     * @brief Compares snapshots for change detection.
     * @return True when all reported fields are equal.
     */
    bool operator==(const DisplayStatus&) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_DISPLAY_STATUS_H
