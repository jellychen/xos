/**
 * @file transform.cc
 * @brief Evaluates drag, twist, planar sliding and local pose handles.
 */

#include "kernel.h"

#include <algorithm>
#include <cmath>
#include <numbers>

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
    /*
     * Isotropic regularized elasticity with unit shear modulus and Poisson
     * ratio 0.4. Combine cores of radii 1, 2 and 4 in tip-local units.
     * The weights cancel the leading far-field terms.
     */
    const auto       p      = input.offset_ / input.radius_;
    const double     r2     = glm::dot(p, p);
    constexpr double kRatio = 1.0 / (4.0 * (1.0 - .4));
    constexpr double kGain =
        40.0 * (3.0 - 2.0 * kRatio) /
        (16.0 * std::numbers::pi * std::numbers::pi * (1.0 - 1.25 / 2 + .25 / 4));
    const auto response = [r2](double radiusSquared) {
        const double d = r2 + radiusSquared;
        return (r2 + (1.5 - kRatio) * radiusSquared) / (d * std::sqrt(d));
    };
    const double radial = response(1.0) - 1.25 * response(4.0) + .25 * response(16.0);
    return input.drag_ * (kGain * radial * input.strength_);
}

}

/**
 * @brief Uses the absolute handle transform or a projected incremental drag.
 * @param input Measurements in a single brush frame.
 * @return Displacement in local coordinates.
 */
glm::dvec3 Transform(const Input& input) noexcept {
    const auto& drag   = input.drag_;
    switch (input.tool_) {
    case Tool::GRAB:
    case Tool::GRAB_2D:
    case Tool::GRAB_SILHOUETTE:    return Grab(input);
    case Tool::ELASTIC_GRAB:       return Elastic(input);
    case Tool::ELASTIC_SNAKE_HOOK: return Elastic(input);
    case Tool::SNAKE_HOOK:         return Grab(input);
    case Tool::PULL:               return Grab(input);
    case Tool::NUDGE:
    case Tool::THUMB:
        // The entire tip slides in one sculpt plane, with one radial attenuation.
        return (drag - input.normal_ * glm::dot(drag, input.normal_)) * input.strength_;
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
    case Tool::BEND_BOUNDARY_CLOTH:
        return Grab(input) + Rotate(input.offset_, input.normal_, input.angle_ * input.strength_);
    case Tool::TWIST_BOUNDARY_CLOTH:
        return Rotate(input.offset_, input.normal_, input.angle_ * input.strength_);
    default: return ClothForce(input);
    }
}

}
