/**
 * @file rigid-body.cc
 * @brief Reads the simulated pose and forwards velocity and impulse requests to Jolt.
 */

#include "rigid-body.h"
#include "rigid-body-state.h"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion::Detail {

/**
 * @brief Convert an NXR vector to Jolt after checking its coordinates.
 * @param value NXR vector whose components must be finite.
 * @return Jolt vector containing the validated coordinates.
 */
JPH::Vec3 ToJolt(Vec3 value) {
    if (!std::isfinite(value.x_) || !std::isfinite(value.y_) || !std::isfinite(value.z_)) {
        throw std::invalid_argument("Physics vector must have finite components");
    }
    return {value.x_, value.y_, value.z_};
}

/**
 * @brief Copy a Jolt vector into an NXR public vector.
 * @param value Native vector to copy into the portable representation.
 * @return NXR vector containing the converted native coordinates.
 */
Vec3 FromJolt(const JPH::Vec3& value) noexcept {
    return {
        static_cast<float>(value.GetX()),
        static_cast<float>(value.GetY()),
        static_cast<float>(value.GetZ())};
}

}  // namespace XOS::Nerion::Detail

namespace XOS::Nerion {
namespace {

/**
 * @brief Reject force and velocity edits on bodies that do not participate dynamically.
 * @param state Current state used or updated while executing the operation.
 */
void RequireDynamic(const Detail::RigidBodyState& state) {
    if (!state.bodies_ || state.properties_.options_.motion_ != RigidBodyOptions::Motion::DYNAMIC) {
        throw std::logic_error("Physics impulses and velocities require an attached dynamic body");
    }
}

}  // namespace

/**
 * @brief Accept fully initialized native state from PhysicsWorld.
 * @param state Prepared state and native objects for the body.
 */
RigidBody::RigidBody(std::unique_ptr<Detail::RigidBodyState> state) : state_(std::move(state)) {
}

/**
 * @brief Release the cached pose and node after the native body is detached.
 */
RigidBody::~RigidBody() = default;

/**
 * @brief Borrow the scene node associated with the body.
 * @return Reference to the body-owned shared handle for its scene node.
 */
const std::shared_ptr<Object3D>& RigidBody::Node() const noexcept {
    return state_->node_;
}

/**
 * @brief Query the simulated node origin in world units.
 * @return Body position in world units.
 */
Vec3 RigidBody::Position() const noexcept {
    return state_->bodies_ ? Detail::FromJolt(state_->bodies_->GetPosition(state_->id_))
                           : state_->position_;
}

/**
 * @brief Query the linear velocity in world units per second.
 * @return Linear velocity in world units per second.
 */
Vec3 RigidBody::LinearVelocity() const noexcept {
    return state_->bodies_ ? Detail::FromJolt(state_->bodies_->GetLinearVelocity(state_->id_))
                           : state_->velocity_;
}

/**
 * @brief Set the world-space velocity of an attached dynamic body and wake it.
 * @param velocity Linear velocity in world units per second.
 */
void RigidBody::SetLinearVelocity(Vec3 velocity) {
    RequireDynamic(*state_);
    state_->bodies_->SetLinearVelocity(state_->id_, Detail::ToJolt(velocity));
}

/**
 * @brief Apply a world-space impulse at the body's center and wake it.
 * @param impulse World-space impulse applied at the body's center.
 */
void RigidBody::ApplyImpulse(Vec3 impulse) {
    RequireDynamic(*state_);
    state_->bodies_->AddImpulse(state_->id_, Detail::ToJolt(impulse));
}

}  // namespace XOS::Nerion
