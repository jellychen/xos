/**
 * @file ray-picker-line-segment.cc
 * @brief Ray picker line segment for geometry primitives.
 */

#include "ray-picker.h"

#include "lines-closest-point.h"

namespace XOS::TS::Math3D {

/**
 * @brief Tests the picking ray against the supplied geometry.
 * @param ls Line segment used for this operation.
 * @param distance Distance in model units.
 * @param pointOnRay Point on ray.
 * @param pointOnSegment Point on segment.
 * @return True on success, false if the input or operation is invalid.
 */
bool RayPicker::Try(
    const LineSegment& ls,
    float*             distance,
    glm::vec3*         pointOnRay,
    glm::vec3*         pointOnSegment) const {
    const glm::vec3& v0        = ls.Point0();
    const glm::vec3& v1        = ls.Point1();
    glm::vec3        segCenter = ls.Center();
    glm::vec3        segDir    = glm::normalize(v1 - v0);
    glm::vec3        diff      = ray_.Origin() - segCenter;

    const auto segExtent = glm::distance(v0, v1) * 0.5f;
    const auto a01       = -glm::dot(ray_.Dir(), segDir);
    const auto b0        = glm::dot(diff, ray_.Dir());
    const auto b1        = -glm::dot(diff, segDir);
    const auto c         = diff.x * diff.x + diff.y * diff.y + diff.z * diff.z;
    const auto det       = fabs(1 - a01 * a01);

    float s0;
    float s1;
    float sqrDist;
    float extDet;

    if (det > 0) {
        s0     = a01 * b1 - b0;
        s1     = a01 * b0 - b1;
        extDet = segExtent * det;

        if (s0 >= 0) {
            if (s1 >= -extDet) {
                if (s1 <= extDet) {
                    const float invDet = 1 / det;
                    s0 *= invDet;
                    s1 *= invDet;
                    sqrDist = s0 * (s0 + a01 * s1 + 2 * b0) + s1 * (a01 * s0 + s1 + 2 * b1) + c;
                } else {
                    s1      = segExtent;
                    s0      = std::max<float>(0, -(a01 * s1 + b0));
                    sqrDist = -s0 * s0 + s1 * (s1 + 2 * b1) + c;
                }
            } else {
                s1      = -segExtent;
                s0      = std::max<float>(0, -(a01 * s1 + b0));
                sqrDist = -s0 * s0 + s1 * (s1 + 2 * b1) + c;
            }
        } else {
            if (s1 <= -extDet) {
                s0      = std::max<float>(0, -(-a01 * segExtent + b0));
                s1      = (s0 > 0) ? -segExtent
                                   : std::min<float>(std::max<float>(-segExtent, -b1), segExtent);
                sqrDist = -s0 * s0 + s1 * (s1 + 2 * b1) + c;
            } else if (s1 <= extDet) {
                s0      = 0;
                s1      = std::min<float>(std::max<float>(-segExtent, -b1), segExtent);
                sqrDist = s1 * (s1 + 2 * b1) + c;
            } else {
                s0      = std::max<float>(0, -(a01 * segExtent + b0));
                s1      = (s0 > 0) ? segExtent
                                   : std::min<float>(std::max<float>(-segExtent, -b1), segExtent);
                sqrDist = -s0 * s0 + s1 * (s1 + 2 * b1) + c;
            }
        }
    } else {
        s1      = (a01 > 0) ? -segExtent : segExtent;
        s0      = std::max<float>(0, -(a01 * s1 + b0));
        sqrDist = -s0 * s0 + s1 * (s1 + 2 * b1) + c;
    }

    if (nullptr != distance) {
        *distance = (float)sqrt(sqrDist);
    }

    if (nullptr != pointOnRay) {
        *pointOnRay = ray_.Origin() + ray_.Dir() * s0;
    }

    if (nullptr != pointOnSegment) {
        *pointOnSegment = segCenter + segDir * s1;
    }

    return true;
}

}
