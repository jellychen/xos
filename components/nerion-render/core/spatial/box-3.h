/**
 * @file box-3.h
 * @brief Axis-aligned three-dimensional bounds for spatial queries.
 */

#ifndef NXR_RENDER_CORE_SPATIAL_BOX_3_H
#define NXR_RENDER_CORE_SPATIAL_BOX_3_H

#include "../vec3.h"

#include <limits>
#include <span>

namespace XOS::Nerion {

/**
 * @brief Grow an axis-aligned box from points or initialize it from two corners.
 */
class Box3 final {
public:

    /**
     * @brief Start with an empty bound that can be extended to include points.
     */
    Box3() noexcept = default;

    /**
     * @brief Set a box using opposite corners.
     * @param minimum Minimum corner along all axes.
     * @param maximum Maximum corner along all axes.
     */
    Box3(Vec3 minimum, Vec3 maximum) noexcept : minimum_(minimum), maximum_(maximum) {
    }

    /**
     * @brief Bound a contiguous point collection.
     * @param points Input points in one coordinate space.
     */
    explicit Box3(std::span<const Vec3> points) noexcept;

    /**
     * @brief Extend the bound to include one point.
     * @param point Coordinate to add.
     */
    void ExpandByPoint(Vec3 point) noexcept;

    /**
     * @brief Extend the bound to include another box.
     * @param box Box in the same coordinate space.
     */
    void Union(const Box3& box) noexcept;

    /**
     * @brief Test whether every minimum component has a matching maximum.
     * @return True for an empty interval along any axis.
     */
    [[nodiscard]] bool IsEmpty() const noexcept;

    /**
     * @brief Test whether a point belongs to the inclusive bounds.
     * @param point Point in the same coordinate space.
     * @return True for an interior or boundary point.
     */
    [[nodiscard]] bool ContainsPoint(Vec3 point) const noexcept;

    /**
     * @brief Return the midpoint of the box, or the origin when empty.
     */
    [[nodiscard]] Vec3 Center() const noexcept;

    /**
     * @brief Return the box's full extents, or zero when empty.
     */
    [[nodiscard]] Vec3 Size() const noexcept;

    /**
     * @brief Return the minimum and maximum corners for spatial tests.
     */
    [[nodiscard]] Vec3 Minimum() const noexcept {
        return minimum_;
    }

    [[nodiscard]] Vec3 Maximum() const noexcept {
        return maximum_;
    }

private:

    /**
     * @brief Infinite default corners represent the empty box.
     */
    static constexpr float infinity_ = std::numeric_limits<float>::infinity();
    Vec3                   minimum_{infinity_, infinity_, infinity_};
    Vec3                   maximum_{-infinity_, -infinity_, -infinity_};
};

}  // namespace XOS::Nerion
#endif
