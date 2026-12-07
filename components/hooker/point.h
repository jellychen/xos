/**
 * @file point.h
 * @brief Defines a pointer position in the backend's desktop coordinate space.
 */

#ifndef NXR_HOOKER_POINT_H
#define NXR_HOOKER_POINT_H

namespace XOS::Hooker {

/**
 * @brief A desktop position in native units, with axes pointing right and down.
 */
struct Point {
    /**
     * @brief Horizontal position. May be negative on secondary displays.
     */
    double x_ = 0;
    /**
     * @brief Vertical position. May be negative on secondary displays.
     */
    double y_ = 0;
};

}  // namespace XOS::Hooker

#endif  // NXR_HOOKER_POINT_H
