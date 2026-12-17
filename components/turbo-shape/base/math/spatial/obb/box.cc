/**
 * @file box.cc
 * @brief Box for geometry primitives.
 */

#include "box.h"

namespace XOS::TS::Math3D::OBB {

/**
 * @brief Initializes the box with its default state.
 */
Box::Box() {
    /*
     * Reset the box to its default values.
     */
    Reset();
}

/**
 * @brief Constructs the box from an existing instance.
 * @param box Axis-aligned bounds.
 */
Box::Box(const AABB::Box& box) {
    operator=(box);
}

/**
 * @brief Constructs the box from an existing instance.
 * @param other Instance to copy or compare.
 */
Box::Box(const Box& other) {
    operator=(other);
}

/**
 * @brief Assigns the supplied state to this instance.
 * @param box Axis-aligned bounds.
 * @return Reference to the updated instance.
 */
Box& Box::operator=(const AABB::Box& box) {
    /*
     * Reset the box.
     */
    Reset();

    if (box.Empty()) {
        return *this;
    }

    /*
     * Compute the center of the box.
     */
    center_ = (box.GetMin() + box.GetMax()) * 0.5f;

    /*
     * Compute the x-axis of the box.
     */
    x_axis_ = glm::vec3(1.0f, 0.0f, 0.0f);

    /*
     * Compute the y-axis of the box.
     */
    y_axis_ = glm::vec3(0.0f, 1.0f, 0.0f);

    /*
     * Compute the z-axis of the box.
     */
    z_axis_ = glm::vec3(0.0f, 0.0f, 1.0f);

    /*
     * Compute the extents of the box.
     */
    extents_ = (box.GetMax() - box.GetMin()) * 0.5f;

    /*
     * Compute the extents axis of the box.
     */
    ComputeExtAxis();

    return *this;
}

/**
 * @brief Assigns the supplied state to this instance.
 * @param other Source instance to copy.
 * @return Reference to the updated instance.
 */
Box& Box::operator=(const Box& other) {
    if (&other != this) {
        center_   = other.center_;
        x_axis_   = other.x_axis_;
        y_axis_   = other.y_axis_;
        z_axis_   = other.z_axis_;
        extent_x_ = other.extent_x_;
        extent_y_ = other.extent_y_;
        extent_z_ = other.extent_z_;
        extents_  = other.extents_;
    }

    return *this;
}

/**
 * @brief Tests the two values for equality.
 * @param other Value to compare with this instance.
 * @return True if the compared values are equal.
 */
bool Box::operator==(const Box& other) const {
    if (&other == this) {
        return true;
    }

    auto same = true;

    /*
     * Compare the center, xAxis, yAxis, zAxis, and extents.
     */
    same = same && XOS::TS::Math::Equals(center_, other.center_);
    same = same && XOS::TS::Math::Equals(x_axis_, other.x_axis_);
    same = same && XOS::TS::Math::Equals(y_axis_, other.y_axis_);
    same = same && XOS::TS::Math::Equals(z_axis_, other.z_axis_);
    same = same && XOS::TS::Math::Equals(extents_, other.extents_);

    return same;
}

/**
 * @brief Tests whether the two values differ.
 * @param other Value to compare with this instance.
 * @return True if the compared values differ.
 */
bool Box::operator!=(const Box& other) const {
    return !operator==(other);
}

/**
 * @brief Checks whether the box contains no elements.
 * @return True when the active range is empty.
 */
bool Box::Empty() const {
    /*
     * Zero vector.
     */
    static constexpr glm::vec3 kZeroVector = glm::vec3(0.0f);

    return XOS::TS::Math::Equals(x_axis_, kZeroVector) ||
           XOS::TS::Math::Equals(y_axis_, kZeroVector) ||
           XOS::TS::Math::Equals(z_axis_, kZeroVector) ||
           XOS::TS::Math::Equals(extents_, kZeroVector);
}

/**
 * @brief Tests whether the bounds contain the given sample.
 * @param point Point in model coordinates.
 * @return True if the requested operation succeeds.
 */
bool Box::ContainPoint(const glm::vec3& point) const {
    glm::vec3 vd = point - center_;

    /*
     * Check the x-axis.
     */
    float d = glm::dot(x_axis_, vd);
    if (d > extents_.x || d < -extents_.x) {
        return false;
    }

    /*
     * Check the y-axis.
     */
    d = glm::dot(y_axis_, vd);
    if (d > extents_.y || d < -extents_.y) {
        return false;
    }

    /*
     * Check the z-axis.
     */
    d = glm::dot(z_axis_, vd);
    if (d > extents_.z || d < -extents_.z) {
        return false;
    }

    /*
     * All axes are ok, the point is inside the box.
     */
    return true;
}

/**
 * @brief Stores the supplied box value.
 * @param center Center in model coordinates.
 * @param xAxis X axis.
 * @param yAxis Y axis.
 * @param zAxis Z axis.
 * @param extents Extents.
 */
void Box::Set(
    const glm::vec3& center,
    const glm::vec3& xAxis,
    const glm::vec3& yAxis,
    const glm::vec3& zAxis,
    const glm::vec3& extents) {
    center_  = center;
    x_axis_  = xAxis;
    y_axis_  = yAxis;
    z_axis_  = zAxis;
    extents_ = extents;

    ComputeExtAxis();
}

/**
 * @brief Restores the initial state.
 */
void Box::Reset() {
    center_   = glm::vec3(0);
    x_axis_   = glm::vec3(0);
    y_axis_   = glm::vec3(0);
    z_axis_   = glm::vec3(0);
    extent_x_ = glm::vec3(0);
    extent_y_ = glm::vec3(0);
    extent_z_ = glm::vec3(0);
    extents_  = glm::vec3(0);
}

/**
 * @brief Retrieves the corners.
 * @param verts Verts.
 */
void Box::GetCorners(glm::vec3 verts[8]) const {
    verts[0] = center_ - extent_x_ + extent_y_ + extent_z_;
    verts[1] = center_ - extent_x_ - extent_y_ + extent_z_;
    verts[2] = center_ + extent_x_ - extent_y_ + extent_z_;
    verts[3] = center_ + extent_x_ + extent_y_ + extent_z_;
    verts[4] = center_ - extent_x_ + extent_y_ - extent_z_;
    verts[5] = center_ - extent_x_ - extent_y_ - extent_z_;
    verts[6] = center_ + extent_x_ - extent_y_ - extent_z_;
    verts[7] = center_ + extent_x_ + extent_y_ - extent_z_;
}

/**
 * @brief Applies a transformation to the specified geometry.
 * @param matrix Transformation matrix.
 */
void Box::Transform(const glm::mat4& matrix) {
    /*
     * Transform the center of the box.
     */

    /*
     * Center;.
     */
    glm::vec4 newcenter = matrix * glm::vec4(center_.x, center_.y, center_.z, 1.0f);
    center_.x           = newcenter.x / newcenter.w;
    center_.y           = newcenter.y / newcenter.w;
    center_.z           = newcenter.z / newcenter.w;

    /*
     * Transform the axes of the box.
     */
    x_axis_ = glm::normalize(glm::vec3(matrix * glm::vec4(x_axis_, 0.0f)));
    y_axis_ = glm::normalize(glm::vec3(matrix * glm::vec4(y_axis_, 0.0f)));
    z_axis_ = glm::normalize(glm::vec3(matrix * glm::vec4(z_axis_, 0.0f)));

    /*
     * Decompose the matrix.
     */
    glm::vec3 scale;
    glm::quat quat;
    glm::vec3 translation;
    glm::vec3 skew;
    glm::vec4 perspective;
    glm::decompose(matrix, scale, quat, translation, skew, perspective);

    /*
     * Transform the extents of the box.
     */
    extents_.x *= scale.x;
    extents_.y *= scale.y;
    extents_.z *= scale.z;

    /*
     * Recompute the extents of the box.
     */
    ComputeExtAxis();
}

}
