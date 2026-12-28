/**
 * @file linear.h
 * @brief Build immutable vector and matrix expressions from scalar graph handles.
 */

#ifndef PARALLIX_CORE_NODES_LINEAR_H
#define PARALLIX_CORE_NODES_LINEAR_H

#include "math.h"

#include <initializer_list>
#include <span>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Build a quaternion from its xyzw coordinates without normalization.
 * @param x First imaginary coordinate.
 * @param y Second imaginary coordinate.
 * @param z Third imaginary coordinate.
 * @param w Real coordinate.
 * @return Quaternion supporting Hamilton products, rotations and gradients.
 * @throws std::logic_error For mixed precisions or operands other than f16, f32 or f64.
 */
[[nodiscard]] Value Quat(Value x, Value y, Value z, Value w);

/**
 * @brief Build a quaternion from a three-vector and its real coordinate.
 * @param imaginary Three imaginary coordinates.
 * @param real Real coordinate.
 * @return Quaternion in xyzw order.
 * @throws std::logic_error For invalid operands or scope.
 */
[[nodiscard]] Value Quat(Value imaginary, Value real);

/**
 * @brief Combine a translation with a rotation.
 * @param translation Three-component position.
 * @param rotation Quaternion in xyzw order.
 * @return Transform supporting composition, inversion and gradients.
 * @throws std::logic_error For invalid operands or scope.
 */
[[nodiscard]] Value Pose(Value translation, Value rotation);

/**
 * @brief Apply a quaternion to a three-vector.
 * @param rotation Quaternion in xyzw order.
 * @param point Three-component vector.
 * @return Rotated vector.
 * @throws std::logic_error For invalid operands or scope.
 */
[[nodiscard]] Value Rotate(Value rotation, Value point);

/**
 * @brief Extract a rotation from a typed square matrix.
 * @param matrix Row-major 3x3 rotation or 4x4 affine matrix.
 * @return Normalized quaternion in the matrix precision.
 * @throws std::logic_error For invalid matrix dimensions, types or scope.
 */
[[nodiscard]] Value MatrixToQuat(Value matrix);

/**
 * @brief Apply a rigid transform or homogeneous matrix to a point without perspective division.
 * @param pose Transform created with Pose or a four-by-four matrix.
 * @param point Three-component vector.
 * @return Rotated and translated point.
 * @throws std::logic_error For invalid operands or scope.
 */
[[nodiscard]] Value TransformPoint(Value pose, Value point);

/**
 * @brief Apply only the linear part of a transform to a direction.
 * @param pose Rigid transform or a four-by-four matrix.
 * @param direction Three-vector of the same floating precision.
 * @return Transformed direction without translation.
 * @throws std::logic_error For unsupported shapes or incompatible operands.
 */
[[nodiscard]] Value TransformVector(Value pose, Value direction);

/**
 * @brief Record a Warp local translation write, keeping the source adjoint.
 * @param pose Original transform.
 * @param translation Replacement three-vector of the same precision.
 * @return Updated transform. Assign it back to the local handle to keep the write.
 * @throws std::logic_error For invalid operands or recording scope.
 */
[[nodiscard]] Value TransformSetTranslation(Value pose, Value translation);

/**
 * @brief Record a Warp local rotation write, keeping the source adjoint.
 * @param pose Original transform.
 * @param rotation Replacement quaternion of the same precision.
 * @return Updated transform with the supplied quaternion, without normalization.
 * @throws std::logic_error For invalid operands or recording scope.
 */
[[nodiscard]] Value TransformSetRotation(Value pose, Value rotation);

