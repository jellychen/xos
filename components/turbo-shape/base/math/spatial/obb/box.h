/**
 * @file box.h
 * @brief Box for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_OBB_BOX_H
#define TS_BASE_MATH_SPATIAL_OBB_BOX_H

#include "base/require.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "base/math/spatial/aabb/box.h"

namespace XOS::TS::Math3D::OBB {

/**
 * @brief Box for geometry.
 */
class Box final {
    /**
     * @brief Maximum value.
     */
    static constexpr float max_value_ = std::numeric_limits<float>::max();

    /**
     * @brief Minimum value.
     */
    static constexpr float min_value_ = std::numeric_limits<float>::lowest();

public:

    /**
     * @brief Initializes the box with its default state.
     */
    Box();

    /**
     * @brief Constructs the box from an existing instance.
     * @param box Axis-aligned bounds.
     */
    Box(const AABB::Box& box);

    /**
     * @brief Constructs the box from an existing instance.
     * @param other Instance to copy or compare.
     */
    Box(const Box& other);

    /**
     * @brief Assigns the supplied state to this instance.
     * @param box Axis-aligned bounds.
     * @return Reference to the updated instance.
     */
    Box& operator=(const AABB::Box& box);

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    Box& operator=(const Box& other);

    /**
     * @brief Tests the two values for equality.
     * @param other Value to compare with this instance.
     * @return True if the compared values are equal.
     */
    bool operator==(const Box& other) const;

    /**
     * @brief Tests whether the two values differ.
     * @param other Value to compare with this instance.
     * @return True if the compared values differ.
     */
    bool operator!=(const Box& other) const;

    /**
     * @brief Checks whether the box contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Tests whether the bounds contain the given sample.
     * @param point Point in model coordinates.
     * @return True if the requested operation succeeds.
     */
    bool ContainPoint(const glm::vec3& point) const;

    /**
     * @brief Stores the supplied box value.
     * @param center Center in model coordinates.
     * @param xAxis X axis.
     * @param yAxis Y axis.
     * @param zAxis Z axis.
     * @param extents Extents.
     */
    void Set(
        const glm::vec3& center,
        const glm::vec3& xAxis,
        const glm::vec3& yAxis,
        const glm::vec3& zAxis,
        const glm::vec3& extents);

    /**
     * @brief Restores the initial state.
     */
    void Reset();

    /**
     * @brief Retrieves the corners.
     * @param verts Verts.
     */
    void GetCorners(glm::vec3 verts[8]) const;

    /**
     * @brief Applies a transformation to the specified geometry.
     * @param matrix Transformation matrix.
     */
    void Transform(const glm::mat4& matrix);

protected:

    /**
     * @brief Computes the ext axis.
     */
    void ComputeExtAxis() {
        extent_x_ = x_axis_ * extents_.x;
        extent_y_ = y_axis_ * extents_.y;
        extent_z_ = z_axis_ * extents_.z;
    }

public:

    /**
     * @brief The center of the axis-aligned bounding box.
     */
    glm::vec3 center_;

    /**
     * @brief The x-axis vector of the axis-aligned bounding box.
     */
    glm::vec3 x_axis_;

    /**
     * @brief The y-axis vector of the axis-aligned bounding box.
     */
    glm::vec3 y_axis_;

    /**
     * @brief The z-axis vector of the axis-aligned bounding box.
     */
    glm::vec3 z_axis_;

    /**
     * @brief The x-axis vector.
     */
    glm::vec3 extent_x_;

    /**
     * @brief The y-axis vector.
     */
    glm::vec3 extent_y_;

    /**
     * @brief The z-axis vector.
     */
    glm::vec3 extent_z_;

    /**
     * @brief The lengths of the x, y and z axes.
     */
    glm::vec3 extents_;
};

}

#endif
