/**
 * @file line.h
 * @brief Line for geometry primitives.
 */

#ifndef TS_BASE_MATH_LINE_H
#define TS_BASE_MATH_LINE_H

#include "base/require.h"
#include "vector.h"

namespace XOS::TS::Math {

/**
 * @brief Line for geometry.
 */
class Line {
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
    Line(const glm::vec2& point0, const glm::vec2& point1);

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
     * @brief Tests whether the query point lies on the geometry.
     * @param point Point in model coordinates.
     * @return True when the line is point on.
     */
    bool IsPointOn(const glm::vec2& point) const;

protected:

    /**
     * @brief Dir.
     */
    glm::vec2 dir_ = {1, 0};

    /**
     * @brief Location.
     */
    glm::vec2 location_ = {0, 0};
};

}

#endif
