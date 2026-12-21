/**
 * @file transform-blend.cc
 * @brief Blend typed scene properties with their resting values.
 */

#include "transform-blend.h"
#include "../scene/object-transform.h"

#include <glm/gtc/quaternion.hpp>

namespace XOS::Nerion::Detail {
namespace {

using Property = AnimationTrack::Property;

/**
 * @brief Convert the public XYZW order to GLM's quaternion constructor order.
 * @param value XYZW vector containing a rotation.
 * @return Normalized orientation for interpolation.
 */
glm::quat Rotation(glm::vec4 value) noexcept {
    const glm::quat rotation{value.w, value.x, value.y, value.z};
    return glm::dot(rotation, rotation) > 0 ? glm::normalize(rotation) : glm::quat{1, 0, 0, 0};
}

/**
 * @brief Use shortest-arc quaternion interpolation for orientation, or component-wise mixing.
 * @param property Type of scene property being combined.
 * @param first Previous value in the current accumulation.
 * @param second Incoming value in the same coordinate order.
 * @param amount Fraction of the second value in the result.
 * @return Blended key in XYZW order for rotations.
 */
glm::vec4 Interpolate(Property property, glm::vec4 first, glm::vec4 second, float amount) {
    if (property == Property::ROTATION) {
        const auto result = glm::slerp(Rotation(first), Rotation(second), amount);
        return {result.x, result.y, result.z, result.w};
    }
    return glm::mix(first, second, amount);
}

}  // namespace

/**
 * @brief Save a property before any action samples it.
 * @param node Target still holding its original or already shared animated value.
 * @param property Translation, scale or rotation addressed by the binding.
 */
void TransformBlend::Claim(const Object3D& node, Property property) {
    ++users_;
    if (captured_) {
        // A second action must blend against the same rest pose as the first action.
        return;
    }
    captured_ = true;
    if (property == Property::ROTATION) {
        original_quaternion_ = node.quaternion_.has_value();
        if (original_quaternion_) {
            authored_quaternion_     = *node.quaternion_;
            const auto& [x, y, z, w] = authored_quaternion_;
            original_                = {x, y, z, w};
        } else {
            // Object3D constructs its Euler rotation as Rx * Ry * Rz.
            const auto rotation = glm::quat_cast(LocalRotation(node));
            original_           = {rotation.x, rotation.y, rotation.z, rotation.w};
        }
    } else {
        const auto& value = property == Property::POSITION ? node.position_ : node.scale_;
        original_         = {value.x_, value.y_, value.z_, 0};
    }
}

/**
 * @brief Merge an action into the normalized result without a large weighted sum.
 * @param property Selects the property-specific interpolation rule.
 * @param sample Key sampled in the action's local time.
 * @param weight Positive weight of the active action.
 * @param additive True to accumulate the sample as a delta over the absolute pose.
 */
void TransformBlend::Add(Property property, glm::vec4 sample, double weight, bool additive) {
    if (additive) {
        if (property == Property::ROTATION) {
            // Weight each local delta around the identity and apply them in activation order.
            constexpr glm::quat kIdentity{1, 0, 0, 0};
            const auto          delta = glm::slerp(kIdentity, Rotation(sample), float(weight));
            const auto          mixed = has_additive_ ? Rotation(additive_) * delta : delta;
            additive_                 = {mixed.x, mixed.y, mixed.z, mixed.w};
        } else {
            const auto delta = sample * float(weight);
            additive_        = has_additive_ ? additive_ + delta : delta;
        }
        has_additive_ = true;
        return;
    }
    const auto combined = weight_ + weight;
    value_ =
        weight_ == 0 ? sample : Interpolate(property, value_, sample, float(weight / combined));
    weight_ = combined;
}

/**
 * @brief Write the blended property once per frame, including any remaining original weight.
 * @param node Mutable target whose rest value was captured on activation.
 * @param property Translation, scale or rotation receiving the sample.
 */
void TransformBlend::Commit(Object3D& node, Property property) {
    if (!captured_) {
        return;
    }
    auto result = weight_ == 0  ? original_
                  : weight_ < 1 ? Interpolate(property, value_, original_, float(1 - weight_))
                                : value_;
    // Resolve the absolute pose and its rest weight before applying any additive layers.
    if (has_additive_) {
        if (property == Property::ROTATION) {
            const auto rotation = Rotation(result) * Rotation(additive_);
            result              = {rotation.x, rotation.y, rotation.z, rotation.w};
        } else {
            result += additive_;
        }
    }
    switch (property) {
    case Property::POSITION: node.position_ = {result.x, result.y, result.z}; break;
    case Property::SCALE:    node.scale_ = {result.x, result.y, result.z}; break;
    case Property::ROTATION:
        if (weight_ == 0 && !has_additive_) {
            // Restoring an Euler-authored node must also clear the animation's quaternion override.
            node.quaternion_ =
                original_quaternion_ ? std::optional{authored_quaternion_} : std::nullopt;
        } else {
            const auto q     = Rotation(result);
            node.quaternion_ = std::array{q.x, q.y, q.z, q.w};
        }
        break;
    case Property::MORPH_WEIGHTS: break;
    }
    captured_ = users_ != 0;
}

}  // namespace XOS::Nerion::Detail
