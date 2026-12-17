/**
 * @file line-segment.cc
 * @brief Line segment for geometry primitives.
 */

#include "line-segment.h"

namespace XOS::TS::Math {

/**
 * @brief Initializes the line segment from the supplied parameters.
 * @param point0 Point0.
 * @param point1 Point1.
 * @throws std::invalid_argument Point0 == point1.
 */
LineSegment::LineSegment(const glm::vec2& point0, const glm::vec2& point1) {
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
         * Both points are on the same line segment.
         */
        return true;
    }

    if (XOS::TS::Math::Equals(point_1_, other.point_0_) &&
        XOS::TS::Math::Equals(point_0_, other.point_1_)) {
        /*
         * Both points are on the same line segment.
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
bool LineSegment::IsPointOn(const glm::vec2& point) const {
    if (XOS::TS::Math::Equals(point_0_, point)) {
        return true;
    }

    /*
     * Compute the direction between the points.
     */
    auto dir0 = point_1_ - point_0_;
    auto dir1 = point - point_0_;

    /*
     * Then the points are not on the same line.
     */
    if (!XOS::TS::Math::Equals(glm::normalize(dir0), glm::normalize(dir1))) {
        return false;
    } else {
        /*
         * Then the distance between the points is the same as the distance between the endpoints.
         */
        return glm::length(dir1) <= glm::length(dir0);
    }
}

/**
 * @brief Computes the intersection for the supplied geometry.
 * @param segment Segment.
 * @return True if an intersection was found.
 */
bool LineSegment::Intersect(const LineSegment& segment) const {
    {
        /*
         * Compute a and m.
         */
        auto a = segment.point_0_ - segment.point_1_;
        auto m = point_0_ - segment.point_1_;
        auto n = point_1_ - segment.point_1_;
        if (glm::dot(a, m) * glm::dot(a, n) > 0) {
            return false;
        }
    }

    {
        /*
         * Compute a and m.
         */
        auto a = point_0_ - point_1_;
        auto m = segment.point_0_ - point_1_;
        auto n = segment.point_1_ - point_1_;
        if (glm::dot(a, m) * glm::dot(a, n) > 0) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Computes the intersection for the supplied geometry.
 * @param rect Rect.
 * @return True if an intersection was found.
 */
bool LineSegment::Intersect(const Rect& rect) const {
    if (!rect.HasArea()) {
        return false;
    }

    if (rect.IsPointIn(point_0_) || rect.IsPointIn(point_1_)) {
        return true;
    }

    LineSegment s0;
    s0.point_0_.x = rect.x_;
    s0.point_0_.y = rect.y_;
    s0.point_1_.x = rect.x_ + rect.w_;
    s0.point_1_.y = rect.y_ + rect.h_;

    if (Intersect(s0)) {
        return true;
    }

    LineSegment s1;
    s1.point_0_.x = rect.x_;
    s1.point_0_.y = rect.y_ + rect.h_;
    s1.point_1_.x = rect.x_ + rect.w_;
    s1.point_1_.y = rect.y_;

    if (Intersect(s1)) {
        return true;
    }

    return false;
}

/**
 * @brief Finds the closest surface point to the query.
 * @param point Point in model coordinates.
 * @return Nearest point.
 */
glm::vec2 LineSegment::NearestPoint(const glm::vec2& point) const {
    const auto& ps   = point;
    const auto& p0   = point_0_;
    const auto& p1   = point_1_;
    auto        dir0 = glm::normalize(p1 - p0);
    auto        dir1 = ps - p0;
    auto        dot  = glm::dot(dir0, dir1);
    if (dot <= 0) {
        return p0;
    }

    auto pt = p0 + dir0 * dot;
    if (glm::distance(pt, p0) > glm::distance(p0, p1)) {
        return p1;
    }

    return pt;
}

}
