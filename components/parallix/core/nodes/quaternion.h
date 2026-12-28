/**
 * @file quaternion.h
 * @brief Represent an xyzw quaternion with a three-component imaginary part.
 */

#ifndef PARALLIX_CORE_NODES_QUATERNION_H
#define PARALLIX_CORE_NODES_QUATERNION_H

#include "matrix.h"

#include <utility>

namespace XOS::Parallix {

/**
 * @brief Represent an xyzw quaternion with a three-component imaginary part.
 */
struct Quaternion {
    /**
     * @brief Imaginary x, y and z components.
     */
    Vector3 xyz_;

    /**
     * @brief Real component.
     */
    Value w_;
};

/**
 * @brief Construct the identity rotation.
 * @return Unit quaternion with zero imaginary part.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Quaternion QuatIdentity();

/**
 * @brief Construct a rotation about a unit direction.
 * @param axis Unit axis.
 * @param angle Rotation angle in radians.
 * @return Quaternion in xyzw order.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Quaternion QuatFromAxisAngle(const Vector3& axis, Value angle);

/**
 * @brief Conjugate a quaternion.
 * @param rotation Source quaternion.
 * @return Inverse for unit inputs.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Quaternion QuatInverse(const Quaternion& rotation);

/**
 * @brief Multiply two quaternions using the Hamilton product.
 * @param a Left quaternion.
 * @param b Right quaternion.
 * @return Composite applying b first.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Quaternion operator*(const Quaternion& a, const Quaternion& b);

/**
 * @brief Apply intrinsic yaw, pitch and roll as a ZYX product.
 * @param roll X angle in radians.
 * @param pitch Y angle in radians.
 * @param yaw Z angle in radians.
 * @return Unit rotation quaternion.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Quaternion QuatRpy(Value roll, Value pitch, Value yaw);

/**
 * @brief Rotate a vector by a unit quaternion.
 * @param rotation Unit quaternion.
 * @param point Vector in the source frame.
 * @return Rotated vector.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Vector3 QuatRotate(const Quaternion& rotation, const Vector3& point);

/**
 * @brief Undo a unit quaternion rotation.
 * @param rotation Unit quaternion.
 * @param point Vector in the destination frame.
 * @return Vector in the source frame.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Vector3 QuatRotateInv(const Quaternion& rotation, const Vector3& point);

/**
 * @brief Rotate basis directions to construct a matrix.
 * @param rotation Unit quaternion.
 * @return Orthogonal matrix for a unit quaternion.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Matrix3 QuatToMatrix(const Quaternion& rotation);

/**
 * @brief Compute the quaternion inner product.
 * @param a First quaternion.
 * @param b Second quaternion.
 * @return Four-component dot product.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Dot(const Quaternion& a, const Quaternion& b);

/**
 * @brief Normalize a quaternion without dividing by zero.
 * @param rotation Input quaternion.
 * @return Unit quaternion or identity for a zero norm.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Quaternion Normalize(const Quaternion& rotation);

/**
 * @brief Interpolate by scaling the shortest relative rotation.
 * @param a First rotation.
 * @param b Second rotation.
 * @param t Fraction along the arc, allowing extrapolation.
 * @return Product of the first rotation and the scaled increment.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Quaternion QuatSlerp(const Quaternion& a, const Quaternion& b, Value t);

/**
 * @brief Axis followed by angle in radians, suitable for structured binding.
 */
using AxisAngle = std::pair<Vector3, Value>;

/**
 * @brief Recover a unit quaternion using the trace or the largest diagonal element.
 * @param m Row-major rotation matrix.
 * @return Normalized rotation in Warp sign convention.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Quaternion QuatFromMatrix(const Matrix3& m);

/**
 * @brief Extract the shortest rotation as axis and angle.
 * @param q Source quaternion in xyzw order.
 * @return Axis followed by angle in radians. The identity has a zero axis.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] AxisAngle QuatToAxisAngle(const Quaternion& q);

/**
 * @brief Write both axis-angle results to local node handles.
 * @param q Source quaternion.
 * @param axis Destination for the signed direction.
 * @param angle Destination for the angle in radians.
 * @throws std::logic_error For invalid operand types or scope.
 */
void QuatToAxisAngle(const Quaternion& q, Vector3& axis, Value& angle);

/**
 * @brief Project a rotation onto a unit twist axis.
 * @param axis Unit twist axis.
 * @param q Source quaternion in xyzw order.
 * @return Normalized twist, or identity if the projection vanishes.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Quaternion QuatTwist(const Vector3& axis, const Quaternion& q);

/**
 * @brief Measure unsigned twist without changing the quaternion hemisphere.
 * @param axis Unit twist axis.
 * @param q Source quaternion in xyzw order.
 * @return Angle in radians between zero and two pi.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value QuatTwistAngle(const Vector3& axis, const Quaternion& q);

/**
 * @brief Measure twist retaining the projected direction.
 * @param axis Unit twist axis.
 * @param q Source quaternion in xyzw order.
 * @return Signed rotation angle in radians.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value QuatTwistAngleSigned(const Vector3& axis, const Quaternion& q);

/**
 * @brief Recover roll, pitch and yaw for a ZYX product.
 * @param q Source quaternion in xyzw order.
 * @return XYZ components in radians.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Vector3 QuatToRpy(const Quaternion& q);

/**
 * @brief Compose Euler rotations about three axes indexed from zero to two.
 * @param angles Radians indexed by axis. A repeated axis reuses the same angle.
 * @param i First unsigned axis index.
 * @param j Middle unsigned axis distinct from both neighbors.
 * @param k Final unsigned axis index.
 * @return Product applying the first axis first.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Quaternion QuatFromEuler(const Vector3& angles, Value i, Value j, Value k);

/**
 * @brief Recover Euler angles using Warp axis indexing and singularity convention.
 * @param q Source quaternion in xyzw order.
 * @param i First unsigned axis index.
 * @param j Middle unsigned axis distinct from both neighbors.
 * @param k Final unsigned axis index.
 * @return Angles in XYZ slots. A repeated third axis uses the remaining slot.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Vector3 QuatToEuler(const Quaternion& q, Value i, Value j, Value k);

}  // namespace XOS::Parallix

#endif
