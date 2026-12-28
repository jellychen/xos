/**
 * @file vector.h
 * @brief Compose three-dimensional vector operations from graph handles.
 */

#ifndef PARALLIX_CORE_NODES_VECTOR_H
#define PARALLIX_CORE_NODES_VECTOR_H

#include "math.h"

namespace XOS::Parallix {

/**
 * @brief Group three graph values. Supported arithmetic retains the component precision.
 */
struct Vector3 {
    /**
     * @brief First scalar component.
     */
    Value x_;

    /**
     * @brief Second scalar component.
     */
    Value y_;

    /**
     * @brief Third scalar component.
     */
    Value z_;
};

/**
 * @brief Read three consecutive columns from a two-dimensional input.
 * @param array Read-only float matrix.
 * @param row Unsigned row index.
 * @param column First column, leaving room for two more indices.
 * @return Three scalar expressions, with zero for missing elements.
 * @throws std::logic_error For invalid operands or recording scope.
 */
[[nodiscard]] Vector3 LoadVector3(Value array, Value row, std::uint32_t column = 0);

/**
 * @brief Group three matching f16, f32 or f64 scalars without imposing a storage layout.
 * @param x First scalar.
 * @param y Second scalar.
 * @param z Third scalar.
 * @return A checked vector of three handles.
 * @throws std::logic_error For invalid scalar handles.
 */
[[nodiscard]] Vector3 MakeVector(Value x, Value y, Value z);

/**
 * @brief Add corresponding components.
 * @param left Left vector.
 * @param right Right vector.
 * @return Component sums.
 * @throws std::logic_error For invalid scalar handles.
 */
[[nodiscard]] Vector3 operator+(const Vector3& left, const Vector3& right);

/**
 * @brief Subtract corresponding components.
 * @param left Left vector.
 * @param right Right vector.
 * @return Component differences.
 * @throws std::logic_error For invalid scalar handles.
 */
[[nodiscard]] Vector3 operator-(const Vector3& left, const Vector3& right);

/**
 * @brief Scale each vector component.
 * @param vector Source vector.
 * @param scale Shared scalar factor.
 * @return Scaled vector.
 * @throws std::logic_error For invalid scalar handles.
 */
[[nodiscard]] Vector3 operator*(const Vector3& vector, Value scale);

/**
 * @brief Compute a three-component dot product.
 * @param left Left vector.
 * @param right Right vector.
 * @return Sum of componentwise products.
 * @throws std::logic_error For invalid scalar handles.
 */
[[nodiscard]] Value Dot(const Vector3& left, const Vector3& right);

/**
 * @brief Compute Euclidean length.
 * @param vector Source vector.
 * @return Nonnegative scalar length.
 * @throws std::logic_error For invalid scalar handles.
 */
[[nodiscard]] Value Length(const Vector3& vector);

/**
 * @brief Compute the right-handed cross product.
 * @param left Left vector.
 * @param right Right vector.
 * @return Perpendicular vector or zero.
 * @throws std::logic_error For invalid scalar handles.
 */
[[nodiscard]] Vector3 Cross(const Vector3& left, const Vector3& right);

/**
 * @brief Normalize a vector using a safe divisor for zero length.
 * @param vector Source vector.
 * @return Unit direction or zero.
 * @throws std::logic_error For invalid scalar handles.
 */
[[nodiscard]] Vector3 Normalize(const Vector3& vector);

/**
 * @brief Multiply corresponding vector components.
 * @param a Input vector.
 * @param b Second input vector.
 * @return Recorded vector.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Vector3 CwMul(const Vector3& a, const Vector3& b);

/**
 * @brief Divide corresponding vector components.
 * @param a Input vector.
 * @param b Second input vector.
 * @return Recorded vector.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Vector3 CwDiv(const Vector3& a, const Vector3& b);

/**
 * @brief Compute squared Euclidean length.
 * @param a Input vector.
 * @return Recorded scalar.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value LengthSquared(const Vector3& a);

/**
 * @brief Sum absolute components.
 * @param a Input vector.
 * @return Recorded scalar.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value NormL1(const Vector3& a);

/**
 * @brief Use quadratic loss near zero and linear loss beyond the threshold.
 * @param a Input vector.
 * @param delta Positive smoothing threshold.
 * @return Recorded scalar.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value NormHuber(const Vector3& a, Value delta);

/**
 * @brief Evaluate the smooth magnitude with Warp scaling.
 * @param a Input vector.
 * @param delta Positive smoothing threshold.
 * @return Recorded scalar.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value NormPseudoHuber(const Vector3& a, Value delta);

/**
 * @brief Scale by the reciprocal smooth magnitude.
 * @param a Input vector.
 * @param delta Positive smoothing threshold.
 * @return Recorded vector.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Vector3 SmoothNormalize(const Vector3& a, Value delta);

/**
 * @brief Return the first minimum index, skipping NaNs.
 * @param v Input components.
 * @return Recorded graph result.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
[[nodiscard]] Value ArgMin(const Vector3& v);

/**
 * @brief Return the first maximum index, skipping NaNs.
 * @param v Input components.
 * @return Recorded graph result.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
[[nodiscard]] Value ArgMax(const Vector3& v);

}  // namespace XOS::Parallix

#endif
