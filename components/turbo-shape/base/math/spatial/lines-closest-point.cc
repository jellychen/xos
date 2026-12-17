/**
 * @file lines-closest-point.cc
 * @brief Lines closest point for geometry primitives.
 */

#include "lines-closest-point.h"

namespace XOS::TS::Math3D {

/**
 * @brief Computes the calc result for geometry.
 * @param l1 Vec3 used for this operation.
 * @param l2 Vec3 used for this operation.
 * @param l1Point L1 point.
 * @param l2Point L2 point.
 * @return Computed vec3.
 */
glm::vec3 LinesClosestPoint::Calc(
    const glm::vec3 l1[2],
    const glm::vec3 l2[2],
    glm::vec3*      l1Point,
    glm::vec3*      l2Point) {
    assert(nullptr != l1);
    assert(
        !(XOS::TS::Base::Equal(l1[0].x, l1[1].x) && XOS::TS::Base::Equal(l1[0].y, l1[1].y) &&
          XOS::TS::Base::Equal(l1[0].z, l1[1].z)));
    assert(nullptr != l2);
    assert(
        !(XOS::TS::Base::Equal(l2[0].x, l2[1].x) && XOS::TS::Base::Equal(l2[0].y, l2[1].y) &&
          XOS::TS::Base::Equal(l2[0].z, l2[1].z)));
    auto v1  = l1[0] - l1[1];
    auto v2  = l2[0] - l2[1];
    auto n   = glm::cross(v1, v2);
    auto ab  = l1[0] - l2[0];
    auto ans = glm::dot(n, ab) / glm::length(n);
    auto p1  = l1[0];
    auto p2  = l2[0];
    auto d1  = l1[1] - l1[0];
    auto d2  = l2[1] - l2[0];
    auto t1  = glm::dot(glm::cross(p2 - p1, d2), glm::cross(d1, d2));
    auto t2  = glm::dot(glm::cross(p2 - p1, d1), glm::cross(d1, d2));
    auto dd  = glm::length(glm::cross(d1, d2));
    t1 /= dd * dd;
    t2 /= dd * dd;
    auto an1 = l1[0] + (l1[1] + l1[0]) * t1;
    auto an2 = l2[0] + (l2[1] - l2[0]) * t2;

    if (nullptr != l1Point) {
        *l1Point = an1;
    }

    if (nullptr != l2Point) {
        *l2Point = an2;
    }

    return (an1 + an2) / 2.0f;
}

/**
 * @brief Projects a model-space point onto the target geometry.
 * @param l1 Vec3 used for this operation.
 * @param l2 Vec3 used for this operation.
 * @return Projected point in the target coordinate frame.
 */
glm::vec3 LinesClosestPoint::Project(const glm::vec3 l1[2], const glm::vec3 l2[2]) {
    assert(nullptr != l1);
    assert(
        !(XOS::TS::Base::Equal(l1[0].x, l1[1].x) && XOS::TS::Base::Equal(l1[0].y, l1[1].y) &&
          XOS::TS::Base::Equal(l1[0].z, l1[1].z)));
    assert(nullptr != l2);
    assert(
        !(XOS::TS::Base::Equal(l2[0].x, l2[1].x) && XOS::TS::Base::Equal(l2[0].y, l2[1].y) &&
          XOS::TS::Base::Equal(l2[0].z, l2[1].z)));
    auto v1  = l1[0] - l1[1];
    auto v2  = l2[0] - l2[1];
    auto n   = glm::cross(v1, v2);
    auto ab  = l1[0] - l2[0];
    auto ans = glm::dot(n, ab) / glm::length(n);
    auto p1  = l1[0];
    auto p2  = l2[0];
    auto d1  = l1[1] - l1[0];
    auto d2  = l2[1] - l2[0];
    auto t2  = glm::dot(glm::cross(p2 - p1, d1), glm::cross(d1, d2));
    auto dd  = glm::length(glm::cross(d1, d2));
    t2 /= dd * dd;
    return l2[0] + (l2[1] - l2[0]) * t2;
}

}
