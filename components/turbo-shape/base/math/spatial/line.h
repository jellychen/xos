/**
 * @file line.h
 * @brief Line for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_LINE_H
#define TS_BASE_MATH_SPATIAL_LINE_H

#include "base/require.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "plane.h"

namespace XOS::TS::Math3D {

/**
 * @brief Line for geometry.
 */
class Line {
    friend class Intersect;
    friend class Ray;

public:

    /**
     * @brief Initializes the line with its default state.
     */
    Line() = default;

    /**
     * @brief Initializes the line from the supplied parameters.
     * @param point0 Point0.
     * @param point1 Point1.
     */
    Line(const glm::vec3& point0, const glm::vec3& point1);

    /**
     * @brief Tests the two values for equality.
     * @param other Value to compare with this instance.
     * @return True if the compared values are equal.
     */
    bool operator==(const Line& other) const;

    /**
     * @brief Tests whether the two values differ.
     * @param other Value to compare with this instance.
     * @return True if the compared values differ.
     */
    bool operator!=(const Line& other) const;

    /**
     * @brief Retrieves the point.
     * @return Point.
     */
    glm::vec3 GetPoint() const;

    /**
     * @brief Retrieves the random point.
     * @return Random point.
     */
    glm::vec3 GetRandomPoint() const;

    /**
     * @brief Computes the direction of the current geometry.
     * @return Computed vec3.
     */
    glm::vec3 Dir() const;

    /**
     * @brief Tests whether the query point lies on the geometry.
     * @param point Point in model coordinates.
     * @return True when the line is point on.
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
     * @brief Computes the Euclidean distance in model coordinates.
     * @param point Point in model coordinates.
     * @return Euclidean distance in model units.
     */
    float Distance(const glm::vec3& point) const;

protected:

    /**
     * @brief Dir.
     */
    glm::vec3 dir_ = {1, 0, 0};

    /**
     * @brief Location.
     */
    glm::vec3 location_ = {0, 0, 0};
};

}

#endif
