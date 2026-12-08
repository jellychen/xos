/**
 * @file input-method-status.h
 * @brief Identifies the selected keyboard input source or input method.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_INPUT_METHOD_STATUS_H
#define NXR_PLATFORM_BACKEND_STATUS_INPUT_METHOD_STATUS_H

#include <string>

namespace XOS::Platform {

/**
 * @brief Describes the input method exposed by the current user or desktop session.
 */
struct InputMethodStatus {
    /**
     * @brief Nonempty native identifier. Treat it as opaque and compare within one platform.
     */
    std::string id_;

    /**
     * @brief Native mode identifier when the platform distinguishes modes of the same source.
     */
    std::string mode_id_;

    /**
     * @brief Localized display name when the provider supplies one.
     */
    std::string name_;

    /**
     * @brief Compares every field of two snapshots.
     * @param other Snapshot to compare.
     * @return True when all fields match.
     */
    bool operator==(const InputMethodStatus& other) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_INPUT_METHOD_STATUS_H
