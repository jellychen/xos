/**
 * @file line.cc
 * @brief Line for geometry primitives.
 */

#include "line.h"

namespace XOS::TS::Math3D {

/**
 * @brief Initializes the line from the supplied parameters.
 * @param point0 Point0.
 * @param point1 Point1.
 * @throws std::invalid_argument Point0 == point1.
 */
Line::Line(const glm::vec3& point0, const glm::vec3& point1) {
    if (XOS::TS::Math::Equals(point0, point1)) {
        /*
         * Throw an exception if they are.
         */
        throw std::invalid_argument("point0 == point1");
    }

    location_ = point0;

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
 * @brief Retrieves the point.
 * @return Point.
 */
glm::vec3 Line::GetPoint() const {
    return location_;
}

/**
 * @brief Retrieves the random point.
 * @return Random point.
 */
glm::vec3 Line::GetRandomPoint() const {
    std::random_device rd;
    std::mt19937       mt(rd());
    return location_ + (float)mt() * dir_;
}

/**
 * @brief Computes the direction of the current geometry.
 * @return Computed vec3.
 */
glm::vec3 Line::Dir() const {
    return dir_;
}

/**
 * @brief Tests whether the query point lies on the geometry.
 * @param point Point in model coordinates.
 * @return True when the line is point on.
 */
bool Line::IsPointOn(const glm::vec3& point) const {
    if (XOS::TS::Math::Equals(location_, point)) {
        return true;
    }

    auto dir0 = glm::normalize(point - location_);

    return XOS::TS::Math::Equals(dir0, dir_) || XOS::TS::Math::Equals(-1.0f * dir0, dir_);
}

/**
 * @brief Applies a transformation to the specified geometry.
 * @param matrix Transformation matrix.
 */
void Line::Transform(const glm::mat4& matrix) {
    auto l = matrix * glm::vec4(location_.x, location_.y, location_.z, 1);

    /*
     * Calculate the direction vector.
     */
    auto d = matrix * glm::vec4(dir_.x, dir_.y, dir_.z, 0);

    /*
     * Set the direction vector.
     */
    dir_ = glm::vec3(d.x, d.y, d.z);

    /*
     * Set the location vector.
     */
    location_ = glm::vec3(l.x / l.w, l.y / l.w, l.z / l.w);
}

/**
 * @brief Computes the intersection for the supplied geometry.
 * @param plane Reference plane.
 * @param point Point in model coordinates.
 * @return True if an intersection was found.
 */
bool Line::Intersect(const Plane& plane, glm::vec3* point) const {
    if (XOS::TS::Base::IsZero(glm::dot(plane.normal_, dir_))) {
        if (plane.IsPointOn(location_)) {
            if (point) {
                *point = location_;
            }

            return true;
        } else {
            return false;
        }
    }

    if (point) {
        *point = location_ + (plane.distance_ - glm::dot(location_, plane.normal_)) /
                                 glm::dot(dir_, plane.normal_) * dir_;
    }

    return true;
}

/**
 * @brief Computes the Euclidean distance in model coordinates.
 * @param point Point in model coordinates.
 * @return Euclidean distance in model units.
 */
float Line::Distance(const glm::vec3& point) const {
    if (XOS::TS::Math::Equals(point, location_)) {
        return 0;
    } else {
        const auto t = glm::dot(point - location_, dir_);
        const auto p = location_ + t * dir_;
        return glm::distance(p, point);
    }
}

}
