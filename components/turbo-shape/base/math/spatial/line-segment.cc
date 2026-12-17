/**
 * @file line-segment.cc
 * @brief Line segment for geometry primitives.
 */

#include "line-segment.h"

namespace XOS::TS::Math3D {

/**
 * @brief Initializes the line segment from the supplied parameters.
 * @param point0 Point0.
 * @param point1 Point1.
 * @throws std::invalid_argument Point0 == point1.
 */
LineSegment::LineSegment(const glm::vec3& point0, const glm::vec3& point1) {
    if (XOS::TS::Math::Equals(point0, point1)) {
        throw std::invalid_argument("point0 == point1");
    }
    point_0_ = point0;
    point_1_ = point1;
}

/**
 * @brief Tests the two values for equality.
 * @param other Value to compare with this instance.
 * @return True if the compared values are equal.
 */
bool LineSegment::operator==(const LineSegment& other) const {
    if (XOS::TS::Math::Equals(point_0_, other.point_0_) &&
        XOS::TS::Math::Equals(point_1_, other.point_1_)) {
        /*
         * Both points are at the same location.
         */
        return true;
    }

    if (XOS::TS::Math::Equals(point_1_, other.point_0_) &&
        XOS::TS::Math::Equals(point_0_, other.point_1_)) {
        /*
         * Both points are at the same location.
         */
        return true;
    }

    return false;
}

/**
 * @brief Tests whether the two values differ.
 * @param other Value to compare with this instance.
 * @return True if the compared values differ.
 */
bool LineSegment::operator!=(const LineSegment& other) const {
    return !operator==(other);
}

/**
 * @brief Tests valid for the supplied line segment data.
 * @return True if the supplied values satisfy the test.
 */
bool LineSegment::Valid() const {
    return !XOS::TS::Math::Equals(point_0_, point_1_);
}

/**
 * @brief Stores the supplied line segment value.
 * @param point0 Point0.
 * @param point1 Point1.
 * @return True on success, false if the input or operation is invalid.
 */
bool LineSegment::Set(const glm::vec3& point0, const glm::vec3& point1) {
    if (XOS::TS::Math::Equals(point0, point1)) {
        return false;
    }
    point_0_ = point0;
    point_1_ = point1;
    return true;
}

/**
 * @brief Retrieves the point0 of the line segment.
 * @return Borrowed point0 reference, valid while the underlying storage is unchanged.
 */
const glm::vec3& LineSegment::Point0() const {
    return point_0_;
}

/**
 * @brief Retrieves the point1 of the line segment.
 * @return Borrowed point1 reference, valid while the underlying storage is unchanged.
 */
const glm::vec3& LineSegment::Point1() const {
    return point_1_;
}

/**
 * @brief Computes the center of the geometry.
 * @return Position in model coordinates.
 */
glm::vec3 LineSegment::Center() const {
    return (point_0_ + point_1_) * 0.5f;
}

/**
 * @brief Retrieves the as line of the line segment.
 * @return As line.
 */
Line LineSegment::AsLine() const {
    return Line(point_0_, point_1_);
}

/**
 * @brief Measures the geometric length.
 * @return Length in model units.
 */
float LineSegment::Length() const {
    return glm::distance(point_0_, point_1_);
}

/**
 * @brief Tests whether the query point lies on the geometry.
 * @param point Point in model coordinates.
 * @return True when the line segment is point on.
 */
bool LineSegment::IsPointOn(const glm::vec3& point) const {
    if (XOS::TS::Math::Equals(point_0_, point)) {
        return true;
    }
    auto dir0 = glm::normalize(glm::abs(point_1_ - point_0_));
    auto dir1 = glm::normalize(glm::abs(point - point_0_));
    return XOS::TS::Math::Equals(dir0, dir1);
}

/**
 * @brief Applies a transformation to the specified geometry.
 * @param matrix Transformation matrix.
 */
void LineSegment::Transform(const glm::mat4& matrix) {
    auto firstValue = matrix * glm::vec4(point_0_.x, point_0_.y, point_0_.z, 1);

    auto secondValue = matrix * glm::vec4(point_1_.x, point_1_.y, point_1_.z, 1);

    point_0_ = glm::vec3(
        firstValue.x / firstValue.w, firstValue.y / firstValue.w, firstValue.z / firstValue.w);

    point_1_ = glm::vec3(
        secondValue.x / secondValue.w,
        secondValue.y / secondValue.w,
        secondValue.z / secondValue.w);
}

/**
 * @brief Computes the intersection for the supplied geometry.
 * @param plane Reference plane.
 * @param point Point in model coordinates.
 * @return True if an intersection was found.
 */
bool LineSegment::Intersect(const Plane& plane, glm::vec3* point) const {
    auto sideA = plane.GetPointSide(point_0_);
    if (Plane::ON == sideA) {
        if (nullptr != point) {
            *point = point_0_;
        }

        return true;
    }

    auto sideB = plane.GetPointSide(point_1_);
    if (Plane::ON == sideB) {
        if (nullptr != point) {
            *point = point_1_;
        }

        return true;
    }

    if (sideA == sideB) {
        return false;
    }

    return AsLine().Intersect(plane, point);
}

/**
 * @brief Computes the disntace result for geometry.
 * @param point Point in model coordinates.
 * @return Disntace.
 */
Math::Scalar LineSegment::Disntace(const glm::vec3& point) const {
    glm::vec3 lineVec = glm::normalize(point_0_ - point_1_);

    glm::vec3 pointVec = point - point_0_;

    float t = glm::dot(pointVec, lineVec);

    t = std::max(0.0f, std::min(t, 1.0f));

    glm::vec3 projection = point_0_ + t * lineVec;

    return glm::distance(projection, point);
}

}
