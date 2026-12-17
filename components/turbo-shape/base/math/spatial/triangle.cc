/**
 * @file triangle.cc
 * @brief Triangle for geometry primitives.
 */

#include "triangle.h"

namespace XOS::TS::Math3D {

/**
 * @brief Initializes the triangle from the supplied parameters.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 * @param c Third operand.
 */
Triangle::Triangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c)
    : a_(a), b_(b), c_(c) {
    ;
}

/**
 * @brief Tests the two values for equality.
 * @param other Value to compare with this instance.
 * @return True if the compared values are equal.
 */
bool Triangle::operator==(const Triangle& other) const {
    if (this == &other) {
        return false;
    }

    return XOS::TS::Base::Equal(a_.x, other.a_.x) && XOS::TS::Base::Equal(a_.y, other.a_.y) &&
           XOS::TS::Base::Equal(a_.z, other.a_.z) && XOS::TS::Base::Equal(b_.x, other.b_.x) &&
           XOS::TS::Base::Equal(b_.y, other.b_.y) && XOS::TS::Base::Equal(b_.z, other.b_.z) &&
           XOS::TS::Base::Equal(c_.x, other.c_.x) && XOS::TS::Base::Equal(c_.y, other.c_.y) &&
           XOS::TS::Base::Equal(c_.z, other.c_.z);
}

/**
 * @brief Tests whether the two values differ.
 * @param other Value to compare with this instance.
 * @return True if the compared values differ.
 */
bool Triangle::operator!=(const Triangle& other) const {
    return !operator==(other);
}

/**
 * @brief Measures the area of the supplied geometry.
 * @return Computed float.
 */
float Triangle::Area() const {
    /*
     * Https://en.wikipedia.org/wiki/Triangle_area.
     */
    return 0.5f * glm::length(glm::cross(a_ - b_, a_ - c_));
}

/**
 * @brief Projects the query onto the nearest point of the supplied geometry.
 * @param point Point in model coordinates.
 * @return Closest point.
 */
glm::vec3 Triangle::ClosestPoint(const glm::vec3& point) const {
    const auto& p = point;
    const auto& a = a_;
    const auto& b = b_;
    const auto& c = c_;

    const glm::vec3 ab = b - a;
    const glm::vec3 ac = c - a;
    const glm::vec3 ap = p - a;

    const float d1 = glm::dot(ab, ap);
    const float d2 = glm::dot(ac, ap);

    if (d1 <= 0.f && d2 <= 0.f) {
        return a;
    }

    const glm::vec3 bp = p - b;
    const float     d3 = glm::dot(ab, bp);
    const float     d4 = glm::dot(ac, bp);

    if (d3 >= 0.f && d4 <= d3) {
        return b;
    }

    const glm::vec3 cp = p - c;
    const float     d5 = glm::dot(ab, cp);
    const float     d6 = glm::dot(ac, cp);

    if (d6 >= 0.f && d5 <= d6) {
        return c;
    }

    const float vc = d1 * d4 - d3 * d2;

    if (vc <= 0.f && d1 >= 0.f && d3 <= 0.f) {
        const float v = d1 / (d1 - d3);
        return a + v * ab;
    }

    const float vb = d5 * d2 - d1 * d6;

    if (vb <= 0.f && d2 >= 0.f && d6 <= 0.f) {
        const float v = d2 / (d2 - d6);
        return a + v * ac;
    }

    const float va = d3 * d6 - d5 * d4;

    if (va <= 0.f && (d4 - d3) >= 0.f && (d5 - d6) >= 0.f) {
        const float v = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return b + v * (c - b);
    }

    const float denom = 1.f / (va + vb + vc);
    const float v     = vb * denom;
    const float w     = vc * denom;
    return a + v * ab + w * ac;
}

}
