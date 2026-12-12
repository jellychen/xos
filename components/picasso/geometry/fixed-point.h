/**
 * @file fixed-point.h
 * @brief Device point on the binary scan converter's 24.8 subpixel grid.
 */

#ifndef XOS_PICASSO_GEOMETRY_FIXED_POINT_H
#define XOS_PICASSO_GEOMETRY_FIXED_POINT_H

#include "point.h"

#include <cmath>

namespace XOS::Picasso::Detail {

/**
 * @brief Signed vertex in units of 1/256 pixel, within the validated path domain.
 */
struct FixedPoint {
    /**
     * @brief Horizontal position in subpixel units.
     */
    int x_;

    /**
     * @brief Vertical position in subpixel units.
     */
    int y_;

    /**
     * @brief Compares both quantized coordinates without converting back to doubles.
     * @param other Point on the same subpixel grid.
     * @return Whether both vertices occupy the same grid point.
     */
    [[nodiscard]] bool operator==(const FixedPoint& other) const noexcept = default;

    /**
     * @brief Rounds a device-space vertex before any binary curve subdivision.
     * @param point Validated device coordinates.
     * @return Nearest point on the scan converter lattice.
     */
    [[nodiscard]] static FixedPoint FromDevice(Point point) noexcept {
        return {
            static_cast<int>(std::nearbyint(point.x_ * 256.0)),
            static_cast<int>(std::nearbyint(point.y_ * 256.0))};
    }

    /**
     * @brief Bisects an edge, rounding half-subpixel ties toward the lower coordinate.
     * @param other Opposite endpoint in the supported device domain.
     * @return Midpoint on the same fixed grid.
     */
    [[nodiscard]] FixedPoint Midpoint(FixedPoint other) const noexcept {
        return {(x_ + other.x_) >> 1, (y_ + other.y_) >> 1};
    }
};

}

#endif
