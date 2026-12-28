/**
 * @file decompose.h
 * @brief Record small matrix decompositions with one input per logical thread.
 */

#ifndef PARALLIX_CORE_NODES_DECOMPOSE_H
#define PARALLIX_CORE_NODES_DECOMPOSE_H

#include "matrix.h"
#include "vector2.h"

#include <array>
#include <tuple>

namespace XOS::Parallix {

/**
 * @brief Row-major two by two matrix of scalar handles.
 */
using Matrix2 = std::array<std::array<Value, 2>, 2>;

/**
 * @brief Orthogonal and triangular factors.
 */
using QrFactors = std::pair<Matrix3, Matrix3>;

/**
 * @brief Eigenvector columns and matching eigenvalues.
 */
using EigenFactors = std::pair<Matrix3, Vector3>;

/**
 * @brief Left basis, singular values and right basis in two dimensions.
 */
using Svd2Factors = std::tuple<Matrix2, Vector2, Matrix2>;

/**
 * @brief Left rotation, signed singular values and right rotation in three dimensions.
 */
using Svd3Factors = std::tuple<Matrix3, Vector3, Matrix3>;

/**
 * @brief Decompose a real 3 by 3 matrix with three Givens rotations.
 * @param matrix Row-major floating input.
 * @return Q and R such that Q R approximates the input. The final diagonal may be negative.
 * @throws std::logic_error For invalid graph operands.
 */
[[nodiscard]] QrFactors Qr3(const Matrix3& matrix);

/**
 * @brief Compute the eigensystem of a real symmetric 3 by 3 matrix.
 * @param matrix Symmetric row-major floating input.
 * @return Eigenvectors as columns and corresponding unsorted eigenvalues.
 * @throws std::logic_error For invalid graph operands.
 */
[[nodiscard]] EigenFactors Eig3(const Matrix3& matrix);

/**
 * @brief Compute a signed singular value decomposition of a real 3 by 3 matrix.
 * @param matrix Row-major floating input.
 * @return U, signed singular values in descending magnitude, and V, with A approximately U diag(s)
 * V transpose.
 * @throws std::logic_error For invalid graph operands.
 */
[[nodiscard]] Svd3Factors Svd3(const Matrix3& matrix);

/**
 * @brief Compute the singular value decomposition of a real 2 by 2 matrix.
 * @param matrix Row-major floating input.
 * @return U, two nonnegative singular values in descending order, and V.
 * @throws std::logic_error For invalid graph operands.
 */
[[nodiscard]] Svd2Factors Svd2(const Matrix2& matrix);

/**
 * @brief Factor a typed square matrix into orthogonal and triangular factors.
 * @param a Three by three floating matrix.
 * @return Q and R in the input precision.
 * @throws std::logic_error For invalid operands or scope.
 */
[[nodiscard]] std::pair<Value, Value> Qr3(Value a);

/**
 * @brief Write Qr3 factors to distinct graph handles.
 * @param a Input matrix.
 * @param q Orthogonal basis.
 * @param r Triangular factor.
 * @throws std::logic_error For invalid operands or scope.
 */
void Qr3(Value a, Value& q, Value& r);

/**
 * @brief Diagonalize a typed symmetric matrix.
 * @param a Three by three floating matrix.
 * @return Matrix of eigenvectors and vector of eigenvalues.
 * @throws std::logic_error For invalid operands or scope.
 */
[[nodiscard]] std::pair<Value, Value> Eig3(Value a);

/**
 * @brief Write Eig3 factors to distinct graph handles.
 * @param a Input matrix.
 * @param q Orthogonal basis.
 * @param d Eigenvalues.
 * @throws std::logic_error For invalid operands or scope.
 */
void Eig3(Value a, Value& q, Value& d);

/**
 * @brief Compute a typed planar SVD with full single precision work for half inputs.
 * @param a Two by two floating matrix.
 * @return Left basis, singular values and right basis.
 * @throws std::logic_error For invalid operands or scope.
 */
[[nodiscard]] std::tuple<Value, Value, Value> Svd2(Value a);

/**
 * @brief Write Svd2 factors to distinct graph handles.
 * @param a Input matrix.
 * @param u Left basis.
 * @param sigma Singular values.
 * @param v Right basis.
 * @throws std::logic_error For invalid operands or scope.
 */
void Svd2(Value a, Value& u, Value& sigma, Value& v);

/**
 * @brief Compute a typed signed spatial SVD.
 * @param a Three by three floating matrix.
 * @return Left basis, signed singular values and right basis.
 * @throws std::logic_error For invalid operands or scope.
 */
[[nodiscard]] std::tuple<Value, Value, Value> Svd3(Value a);

/**
 * @brief Write Svd3 factors to distinct graph handles.
 * @param a Input matrix.
 * @param u Left basis.
 * @param sigma Singular values.
 * @param v Right basis.
 * @throws std::logic_error For invalid operands or scope.
 */
void Svd3(Value a, Value& u, Value& sigma, Value& v);

}  // namespace XOS::Parallix

#endif