/**
 * @brief Make an immutable vector without a host-side device allocation.
 * @param values One or more same-type f32, binary16 or integer scalar handles copied in order.
 * @return Scoped vector handle.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Vec(std::span<const Value> values);

/**
 * @brief Make an immutable vector from a braced list.
 * @param values Nonempty components of one integer type, binary16 or f32.
 * @return Scoped vector handle.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Vec(std::initializer_list<Value> values);

/**
 * @brief Repeat a scalar node across a vector.
 * @param length Positive vector length.
 * @param fill Integer, binary16 or f32 scalar value.
 * @return Scoped vector handle.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Vec(std::size_t length, Value fill);

/**
 * @brief Construct a matrix with a fixed shape in row-major order.
 * @param rows Positive row count.
 * @param columns Positive column count.
 * @param values Exactly rows times columns homogeneous integer or floating nodes.
 * @return Scoped matrix handle.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Mat(std::size_t rows, std::size_t columns, std::span<const Value> values);

/**
 * @brief Construct a matrix directly from nested component lists.
 * @param rows Nonempty equal-width rows of homogeneous integer or floating handles.
 * @return Scoped matrix handle.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Mat(std::initializer_list<std::initializer_list<Value>> rows);

/**
 * @brief Stack vectors as matrix rows.
 * @param rows One or more equal-length vector handles.
 * @return Row-major matrix handle.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value MatrixFromRows(std::span<const Value> rows);

/**
 * @brief Stack vectors as matrix columns.
 * @param columns One or more equal-length vector handles.
 * @return Row-major matrix handle.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value MatrixFromColumns(std::span<const Value> columns);

/**
 * @brief Construct a square matrix with a unit diagonal.
 * @param width Positive side length.
 * @return Scoped f32 matrix.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Identity(std::size_t width);

/**
 * @brief Unpack scalar handles without reading device memory.
 * @param value Vector or matrix handle.
 * @return Owned list of component nodes in row-major order.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] std::vector<Value> Components(Value value);

/**
 * @brief Compute a dot product in component order.
 * @param a First vector or quaternion.
 * @param b Matching vector or quaternion.
 * @return Scalar dot product.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Dot(Value a, Value b);

/**
 * @brief Contract two equal-shape matrices in row-major order.
 * @param a First matrix.
 * @param b Second matrix.
 * @return Scalar sum of paired products.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value DDot(Value a, Value b);

/**
 * @brief Multiply corresponding components.
 * @param a Vector or matrix.
 * @param b Operand of the same shape.
 * @return Product with the original shape.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value CwMul(Value a, Value b);

/**
 * @brief Divide corresponding components.
 * @param a Vector or matrix.
 * @param b Divisor of the same shape.
 * @return Quotient with the original shape.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value CwDiv(Value a, Value b);

/**
 * @brief Form all pairwise products of two vectors.
 * @param a Vector specifying the rows.
 * @param b Vector specifying the columns.
 * @return Rectangular matrix of products.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Outer(Value a, Value b);

/**
 * @brief Exchange the two axes of a matrix.
 * @param matrix Source matrix.
 * @return Matrix with swapped dimensions.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Transpose(Value matrix);

/**
 * @brief Place the vector along the diagonal.
 * @param vector Vector of diagonal components.
 * @return Square matrix with zero off-diagonal entries.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Diag(Value vector);

/**
 * @brief Extract diagonal handles in row order.
 * @param matrix Square matrix.
 * @return Vector containing the diagonal.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value GetDiag(Value matrix);

/**
 * @brief Sum the diagonal entries in row order.
 * @param matrix Square matrix.
 * @return Scalar trace.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Trace(Value matrix);

/**
 * @brief Record the determinant of a small square matrix.
 * @param matrix Square matrix of order two through four.
 * @return Scalar determinant.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Determinant(Value matrix);

/**
 * @brief Invert a small matrix, unit quaternion or rigid transform.
 * @param matrix Square matrix of order two through four, quaternion or pose.
 * @return Inverse of the same kind or a zero matrix for a singular matrix.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Inverse(Value matrix);

/**
 * @brief Record the three-dimensional cross product.
 * @param a First three-component vector.
 * @param b Second three-component vector.
 * @return Oriented cross product.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Cross(Value a, Value b);

/**
 * @brief Build a skew-symmetric cross product matrix.
 * @param vector Three-component vector.
 * @return Three-by-three skew matrix.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Skew(Value vector);

/**
 * @brief Accumulate squared components.
 * @param vector Input vector or quaternion.
 * @return Squared Euclidean length.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value LengthSquared(Value vector);

/**
 * @brief Compute the Euclidean norm.
 * @param vector Input vector or quaternion.
 * @return Nonnegative scalar length.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Length(Value vector);

/**
 * @brief Normalize a vector or quaternion with a zero derivative at the origin.
 * @param vector Input vector or quaternion.
 * @return Unit result, falling back to a zero vector or identity quaternion.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Normalize(Value vector);

/**
 * @brief Sum absolute values in component order.
 * @param vector Input vector.
 * @return Scalar L1 norm.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value NormL1(Value vector);

/**
 * @brief Apply the Huber penalty to the vector length.
 * @param vector Input vector.
 * @param delta Scalar transition scale.
 * @return Scalar penalty.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value NormHuber(Value vector, Value delta);

/**
 * @brief Apply the Warp pseudo-Huber formula.
 * @param vector Input vector.
 * @param delta Scalar smoothing scale.
 * @return Smoothed norm.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value NormPseudoHuber(Value vector, Value delta);

/**
 * @brief Divide each component by the pseudo-Huber norm.
 * @param vector Input vector.
 * @param delta Scalar smoothing scale.
 * @return Smoothed vector.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value SmoothNormalize(Value vector, Value delta);

/**
 * @brief Reduce a vector to its first non-NaN minimum.
 * @param vector Input vector.
 * @return Minimum component or the first NaN if all components are NaN.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Min(Value vector);

/**
 * @brief Reduce a vector to its first non-NaN maximum.
 * @param vector Input vector.
 * @return Maximum component or the first NaN if all components are NaN.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value Max(Value vector);

/**
 * @brief Locate the first non-NaN minimum.
 * @param vector Input vector.
 * @return Unsigned component index, zero if all components are NaN.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value ArgMin(Value vector);

/**
 * @brief Locate the first non-NaN maximum.
 * @param vector Input vector.
 * @return Unsigned component index, zero if all components are NaN.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
[[nodiscard]] Value ArgMax(Value vector);

/**
 * @brief Concatenate angular and linear coordinates without changing precision.
 * @param top Three angular velocity or torque components.
 * @param bottom Three linear velocity or force components.
 * @return Six-vector with the angular part first.
 * @throws std::logic_error For invalid, non-floating or mixed operands.
 */
