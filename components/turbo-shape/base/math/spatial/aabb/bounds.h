/**
 * @file bounds.h
 * @brief Conservative bounds used by triangle queries and face intersection searches.
 */

#ifndef TS_BASE_MATH_SPATIAL_AABB_BOUNDS_H
#define TS_BASE_MATH_SPATIAL_AABB_BOUNDS_H

#include <limits>

#include <glm/glm.hpp>

namespace XOS::TS::Detail {

/**
 * @brief Empty until expanded by the first point. All intervals include both endpoints.
 */
struct Bounds {
    /**
     * @brief Component-wise minima over all included points.
     */
    glm::dvec3 low_{std::numeric_limits<double>::infinity()};

    /**
     * @brief Component-wise maxima over all included points.
     */
    glm::dvec3 high_{-std::numeric_limits<double>::infinity()};

    /**
     * @brief Extends the bounds to include the supplied sample.
     * @param point Point in model coordinates.
     */
    void Extend(const glm::dvec3& point) noexcept {
        low_  = glm::min(low_, point);
        high_ = glm::max(high_, point);
    }

    /**
     * @brief Extends the bounds to include the supplied sample.
     * @param box Axis-aligned bounds.
     */
    void Extend(const Bounds& box) noexcept {
        low_  = glm::min(low_, box.low_);
        high_ = glm::max(high_, box.high_);
    }

    /**
     * @brief Tests overlaps for the supplied bounds data.
     * @param other Instance to copy or compare.
     * @param padding Padding.
     * @return True if the requested operation succeeds.
     */
    [[nodiscard]] bool Overlaps(const Bounds& other, double padding = 0) const noexcept {
        return glm::all(glm::lessThanEqual(low_, other.high_ + padding)) &&
               glm::all(glm::lessThanEqual(other.low_, high_ + padding));
    }

    /**
     * @brief Retrieves the half area of the bounds.
     * @return Half area.
     */
    [[nodiscard]] double HalfArea() const noexcept {
        auto d = high_ - low_;
        return d.x * d.y + d.y * d.z + d.z * d.x;
    }

    /**
     * @brief Computes the squared distance without taking a square root.
     * @param point Point in model coordinates.
     * @return Distance squared.
     */
    [[nodiscard]] double DistanceSquared(const glm::dvec3& point) const noexcept {
        auto d = glm::max(glm::max(low_ - point, point - high_), glm::dvec3(0));
        return glm::dot(d, d);
    }

    /**
     * @brief Intersects the three axis intervals with a forward ray.
     * @param origin Ray start in object space.
     * @param direction Unscaled ray vector. A zero component stays inside its slab.
     * @return First nonnegative parameter, or infinity on a kMiss.
     */
    [[nodiscard]] double Entry(const glm::dvec3& origin, const glm::dvec3& direction)
        const noexcept {
        /*
         * Sentinel for a ray with no intersection.
         */
        constexpr double kMiss = std::numeric_limits<double>::infinity();
        double           near = 0, far = kMiss;
        for (int k = 0; k != 3; ++k) {
            if (direction[k] == 0) {
                if (origin[k] < low_[k] || origin[k] > high_[k]) {
                    return kMiss;
                }
                continue;
            }
            auto s = (low_[k] - origin[k]) / direction[k];
            auto t = (high_[k] - origin[k]) / direction[k];
            near   = std::max(near, std::min(s, t));
            far    = std::min(far, std::max(s, t));
            if (near > far) {
                return kMiss;
            }
        }

        return near;
    }
};
}

#endif
