/**
 * @file matrix.h
 * @brief Internal GLM matrix type shared by frame planning and backend uploads.
 */

#ifndef NXR_RENDER_CORE_MATRIX_H
#define NXR_RENDER_CORE_MATRIX_H

#include <glm/mat4x4.hpp>

#include <cstddef>
#include <cstring>

namespace XOS::Nerion::Detail {

/**
 * @brief Column-major 4x4 transform shared by scene math and shader uploads.
 */
using Matrix = glm::mat4;
static_assert(sizeof(Matrix::col_type) == 4 * sizeof(float));

/**
 * @brief Size of the three complete basis columns before the homogeneous origin column.
 */
inline constexpr std::size_t kMatrixBasisBytes = 3 * sizeof(Matrix::col_type);

/**
 * @brief Compare affine basis columns while allowing the origins to differ.
 * @param first First model matrix.
 * @param second Second model matrix.
 * @return True when the three basis columns have identical stored bits.
 */
[[nodiscard]] inline bool SameMatrixBasis(const Matrix& first, const Matrix& second) noexcept {
    return std::memcmp(&first, &second, kMatrixBasisBytes) == 0;
}

/**
 * @brief Evaluate one column of a matrix product with the full product's accumulation order.
 * @param parent Left matrix in the product.
 * @param column One column of the right matrix.
 * @return Transformed column, including the homogeneous component.
 */
[[nodiscard]] inline glm::vec4 TransformMatrixColumn(
    const Matrix&    parent,
    const glm::vec4& column) noexcept {
    if constexpr (alignof(glm::vec4) == alignof(float)) {
        // The packed GLM matrix-vector operator groups the middle terms differently.
        auto result = parent[0] * column.x;
        result += parent[1] * column.y;
        result += parent[2] * column.z;
        result += parent[3] * column.w;
        return result;
    } else {
        // An externally configured aligned GLM build can use a fused matrix product.
        const glm::vec4 zero{0};
        return (parent * Matrix{zero, zero, zero, column})[3];
    }
}

}  // namespace XOS::Nerion::Detail
#endif
