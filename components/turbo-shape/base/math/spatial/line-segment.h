/**
 * @file line-segment.h
 * @brief Line segment for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_LINE_SEGMENT_H
#define TS_BASE_MATH_SPATIAL_LINE_SEGMENT_H

#include "base/require.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "line.h"
#include "plane.h"

namespace XOS::TS::Math3D {

/**
 * @brief Line segment for geometry.
 */
class LineSegment {
public:

    /**
     * @brief Initializes the line segment with its default state.
     */
    LineSegment() = default;

    /**
     * @brief Initializes the line segment from the supplied parameters.
     * @param point0 Point0.
     * @param point1 Point1.
     */
    LineSegment(const glm::vec3& point0, const glm::vec3& point1);

    /**
     * @brief Tests the two values for equality.
     * @param other Value to compare with this instance.
     * @return True if the compared values are equal.
     */
    bool operator==(const LineSegment& other) const;

    /**
     * @brief Tests whether the two values differ.
     * @param other Value to compare with this instance.
     * @return True if the compared values differ.
     */
    bool operator!=(const LineSegment& other) const;

    /**
     * @brief Stores the supplied line segment value.
     * @param point0 Point0.
     * @param point1 Point1.
     * @return True on success, false if the input or operation is invalid.
     */
    bool Set(const glm::vec3& point0, const glm::vec3& point1);

    /**
     * @brief Tests valid for the supplied line segment data.
     * @return True if the supplied values satisfy the test.
     */
    bool Valid() const;

    /**
     * @brief Retrieves the point0 of the line segment.
     * @return Borrowed point0 reference, valid while the underlying storage is unchanged.
     */
    const glm::vec3& Point0() const;

    /**
     * @brief Retrieves the point1 of the line segment.
     * @return Borrowed point1 reference, valid while the underlying storage is unchanged.
     */
    const glm::vec3& Point1() const;

    /**
     * @brief Computes the center of the geometry.
     * @return Position in model coordinates.
     */
    glm::vec3 Center() const;

    /**
     * @brief Retrieves the as line of the line segment.
     * @return As line.
     */
    Line AsLine() const;

    /**
     * @brief Measures the geometric length.
     * @return Length in model units.
     */
    float Length() const;

    /**
     * @brief Tests whether the query point lies on the geometry.
     * @param point Point in model coordinates.
     * @return True when the line segment is point on.
     */
    bool IsPointOn(const glm::vec3& point) const;

    /**
     * @brief Applies a transformation to the specified geometry.
     * @param matrix Transformation matrix.
     */
    void Transform(const glm::mat4& matrix);

    /**
     * @brief Computes the intersection for the supplied geometry.
     * @param plane Reference plane.
     * @param point Point in model coordinates.
     * @return True if an intersection was found.
     */
    bool Intersect(const Plane& plane, glm::vec3* point) const;

    /**
     * @brief Computes the disntace result for geometry.
     * @param point Point in model coordinates.
     * @return Disntace.
     */
    Math::Scalar Disntace(const glm::vec3& point) const;

protected:

    /**
     * @brief Point 0.
     */
    glm::vec3 point_0_ = {0, 0, 0};

    /**
     * @brief Point 1.
     */
    glm::vec3 point_1_ = {0, 0, 0};
};

}

#endif
