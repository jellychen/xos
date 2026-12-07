/**
 * @file pointer-position.h
 * @brief Holds the pointer location in the native virtual desktop coordinate space.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_POINTER_POSITION_H
#define NXR_PLATFORM_BACKEND_STATUS_POINTER_POSITION_H

namespace XOS::Platform {

/**
 * @brief Locates the pointer globally within the current desktop session.
 * @details Coordinates increase rightward and downward. On macOS and Windows the origin is at
 * the primary screen's upper-left corner, so coordinates may be negative on adjacent displays.
 * X11 reports coordinates relative to the root window. Units are points on macOS and pixels
 * on Windows and X11.
 */
struct PointerPosition {
    /**
     * @brief Horizontal desktop position, increasing to the right.
     */
    double x_;
    /**
     * @brief Vertical desktop position, increasing downward.
     */
    double y_;

    /**
     * @brief Compares two observations for actual movement.
     * @param other Position to compare.
     * @return True when both coordinates match.
     */
    bool operator==(const PointerPosition& other) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_POINTER_POSITION_H
