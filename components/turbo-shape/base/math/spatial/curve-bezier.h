/**
 * @file curve-bezier.h
 * @brief Curve bezier for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_CURVE_BEZIER_H
#define TS_BASE_MATH_SPATIAL_CURVE_BEZIER_H

#include "base/require.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"

namespace XOS::TS::Math3D {

/**
 * @brief Curve bezier for geometry.
 */
class CurveBezier {
    friend class CurveTessellate;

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
    const std::array<glm::vec3, 4>& Points() const;

    /**
     * @brief Retrieves the first control point.
     * @return Initial control point in curve order.
     */
    glm::vec3 Start() const;

    /**
     * @brief Computes the center of the geometry.
     * @return Position in model coordinates.
     */
    glm::vec3 Center() const;

    /**
     * @brief Retrieves the final control point.
     * @return Final control point in curve order.
     */
    glm::vec3 End() const;

    /**
     * @brief Stores the supplied curve bezier value.
     * @param p0 First point.
     * @param p1 Second point.
     * @param p2 Third point.
     * @param p3 Fourth point.
     */
    void Set(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3);

    /**
     * @brief Interpolates between the supplied values.
     * @param t Interpolation or ray parameter.
     * @return Computed position in the target coordinate frame.
     */
    glm::vec3 Interpolate(float t = 0) const;

    /**
     * @brief Computes the tangent at the supplied curve parameter.
     * @param t Interpolation or ray parameter.
     * @return Tangential.
     */
    glm::vec3 Tangential(float t = 0) const;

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

    /**
     * @brief Retrieves the p0 of the curve bezier.
     * @return Borrowed p0 reference, valid while the underlying storage is unchanged.
     */
    const glm::vec3& P0() const {
        return points_[0];
    }

    /**
     * @brief Retrieves the p1 of the curve bezier.
     * @return Borrowed p1 reference, valid while the underlying storage is unchanged.
     */
    const glm::vec3& P1() const {
        return points_[1];
    }

    /**
     * @brief Retrieves the p2 of the curve bezier.
     * @return Borrowed p2 reference, valid while the underlying storage is unchanged.
     */
    const glm::vec3& P2() const {
        return points_[2];
    }

    /**
     * @brief Retrieves the p3 of the curve bezier.
     * @return Borrowed p3 reference, valid while the underlying storage is unchanged.
     */
    const glm::vec3& P3() const {
        return points_[3];
    }

private:

    /**
     * @brief Point coordinates in model space.
     */
    std::array<glm::vec3, 4> points_;
};

}

#endif
