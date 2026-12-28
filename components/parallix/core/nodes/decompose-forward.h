/**
 * @file decompose-forward.h
 * @brief Build primal factors independently of the joint reverse rules.
 */

#ifndef PARALLIX_CORE_NODES_DECOMPOSE_FORWARD_H
#define PARALLIX_CORE_NODES_DECOMPOSE_FORWARD_H

#include "decompose.h"

namespace XOS::Parallix::Detail {

/**
 * @brief Decompose a real 3 by 3 matrix with three Givens rotations.
 * @param matrix Row-major floating input.
 * @return Q and R such that Q R approximates the input. The final diagonal may be negative.
 * @throws std::logic_error For invalid graph operands.
 */
[[nodiscard]] QrFactors ForwardQr3(const Matrix3& matrix);

/**
 * @brief Compute the eigensystem of a real symmetric 3 by 3 matrix.
 * @param matrix Symmetric row-major floating input.
 * @return Eigenvectors as columns and corresponding unsorted eigenvalues.
 * @throws std::logic_error For invalid graph operands.
 */
[[nodiscard]] EigenFactors ForwardEig3(const Matrix3& matrix);

/**
 * @brief Compute the singular value decomposition of a real 2 by 2 matrix.
 * @param matrix Row-major floating input.
 * @return U, two nonnegative singular values in descending order, and V.
 * @throws std::logic_error For invalid graph operands.
 */
[[nodiscard]] Svd2Factors ForwardSvd2(const Matrix2& matrix);

/**
 * @brief Compute a signed singular value decomposition of a real 3 by 3 matrix.
 * @param matrix Row-major floating input.
 * @return U, signed singular values in descending magnitude, and V, with A approximately U diag(s)
 * V transpose.
 * @throws std::logic_error For invalid graph operands.
 */
[[nodiscard]] Svd3Factors ForwardSvd3(const Matrix3& matrix);

}  // namespace XOS::Parallix::Detail

#endif
