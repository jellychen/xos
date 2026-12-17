/**
 * @file transform.cc
 * @brief Evaluates drag, twist, planar sliding and local pose handles.
 */

#include "kernel.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Sculpter::Detail {

namespace {

/**
 * @brief Computes the displacement produced by a rotation about a unit axis.
 * @param offset Position relative to the pivot.
 * @param axis Unit rotation axis.
 * @param angle Angle in radians.
 * @return Rotated position minus the original offset.
 */
glm::dvec3 Rotate(const glm::dvec3& offset, const glm::dvec3& axis, double angle) noexcept {
    const auto radial = offset - axis * glm::dot(axis, offset);
    return (std::cos(angle) - 1.0) * radial + std::sin(angle) * glm::cross(axis, radial);
}

/**
 * @brief Computes a regularized elastic translation, normalized at the handle.
 * @param input Local sample with drag direction and initial radius.
 * @return Displacement from an isotropic point force with finite core radius.
 */
glm::dvec3 Elastic(const Input& input) noexcept {
    const auto   r    = input.offset_ / input.radius_;
    const double core = 0.35;
    const double q    = 1.0 / std::sqrt(glm::dot(r, r) + core * core);
    const double cube = q * q * q;
    const auto   field =
        (q + 0.75 * core * core * cube) * input.drag_ + 0.5 * cube * glm::dot(input.drag_, r) * r;
    return field * (core / 1.75 * input.strength_);
}

}

/**
 * @brief Uses the absolute handle transform or a projected incremental drag.
 * @param input Measurements in a single brush frame.
 * @return Displacement in local coordinates.
 */
glm::dvec3 Transform(const Input& input) noexcept {
    const auto& drag   = input.drag_;
    const auto& normal = input.vertex_normal_;
    const auto  slide  = drag - normal * glm::dot(normal, drag);
    const auto  relax  = input.relaxation_ - normal * glm::dot(normal, input.relaxation_);
    switch (input.tool_) {
    case Tool::GRAB:
    case Tool::GRAB_2D:
    case Tool::GRAB_SILHOUETTE:    return Grab(input);
    case Tool::ELASTIC_GRAB:       return Elastic(input);
    case Tool::ELASTIC_SNAKE_HOOK: return Elastic(input) + 0.15 * Pinch(input);
    case Tool::SNAKE_HOOK:         return Grab(input) + 0.25 * Pinch(input);
    case Tool::PULL:               return Grab(input) + normal * (0.5 * glm::length(drag) * input.strength_);
    case Tool::NUDGE:              return slide * input.strength_;
    case Tool::THUMB:
        return (drag - input.normal_ * glm::dot(drag, input.normal_)) *
               (input.strength_ * input.falloff_);
    case Tool::RELAX_SLIDE:      return (relax + slide) * input.strength_;
    case Tool::RELAX_PINCH:      return relax * input.strength_ + 0.25 * Pinch(input);
    case Tool::TWIST:            return Rotate(input.offset_, input.normal_, input.angle_ * input.strength_);
    case Tool::POSE:
    case Tool::BEND_TWIST_CLOTH: {
        /*
         * Pivot one radius below the hit, then add the user's axial twist.
         */
        const auto arm    = input.offset_ + input.radius_ * input.normal_;
        const auto axis   = glm::cross(input.normal_, drag);
        const auto length = glm::length(axis);
        const auto bend =
            length > 0.0
                ? Rotate(arm, axis / length, std::atan2(length, input.radius_) * input.strength_)
                : glm::dvec3(0.0);
        return bend + Rotate(arm + bend, input.normal_, input.angle_ * input.strength_) +
               input.normal_ * (glm::dot(drag, input.normal_) * input.strength_);
    }
    case Tool::BOUNDARY:
    case Tool::BEND_BOUNDARY_CLOTH:
        return Grab(input) + Rotate(input.offset_, input.normal_, input.angle_ * input.strength_);
    case Tool::TWIST_BOUNDARY_CLOTH:
        return Rotate(input.offset_, input.normal_, input.angle_ * input.strength_);
    default: return ClothForce(input);
    }
}

}
