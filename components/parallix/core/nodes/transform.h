/**
 * @file transform.h
 * @brief Group a translation and a unit rotation into a rigid transform.
 */

#ifndef PARALLIX_CORE_NODES_TRANSFORM_H
#define PARALLIX_CORE_NODES_TRANSFORM_H

#include "quaternion.h"

#include <array>
#include <tuple>

namespace XOS::Parallix {

/**
 * @brief Group a translation and a unit rotation into a rigid transform.
 */
struct Transform {
    /**
     * @brief Translation in the destination frame.
     */
    Vector3 translation_;

    /**
     * @brief Unit rotation into the destination frame.
     */
    Quaternion rotation_;
};

/**
 * @brief Create the identity rigid transform.
 * @return Zero translation with unit rotation.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Transform TransformIdentity();

/**
 * @brief Rotate and translate a point.
 * @param pose Rigid transform.
 * @param point Local position.
 * @return Position in the destination frame.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Vector3 TransformPoint(const Transform& pose, const Vector3& point);

/**
 * @brief Apply rotation to a free direction.
 * @param pose Rigid transform.
 * @param direction Local direction.
 * @return Direction in the destination frame.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Vector3 TransformVector(const Transform& pose, const Vector3& direction);

/**
 * @brief Reverse a rigid transform.
 * @param pose Transform with a unit quaternion.
 * @return Inverse translation and rotation.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Transform TransformInverse(const Transform& pose);

/**
 * @brief Compose rigid transforms.
 * @param a Left transform.
 * @param b Right transform.
 * @return Composite applying b first.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Transform operator*(const Transform& a, const Transform& b);

/**
 * @brief A row-major four by four matrix of graph operands.
 */
using Matrix4 = std::array<std::array<Value, 4>, 4>;

/**
 * @brief Position, rotation and axis lengths returned by affine decomposition.
 */
using AffineParts = std::tuple<Vector3, Quaternion, Vector3>;

/**
 * @brief Compose scale, rotation and translation in that application order.
 * @param position Translation column.
 * @param rotation Unit rotation.
 * @param scale Per-axis scale.
 * @return Homogeneous matrix with a final row of zero, zero, zero, one.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Matrix4
TransformCompose(const Vector3& position, const Quaternion& rotation, const Vector3& scale);

/**
 * @brief Convert a rigid transform to a homogeneous matrix.
 * @param pose Source rigid transform.
 * @return Homogeneous matrix in row order.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Matrix4 TransformToMatrix(const Transform& pose);

/**
 * @brief Read the rigid transform without removing scale.
 * @param m Row-major affine matrix.
 * @return Translation and normalized quaternion.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Transform TransformFromMatrix(const Matrix4& m);

/**
 * @brief Separate translation, rotation and unsigned scale using column norms.
 * @param m Row-major affine matrix.
 * @return Translation, unit rotation and scale in Warp order.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] AffineParts TransformDecompose(const Matrix4& m);

/**
 * @brief Replace the rotation in an immutable graph value.
 * @param pose Source rigid transform.
 * @param rotation New orientation.
 * @return Updated transform retaining its translation.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Transform TransformSetRotation(const Transform& pose, const Quaternion& rotation);

/**
 * @brief Replace the translation in an immutable graph value.
 * @param pose Source rigid transform.
 * @param translation New offset.
 * @return Updated transform retaining its orientation.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Transform TransformSetTranslation(const Transform& pose, const Vector3& translation);

}  // namespace XOS::Parallix

#endif
