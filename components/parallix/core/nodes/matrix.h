/**
 * @file matrix.h
 * @brief Represent a 3 by 3 f32 matrix with row vectors.
 */

#ifndef PARALLIX_CORE_NODES_MATRIX_H
#define PARALLIX_CORE_NODES_MATRIX_H

#include "vector.h"

namespace XOS::Parallix {

/**
 * @brief Represent a 3 by 3 f32 matrix with row vectors.
 */
struct Matrix3 {
    /**
     * @brief First row.
     */
    Vector3 x_;

    /**
     * @brief Second row.
     */
    Vector3 y_;

    /**
     * @brief Third row.
     */
    Vector3 z_;
};

/**
 * @brief Create the three-dimensional identity.
 * @return Unit diagonal matrix.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Matrix3 Identity3();

/**
 * @brief Exchange rows and columns.
 * @param a Source matrix.
 * @return Transposed matrix.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Matrix3 Transpose(const Matrix3& a);

/**
 * @brief Build a matrix from column vectors.
 * @param x First column.
 * @param y Second column.
 * @param z Third column.
 * @return Matrix in row layout.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Matrix3 MatrixFromColumns(const Vector3& x, const Vector3& y, const Vector3& z);

/**
 * @brief Set the diagonal and zero all other entries.
 * @param diagonal Diagonal entries.
 * @return Diagonal matrix.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Matrix3 Diag(const Vector3& diagonal);

/**
 * @brief Extract the main diagonal.
 * @param a Source matrix.
 * @return Three diagonal entries.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Vector3 GetDiag(const Matrix3& a);

/**
 * @brief Compute the matrix trace.
 * @param a Source matrix.
 * @return Sum of diagonal entries.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Trace(const Matrix3& a);

/**
 * @brief Compute the scalar triple product of the rows.
 * @param a Source matrix.
 * @return Signed volume scale.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Determinant(const Matrix3& a);

/**
 * @brief Invert a matrix with a guarded reciprocal determinant.
 * @param a Source matrix.
 * @return Inverse or zero for a singular matrix.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Matrix3 Inverse(const Matrix3& a);

/**
 * @brief Compute the outer product.
 * @param a Column factor.
 * @param b Row factor.
 * @return Matrix with entries a[i] times b[j].
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Matrix3 Outer(const Vector3& a, const Vector3& b);

/**
 * @brief Form the cross-product matrix.
 * @param a Left cross-product operand.
 * @return Matrix whose action on b equals Cross(a,b).
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Matrix3 Skew(const Vector3& a);

/**
 * @brief Apply a matrix to a column vector.
 * @param a Matrix.
 * @param b Column vector.
 * @return Transformed column.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Vector3 operator*(const Matrix3& a, const Vector3& b);

/**
 * @brief Compose two linear transforms.
 * @param a Left matrix.
 * @param b Right matrix.
 * @return Product applying b first.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Matrix3 operator*(const Matrix3& a, const Matrix3& b);

/**
 * @brief Compute a Frobenius inner product.
 * @param a First matrix.
 * @param b Second matrix.
 * @return Sum of all pairwise component products.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value DDot(const Matrix3& a, const Matrix3& b);

}  // namespace XOS::Parallix

#endif
