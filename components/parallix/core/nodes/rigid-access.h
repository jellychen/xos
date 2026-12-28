/**
 * @file rigid-access.h
 * @brief Share rigid aggregate checks and adapters with the linear dispatcher.
 */

#ifndef PARALLIX_CORE_NODES_RIGID_ACCESS_H
#define PARALLIX_CORE_NODES_RIGID_ACCESS_H

#include "linear-access.h"
#include "transform.h"

namespace XOS::Parallix::Detail {

/**
 * @brief Check for an aggregate with rigid-body arithmetic.
 * @param value Candidate graph value.
 * @return True for a quaternion or transform.
 * @throws std::logic_error Outside an active recording.
 */
[[nodiscard]] bool IsRigid(Value value);

/**
 * @brief Unpack a checked quaternion handle.
 * @param value Quaternion handle.
 * @return Four typed coordinates in xyzw order.
 * @throws std::logic_error For another type or recording.
 */
[[nodiscard]] Quaternion ReadQuat(Value value);

/**
 * @brief Unpack a checked transform handle.
 * @param value Transform handle.
 * @return Typed translation and rotation.
 * @throws std::logic_error For another type or recording.
 */
[[nodiscard]] Transform ReadPose(Value value);

/**
 * @brief Preserve quaternion arithmetic when packing a result.
 * @param q Typed rotation.
 * @return Scoped quaternion.
 * @throws std::logic_error For invalid coordinates.
 */
[[nodiscard]] Value PackQuat(const Quaternion& q);

/**
 * @brief Preserve transform arithmetic when packing a result.
 * @param pose Typed transform.
 * @return Scoped transform with seven components.
 * @throws std::logic_error For invalid coordinates.
 */
[[nodiscard]] Value PackPose(const Transform& pose);

/**
 * @brief Compute a quaternion norm with a zero derivative at the origin.
 * @param value Quaternion handle.
 * @return Euclidean length.
 * @throws std::logic_error For invalid coordinates or recording.
 */
[[nodiscard]] Value QuatLength(Value value);

/**
 * @brief Resolve overloaded rigid products and scalar factors.
 * @param op Binary multiplication or division.
 * @param args Operands in source order.
 * @return Typed product or quotient.
 * @throws std::logic_error For unsupported operand pairs.
 */
[[nodiscard]] Value RigidOp(Op op, std::span<const Value> args);

/**
 * @brief Resolve Warp constructors and named rigid operations before flat adapters.
 * @param name Warp operation name.
 * @param args Operands in source order.
 * @return Typed result or no match for the next overload resolver.
 * @throws std::logic_error For invalid coordinates, shapes or scope.
 */
[[nodiscard]] std::optional<Value> TryRigid(std::string_view name, std::span<const Value> args);

}  // namespace XOS::Parallix::Detail

#endif
