/**
 * @file line-segment.h
 * @brief Line segment for geometry primitives.
 */

#ifndef TS_BASE_MATH_LINE_SEGMENT_H
#define TS_BASE_MATH_LINE_SEGMENT_H

#include "base/require.h"
#include "rect.h"
#include "vector.h"

namespace XOS::TS::Math {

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
    LineSegment(const glm::vec2& point0, const glm::vec2& point1);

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
     * @brief Tests valid for the supplied line segment data.
     * @return True if the supplied values satisfy the test.
     */
    bool Valid() const;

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
    bool IsPointOn(const glm::vec2& point) const;

    /**
     * @brief Computes the intersection for the supplied geometry.
     * @param segment Segment.
     * @return True if an intersection was found.
     */
    bool Intersect(const LineSegment& segment) const;

    /**
     * @brief Computes the intersection for the supplied geometry.
     * @param rect Rect.
     * @return True if an intersection was found.
     */
    bool Intersect(const Rect& rect) const;

    /**
     * @brief Finds the closest surface point to the query.
     * @param point Point in model coordinates.
     * @return Nearest point.
     */
    glm::vec2 NearestPoint(const glm::vec2& point) const;

protected:

    /**
     * @brief Point 0.
     */
    glm::vec2 point_0_ = {0, 0};

    /**
     * @brief Point 1.
     */
    glm::vec2 point_1_ = {0, 0};
};

}

#endif
