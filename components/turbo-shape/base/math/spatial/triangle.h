/**
 * @file triangle.h
 * @brief Triangle for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_TRIANGLE_H
#define TS_BASE_MATH_SPATIAL_TRIANGLE_H

#include "base/require.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"

namespace XOS::TS::Math3D {

/**
 * @brief Triangle for geometry.
 */
class Triangle {
    friend class Intersect;
    friend class RayPicker;

public:

    /**
     * @brief Initializes the triangle with its default state.
     */
    Triangle() = default;

    /**
     * @brief Initializes the triangle from the supplied parameters.
     * @param a Vector in the active coordinate frame.
     * @param b Vector in the active coordinate frame.
     * @param c Third operand.
     */
    Triangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c);

    /**
     * @brief Tests the two values for equality.
     * @param other Value to compare with this instance.
     * @return True if the compared values are equal.
     */
    bool operator==(const Triangle& other) const;

    /**
     * @brief Tests whether the two values differ.
     * @param other Value to compare with this instance.
     * @return True if the compared values differ.
     */
    bool operator!=(const Triangle& other) const;

    /**
     * @brief Applies a transformation to the specified geometry.
     * @param matrix Transformation matrix.
     */
    void Transform(const glm::mat4& matrix);

    /**
     * @brief Measures the area of the supplied geometry.
     * @return Computed float.
     */
    float Area() const;

    /**
     * @brief Projects the query onto the nearest point of the supplied geometry.
     * @param point Point in model coordinates.
     * @return Closest point.
     */
    glm::vec3 ClosestPoint(const glm::vec3& point) const;

protected:

    /**
     * @brief First component.
     */
    glm::vec3 a_ = {0, 0, 0};

    /**
     * @brief Second component.
     */
    glm::vec3 b_ = {0, 0, 0};

    /**
     * @brief Third component.
     */
    glm::vec3 c_ = {0, 0, 0};
};

}

#endif
