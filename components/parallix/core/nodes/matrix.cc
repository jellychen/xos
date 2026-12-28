/**
 * @file matrix.cc
 * @brief Represent a 3 by 3 f32 matrix with row vectors.
 */

#include "matrix.h"

namespace XOS::Parallix {

/**
 * @brief Create the three-dimensional identity.
 * @return Unit diagonal matrix.
 * @throws std::logic_error For invalid operand types or scope.
 */
Matrix3 Identity3() {
    const auto zero = Constant(0);
    const auto one  = Constant(1);
    return {
        { one, zero, zero},
        {zero,  one, zero},
        {zero, zero,  one}
    };
}

/**
 * @brief Exchange rows and columns.
 * @param a Source matrix.
 * @return Transposed matrix.
 * @throws std::logic_error For invalid operand types or scope.
 */
Matrix3 Transpose(const Matrix3& a) {
    return {
        {a.x_.x_, a.y_.x_, a.z_.x_},
        {a.x_.y_, a.y_.y_, a.z_.y_},
        {a.x_.z_, a.y_.z_, a.z_.z_}
    };
}

/**
 * @brief Build a matrix from column vectors.
 * @param x First column.
 * @param y Second column.
 * @param z Third column.
 * @return Matrix in row layout.
 * @throws std::logic_error For invalid operand types or scope.
 */
Matrix3 MatrixFromColumns(const Vector3& x, const Vector3& y, const Vector3& z) {
    return Transpose({x, y, z});
}

/**
 * @brief Set the diagonal and zero all other entries.
 * @param diagonal Diagonal entries.
 * @return Diagonal matrix.
 * @throws std::logic_error For invalid operand types or scope.
 */
Matrix3 Diag(const Vector3& diagonal) {
    const auto zero = Constant(0);
    return {
        {diagonal.x_,        zero,        zero},
        {       zero, diagonal.y_,        zero},
        {       zero,        zero, diagonal.z_}
    };
}

/**
 * @brief Extract the main diagonal.
 * @param a Source matrix.
 * @return Three diagonal entries.
 * @throws std::logic_error For invalid operand types or scope.
 */
Vector3 GetDiag(const Matrix3& a) {
    return {a.x_.x_, a.y_.y_, a.z_.z_};
}

/**
 * @brief Compute the matrix trace.
 * @param a Source matrix.
 * @return Sum of diagonal entries.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Trace(const Matrix3& a) {
    return a.x_.x_ + a.y_.y_ + a.z_.z_;
}

/**
 * @brief Compute the scalar triple product of the rows.
 * @param a Source matrix.
 * @return Signed volume scale.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Determinant(const Matrix3& a) {
    return Dot(a.x_, Cross(a.y_, a.z_));
}

/**
 * @brief Invert a matrix with a guarded reciprocal determinant.
 * @param a Source matrix.
 * @return Inverse or zero for a singular matrix.
 * @throws std::logic_error For invalid operand types or scope.
 */
Matrix3 Inverse(const Matrix3& a) {
    /*
     * Eager selection requires a finite denominator even on the singular branch.
     */
    const auto first = Cross(a.y_, a.z_);
    const auto det   = Dot(a.x_, first);
    const auto valid = 0.0f < Abs(det);
    const auto scale = Select(valid, 1.0f / Select(valid, det, Constant(1)), Constant(0));
    return MatrixFromColumns(first * scale, Cross(a.z_, a.x_) * scale, Cross(a.x_, a.y_) * scale);
}

/**
 * @brief Compute the outer product.
 * @param a Column factor.
 * @param b Row factor.
 * @return Matrix with entries a[i] times b[j].
 * @throws std::logic_error For invalid operand types or scope.
 */
Matrix3 Outer(const Vector3& a, const Vector3& b) {
    return {b * a.x_, b * a.y_, b * a.z_};
}

/**
 * @brief Form the cross-product matrix.
 * @param a Left cross-product operand.
 * @return Matrix whose action on b equals Cross(a,b).
 * @throws std::logic_error For invalid operand types or scope.
 */
Matrix3 Skew(const Vector3& a) {
    const auto zero = Constant(0);
    return {
        {                      zero, Detail::NativeNegate(a.z_),                       a.y_},
        {                      a.z_,                       zero, Detail::NativeNegate(a.x_)},
        {Detail::NativeNegate(a.y_),                       a.x_,                       zero}
    };
}

/**
 * @brief Apply a matrix to a column vector.
 * @param a Matrix.
 * @param b Column vector.
 * @return Transformed column.
 * @throws std::logic_error For invalid operand types or scope.
 */
Vector3 operator*(const Matrix3& a, const Vector3& b) {
    return {Dot(a.x_, b), Dot(a.y_, b), Dot(a.z_, b)};
}

/**
 * @brief Compose two linear transforms.
 * @param a Left matrix.
 * @param b Right matrix.
 * @return Product applying b first.
 * @throws std::logic_error For invalid operand types or scope.
 */
Matrix3 operator*(const Matrix3& a, const Matrix3& b) {
    const auto columns = Transpose(b);
    return MatrixFromColumns(a * columns.x_, a * columns.y_, a * columns.z_);
}

/**
 * @brief Compute a Frobenius inner product.
 * @param a First matrix.
 * @param b Second matrix.
 * @return Sum of all pairwise component products.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value DDot(const Matrix3& a, const Matrix3& b) {
    return Dot(a.x_, b.x_) + Dot(a.y_, b.y_) + Dot(a.z_, b.z_);
}

}  // namespace XOS::Parallix
