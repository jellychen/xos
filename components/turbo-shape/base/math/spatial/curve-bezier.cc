/**
 * @file curve-bezier.cc
 * @brief Curve bezier for geometry primitives.
 */

#include "curve-bezier.h"

namespace XOS::TS::Math3D {

/**
 * @brief Checks whether the curve bezier contains no elements.
 * @return True when the active range is empty.
 */
bool CurveBezier::Empty() const {
    return XOS::TS::Math::Equals(points_[0], points_[1]) &&
           XOS::TS::Math::Equals(points_[0], points_[2]) &&
           XOS::TS::Math::Equals(points_[0], points_[3]);
}

/**
 * @brief Provides the ordered control points.
 * @return Borrowed points reference, valid while the underlying storage is unchanged.
 */
const std::array<glm::vec3, 4>& CurveBezier::Points() const {
    return points_;
}

/**
 * @brief Retrieves the first control point.
 * @return Initial control point in curve order.
 */
glm::vec3 CurveBezier::Start() const {
    return points_[0];
}

/**
 * @brief Computes the center of the geometry.
 * @return Position in model coordinates.
 */
glm::vec3 CurveBezier::Center() const {
    return Interpolate(0.5);
}

/**
 * @brief Retrieves the final control point.
 * @return Final control point in curve order.
 */
glm::vec3 CurveBezier::End() const {
    return points_[3];
}

/**
 * @brief Stores the supplied curve bezier value.
 * @param p0 First point.
 * @param p1 Second point.
 * @param p2 Third point.
 * @param p3 Fourth point.
 */
void CurveBezier::Set(
    const glm::vec3& p0,
    const glm::vec3& p1,
    const glm::vec3& p2,
    const glm::vec3& p3) {
    points_[0] = p0;
    points_[1] = p1;
    points_[2] = p2;
    points_[3] = p3;
}

/**
 * @brief Interpolates between the supplied values.
 * @param t Interpolation or ray parameter.
 * @return Computed position in the target coordinate frame.
 */
glm::vec3 CurveBezier::Interpolate(float t) const {
    auto& p0 = points_[0];
    auto& p1 = points_[1];
    auto& p2 = points_[2];
    auto& p3 = points_[3];
    auto  s  = 1.0f - t;
    return (float)std::pow(s, 3) * p0 + 3 * t * (float)std::pow(s, 2) * p1 +
           3 * s * (float)std::pow(t, 2) * p2 + (float)std::pow(t, 3) * p3;
}

/**
 * @brief Computes the tangent at the supplied curve parameter.
 * @param t Interpolation or ray parameter.
 * @return Tangential.
 */
glm::vec3 CurveBezier::Tangential(float t) const {
    auto& p0 = points_[0];
    auto& p1 = points_[1];
    auto& p2 = points_[2];
    auto& p3 = points_[3];
    auto  s  = 1.0f - t;
    return 3 * (float)std::pow(s, 2) * (p1 - p0) + 6 * t * s * (p2 - p1) +
           3 * (float)std::pow(t, 2) * (p3 - p2);
}

/**
 * @brief Measures the separation of the curve endpoints.
 * @return Computed float.
 */
float CurveBezier::Gap() const {
    auto a = glm::distance(points_[0], points_[1]);
    auto b = glm::distance(points_[1], points_[2]);
    auto c = glm::distance(points_[2], points_[3]);
    return std::max(std::max(a, b), c);
}

/**
 * @brief Divides the geometry at the specified location.
 * @param a First operand.
 * @param b Second operand.
 */
void CurveBezier::Split(CurveBezier& a, CurveBezier& b) const {
    const auto& p0 = points_[0];
    const auto& p1 = points_[1];
    const auto& p2 = points_[2];
    const auto& p3 = points_[3];

    /*
     * Interpolating P0 minus p1.
     */
    auto pA = (p0 + p1) / 2.0f;

    /*
     * Interpolating P1-P2.
     */
    auto pB = (p1 + p2) / 2.0f;

    /*
     * Interpolating P2-P3.
     */
    auto pC = (p2 + p3) / 2.0f;

    /*
     * Interpolating PA-PB.
     */
    auto pab = (pA + pB) / 2.0f;

    /*
     * Interpolating PB-PC.
     */
    auto pbc = (pB + pC) / 2.0f;

    auto c = (pab + pbc) / 2.0f;

    /*
     * Construct the left curve.
     */
    a.points_[0] = p0;
    a.points_[1] = pA;
    a.points_[2] = pab;
    a.points_[3] = c;

    /*
     * Construct the right curve.
     */
    b.points_[0] = c;
    b.points_[1] = pbc;
    b.points_[2] = pC;
    b.points_[3] = p3;
}

}
