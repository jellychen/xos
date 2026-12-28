/**
 * @file spatial.h
 * @brief Represent a six-component twist or wrench in angular-first order.
 */

#ifndef PARALLIX_CORE_NODES_SPATIAL_H
#define PARALLIX_CORE_NODES_SPATIAL_H

#include "transform.h"

#include <array>

namespace XOS::Parallix {

/**
 * @brief Represent a six-component twist or wrench in angular-first order.
 */
struct SpatialVector {
    /**
     * @brief Angular velocity or torque.
     */
    Vector3 top_;

    /**
     * @brief Linear velocity or force.
     */
    Vector3 bottom_;
};

/**
 * @brief Pair two spatial vectors.
 * @param a First spatial vector.
 * @param b Second spatial vector.
 * @return Six-component dot product.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value SpatialDot(const SpatialVector& a, const SpatialVector& b);

/**
 * @brief Compute the Lie bracket of two twists.
 * @param a First twist.
 * @param b Second twist.
 * @return Angular and linear cross terms.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] SpatialVector SpatialCross(const SpatialVector& a, const SpatialVector& b);

/**
 * @brief Compute the dual cross product of a twist with a wrench.
 * @param a Twist.
 * @param b Wrench.
 * @return Torque and force components.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] SpatialVector SpatialCrossDual(const SpatialVector& a, const SpatialVector& b);

/**
 * @brief Evaluate point velocity from a rigid motion.
 * @param twist Angular and linear velocity.
 * @param offset Displacement from the reference origin.
 * @return Linear velocity at the offset.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Vector3 VelocityAtPoint(const SpatialVector& twist, const Vector3& offset);

/**
 * @brief Apply the adjoint of a rigid transform.
 * @param pose Change of frame.
 * @param twist Source twist.
 * @return Twist in the destination frame.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] SpatialVector TransformTwist(const Transform& pose, const SpatialVector& twist);

/**
 * @brief Apply the dual adjoint of a rigid transform.
 * @param pose Change of frame.
 * @param wrench Source wrench.
 * @return Wrench in the destination frame.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] SpatialVector TransformWrench(const Transform& pose, const SpatialVector& wrench);

/**
 * @brief A row-major six by six matrix of spatial graph operands.
 */
using SpatialMatrix = std::array<std::array<Value, 6>, 6>;

/**
 * @brief Construct the spatial adjoint in angular-first convention.
 * @param rotation Both diagonal blocks.
 * @param coupling Lower left block.
 * @return Six rows of six scalar nodes.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] SpatialMatrix SpatialAdjoint(const Matrix3& rotation, const Matrix3& coupling);

}  // namespace XOS::Parallix

#endif
