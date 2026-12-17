/**
 * @file line.cc
 * @brief Line for geometry primitives.
 */

#include "line.h"

namespace XOS::TS::Math {

/**
 * @brief Initializes the line from the supplied parameters.
 * @param point0 Point0.
 * @param point1 Point1.
 * @throws std::invalid_argument Point0 == point1.
 */
Line::Line(const glm::vec2& point0, const glm::vec2& point1) {
    if (XOS::TS::Math::Equals(point0, point1)) {
        throw std::invalid_argument("point0 == point1");
    }

    /*
     * Set location_ to point0.
     */
    location_ = point0;

    /*
     * Set dir_ to point1 - point0.
     */
    dir_ = glm::normalize(point1 - point0);
}

/**
 * @brief Tests the two values for equality.
 * @param other Value to compare with this instance.
 * @return True if the compared values are equal.
 */
bool Line::operator==(const Line& other) const {
    if (!XOS::TS::Math::Equals(other.dir_, dir_)) {
        return false;
    }

    return IsPointOn(other.location_);
}

/**
 * @brief Tests whether the two values differ.
 * @param other Value to compare with this instance.
 * @return True if the compared values differ.
 */
bool Line::operator!=(const Line& other) const {
    return !operator==(other);
}

/**
 * @brief Tests whether the query point lies on the geometry.
 * @param point Point in model coordinates.
 * @return True when the line is point on.
 */
bool Line::IsPointOn(const glm::vec2& point) const {
    if (XOS::TS::Math::Equals(location_, point)) {
        return true;
    }

    auto dir0 = glm::normalize(point - location_);

    auto dir1 = glm::vec2(-dir0.x, -dir0.y);

    return XOS::TS::Math::Equals(dir0, dir_) || XOS::TS::Math::Equals(dir1, dir_);
}

}
