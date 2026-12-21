/**
 * @file box-3.cc
 * @brief Operations on inclusive three-dimensional bounds.
 */

#include "box-3.h"

#include <algorithm>
#include <numeric>

namespace XOS::Nerion {

/**
 * @brief Accumulate bounds in point order without a temporary allocation.
 * @param points Coordinates to include.
 */
Box3::Box3(std::span<const Vec3> points) noexcept {
    for (const auto point : points) {
        ExpandByPoint(point);
    }
}

/**
 * @brief Include one new point in the box.
 * @param point Coordinate to add to the existing intervals.
 */
void Box3::ExpandByPoint(Vec3 point) noexcept {
    minimum_.Set(
        std::min(minimum_.x_, point.x_),
        std::min(minimum_.y_, point.y_),
        std::min(minimum_.z_, point.z_));
    maximum_.Set(
        std::max(maximum_.x_, point.x_),
        std::max(maximum_.y_, point.y_),
        std::max(maximum_.z_, point.z_));
}

/**
 * @brief Collect the extents of two boxes in one bound.
 * @param box Other box in the same coordinate space.
 */
void Box3::Union(const Box3& box) noexcept {
    if (!box.IsEmpty()) {
        ExpandByPoint(box.minimum_);
        ExpandByPoint(box.maximum_);
    }
}

/**
 * @brief Check all intervals for valid ordering.
 * @return True if the box cannot contain a point.
 */
bool Box3::IsEmpty() const noexcept {
    return !(
        minimum_.x_ <= maximum_.x_ && minimum_.y_ <= maximum_.y_ && minimum_.z_ <= maximum_.z_);
}

/**
 * @brief Check an inclusive Cartesian coordinate.
 * @param point Coordinate in the same space as the box.
 * @return True if each component is in its axis interval.
 */
bool Box3::ContainsPoint(Vec3 point) const noexcept {
    return point.x_ >= minimum_.x_ && point.x_ <= maximum_.x_ && point.y_ >= minimum_.y_ &&
           point.y_ <= maximum_.y_ && point.z_ >= minimum_.z_ && point.z_ <= maximum_.z_;
}

/**
 * @brief Return the midpoint without overflowing when both corners have large values.
 * @return Origin for an empty box or midpoint for valid bounds.
 */
Vec3 Box3::Center() const noexcept {
    if (IsEmpty()) {
        return {};
    }
    return {
        std::midpoint(minimum_.x_, maximum_.x_),
        std::midpoint(minimum_.y_, maximum_.y_),
        std::midpoint(minimum_.z_, maximum_.z_)};
}

/**
 * @brief Compute extents of the existing valid intervals.
 * @return Full dimensions along X, Y and Z.
 */
Vec3 Box3::Size() const noexcept {
    if (IsEmpty()) {
        return {};
    }
    return {maximum_.x_ - minimum_.x_, maximum_.y_ - minimum_.y_, maximum_.z_ - minimum_.z_};
}

}  // namespace XOS::Nerion
