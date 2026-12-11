/**
 * @file glm-transform.h
 * @brief GLM interoperability for the CPU renderer's planar matrices.
 */

#ifndef XOS_PICASSO_GEOMETRY_GLM_TRANSFORM_H
#define XOS_PICASSO_GEOMETRY_GLM_TRANSFORM_H

#include "affine.h"

#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>

#include <cmath>

namespace XOS::Picasso {

/**
 * @brief Converts a column-major GLM transform acting on (x, y, 1).
 * @tparam Scalar Floating-point scalar type.
 * @tparam Qualifier GLM matrix precision and alignment.
 * @param matrix Matrix mapping planar homogeneous coordinates.
 * @return Affine map, or no value for projective or nonfinite input.
 */
template <typename Scalar, glm::qualifier Qualifier>
[[nodiscard]] std::optional<Affine> FromGlm(
    const glm::mat<3, 3, Scalar, Qualifier>& matrix) noexcept {
    /*
     * A constant homogeneous coordinate can be divided out once. A coordinate
     * that changes with x or y would require projective rasterization.
     */
    const double w = matrix[2][2];
    if (matrix[0][2] != 0 || matrix[1][2] != 0 || w == 0 || !std::isfinite(w)) {
        return std::nullopt;
    }
    const Affine result{
        matrix[0][0] / w,
        matrix[0][1] / w,
        matrix[1][0] / w,
        matrix[1][1] / w,
        matrix[2][0] / w,
        matrix[2][1] / w,
    };
    if (!std::isfinite(result.xx_) || !std::isfinite(result.yx_) || !std::isfinite(result.xy_) ||
        !std::isfinite(result.yy_) || !std::isfinite(result.tx_) || !std::isfinite(result.ty_)) {
        return std::nullopt;
    }
    return result;
}

/**
 * @brief Extracts the XY mapping of a GLM transform acting on the z = 0 plane.
 * @tparam Scalar Floating-point scalar type.
 * @tparam Qualifier GLM matrix precision and alignment.
 * @param matrix Column-major homogeneous transform.
 * @return Affine XY mapping, or no value if the resulting division depends on x or y.
 */
template <typename Scalar, glm::qualifier Qualifier>
[[nodiscard]] std::optional<Affine> FromGlm(
    const glm::mat<4, 4, Scalar, Qualifier>& matrix) noexcept {
    /*
     * With input z = 0, only the first, second, and translation columns can
     * contribute to the XY and homogeneous rows.
     */
    return FromGlm(glm::dmat3{
        {matrix[0][0], matrix[0][1], matrix[0][3]},
        {matrix[1][0], matrix[1][1], matrix[1][3]},
        {matrix[3][0], matrix[3][1], matrix[3][3]},
    });
}

/**
 * @brief Exports a planar transform to GLM for reuse and composition.
 * @param transform Source affine transform.
 * @return Column-major GLM matrix.
 */
[[nodiscard]] inline glm::dmat3 ToGlm(const Affine& transform) noexcept {
    return {
        {transform.xx_, transform.yx_, 0},
        {transform.xy_, transform.yy_, 0},
        {transform.tx_, transform.ty_, 1},
    };
}

}

#endif
