/**
 * @file spatial.cc
 * @brief Represent a six-component twist or wrench in angular-first order.
 */

#include "spatial.h"

namespace XOS::Parallix {

/**
 * @brief Pair two spatial vectors.
 * @param a First spatial vector.
 * @param b Second spatial vector.
 * @return Six-component dot product.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value SpatialDot(const SpatialVector& a, const SpatialVector& b) {
    /*
     * Warp accumulates a spatial vector as one six-element vector.
     * Two three-vector reductions round the linear contribution too early.
     */
    auto sum = Constant(0) + a.top_.x_ * b.top_.x_;
    sum      = sum + a.top_.y_ * b.top_.y_ + a.top_.z_ * b.top_.z_;
    return sum + a.bottom_.x_ * b.bottom_.x_ + a.bottom_.y_ * b.bottom_.y_ +
           a.bottom_.z_ * b.bottom_.z_;
}

/**
 * @brief Compute the Lie bracket of two twists.
 * @param a First twist.
 * @param b Second twist.
 * @return Angular and linear cross terms.
 * @throws std::logic_error For invalid operand types or scope.
 */
SpatialVector SpatialCross(const SpatialVector& a, const SpatialVector& b) {
    return {Cross(a.top_, b.top_), Cross(a.top_, b.bottom_) + Cross(a.bottom_, b.top_)};
}

/**
 * @brief Compute the dual cross product of a twist with a wrench.
 * @param a Twist.
 * @param b Wrench.
 * @return Torque and force components.
 * @throws std::logic_error For invalid operand types or scope.
 */
SpatialVector SpatialCrossDual(const SpatialVector& a, const SpatialVector& b) {
    return {Cross(a.top_, b.top_) + Cross(a.bottom_, b.bottom_), Cross(a.top_, b.bottom_)};
}

/**
 * @brief Evaluate point velocity from a rigid motion.
 * @param twist Angular and linear velocity.
 * @param offset Displacement from the reference origin.
 * @return Linear velocity at the offset.
 * @throws std::logic_error For invalid operand types or scope.
 */
Vector3 VelocityAtPoint(const SpatialVector& twist, const Vector3& offset) {
    return twist.bottom_ + Cross(twist.top_, offset);
}

/**
 * @brief Apply the adjoint of a rigid transform.
 * @param pose Change of frame.
 * @param twist Source twist.
 * @return Twist in the destination frame.
 * @throws std::logic_error For invalid operand types or scope.
 */
SpatialVector TransformTwist(const Transform& pose, const SpatialVector& twist) {
    const auto angular = TransformVector(pose, twist.top_);
    return {angular, TransformVector(pose, twist.bottom_) + Cross(pose.translation_, angular)};
}

/**
 * @brief Apply the dual adjoint of a rigid transform.
 * @param pose Change of frame.
 * @param wrench Source wrench.
 * @return Wrench in the destination frame.
 * @throws std::logic_error For invalid operand types or scope.
 */
SpatialVector TransformWrench(const Transform& pose, const SpatialVector& wrench) {
    const auto force = TransformVector(pose, wrench.bottom_);
    return {TransformVector(pose, wrench.top_) + Cross(pose.translation_, force), force};
}

/**
 * @brief Construct the spatial adjoint in angular-first convention.
 * @param rotation Both diagonal blocks.
 * @param coupling Lower left block.
 * @return Six rows of six scalar nodes.
 * @throws std::logic_error For invalid operand types or scope.
 */
SpatialMatrix SpatialAdjoint(const Matrix3& rotation, const Matrix3& coupling) {
    const auto zero = Constant(0);
    const auto row  = [](const Vector3& a, const Vector3& b) {
        return std::array{a.x_, a.y_, a.z_, b.x_, b.y_, b.z_};
    };
    const Vector3 empty{zero, zero, zero};
    return {
        row(rotation.x_, empty),
        row(rotation.y_, empty),
        row(rotation.z_, empty),
        row(coupling.x_, rotation.x_),
        row(coupling.y_, rotation.y_),
        row(coupling.z_, rotation.z_)};
}

}  // namespace XOS::Parallix
