/**
 * @file curve-bezier.h
 * @brief Curve bezier for geometry primitives.
 */

#ifndef TS_BASE_MATH_CURVE_BEZIER_H
#define TS_BASE_MATH_CURVE_BEZIER_H

#include "base/require.h"
#include "scalar.h"
#include "vector.h"

namespace XOS::TS::Math {

/**
 * @brief Curve bezier for geometry.
 */
class CurveBezier {
public:

    /**
     * @brief Initializes the curve bezier with its default state.
     */
    CurveBezier() = default;

    /**
     * @brief Checks whether the curve bezier contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Provides the ordered control points.
     * @return Borrowed points reference, valid while the underlying storage is unchanged.
     */
    const std::array<glm::vec2, 4>& Points() const;

    /**
     * @brief Retrieves the first control point.
     * @return Initial control point in curve order.
     */
    glm::vec2 Start() const;

    /**
     * @brief Computes the center of the geometry.
     * @return Position in model coordinates.
     */
    glm::vec2 Center() const;

    /**
     * @brief Retrieves the final control point.
     * @return Final control point in curve order.
     */
    glm::vec2 End() const;

    /**
     * @brief Stores the supplied curve bezier value.
     * @param p0 First point.
     * @param p1 Second point.
     * @param p2 Third point.
     * @param p3 Fourth point.
     */
    void Set(const glm::vec2& p0, const glm::vec2& p1, const glm::vec2& p2, const glm::vec2& p3);

    /**
     * @brief Interpolates between the supplied values.
     * @param t Interpolation or ray parameter.
     * @return Computed position in the target coordinate frame.
     */
    glm::vec2 Interpolate(float t = 0) const;

    /**
     * @brief Computes the tangent at the supplied curve parameter.
     * @param t Interpolation or ray parameter.
     * @return Tangential.
     */
    glm::vec2 Tangential(float t = 0) const;

    /**
     * @brief Measures the separation of the curve endpoints.
     * @return Computed float.
     */
    float Gap() const;

    /**
     * @brief Divides the geometry at the specified location.
     * @param a First operand.
     * @param b Second operand.
     */
    void Split(CurveBezier& a, CurveBezier& b) const;

private:

    /**
     * @brief Point coordinates in model space.
     */
    std::array<glm::vec2, 4> points_;
};

}

#endif