[[nodiscard]] Value Spatial(Value top, Value bottom);

/**
 * @brief Extract the angular or torque coordinates.
 * @param value Floating six-vector.
 * @return First three components.
 * @throws std::logic_error For an invalid six-vector or scope.
 */
[[nodiscard]] Value SpatialTop(Value value);

/**
 * @brief Extract the linear or force coordinates.
 * @param value Floating six-vector.
 * @return Last three components.
 * @throws std::logic_error For an invalid six-vector or scope.
 */
[[nodiscard]] Value SpatialBottom(Value value);

/**
 * @brief Pair two floating six-vectors in component order.
 * @param a First spatial vector.
 * @param b Second spatial vector.
 * @return Scalar inner product.
 * @throws std::logic_error For invalid inputs or a precision mismatch.
 */
[[nodiscard]] Value SpatialDot(Value a, Value b);

/**
 * @brief Form the Lie bracket of two twists.
 * @param a First twist.
 * @param b Second twist.
 * @return Angular and linear cross terms.
 * @throws std::logic_error For invalid inputs or a precision mismatch.
 */
[[nodiscard]] Value SpatialCross(Value a, Value b);

/**
 * @brief Compute the dual cross product of a twist with a wrench.
 * @param a Twist.
 * @param b Wrench.
 * @return Torque and force components.
 * @throws std::logic_error For invalid inputs or a precision mismatch.
 */
[[nodiscard]] Value SpatialCrossDual(Value a, Value b);

/**
 * @brief Evaluate point velocity from a rigid motion.
 * @param twist Angular and linear velocity.
 * @param offset Displacement from the reference origin.
 * @return Velocity at the offset.
 * @throws std::logic_error For invalid inputs or a precision mismatch.
 */
[[nodiscard]] Value VelocityAtPoint(Value twist, Value offset);

/**
 * @brief Change the frame of a twist.
 * @param pose Transform from source to destination.
 * @param twist Angular and linear velocity.
 * @return Rotated and translated twist.
 * @throws std::logic_error For invalid single-precision operands.
 */
[[nodiscard]] Value TransformTwist(Value pose, Value twist);

/**
 * @brief Change the frame of a wrench.
 * @param pose Transform from source to destination.
 * @param wrench Torque and force.
 * @return Rotated and translated wrench.
 * @throws std::logic_error For invalid single-precision operands.
 */
[[nodiscard]] Value TransformWrench(Value pose, Value wrench);

/**
 * @brief Place two three-by-three matrices into a six-by-six adjoint.
 * @param rotation Block shared by both diagonal positions.
 * @param coupling Lower-left block.
 * @return Matrix mapping twists between frames.
 * @throws std::logic_error For invalid inputs or a precision mismatch.
 */
[[nodiscard]] Value SpatialAdjoint(Value rotation, Value coupling);

}  // namespace XOS::Parallix

#endif
