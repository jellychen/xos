/**
 * @file solid-motion.h
 * @brief Describes a finite rigid motion and its swept material.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_SOLID_MOTION_H
#define TS_SOLID_CONSTRUCT_SOLID_MOTION_H

#include "solid/topo/rotation-axis.h"

namespace XOS::TS::Solid {

/**
 * @brief Constant translation or right-handed rotation with optional axial travel.
 */
class SolidMotion {
public:

    /**
     * @brief Slides a body without changing its orientation.
     * @param by Total world displacement.
     * @return A translation.
     */
    [[nodiscard]] static SolidMotion Slide(glm::dvec3 by) noexcept {
        return SolidMotion(by, {}, 0., 0., true);
    }

    /**
     * @brief Rotates a body by less than a revolution.
     * @param axis World axis of the turn.
     * @param angle Positive radians.
     * @return A rotation.
     */
    [[nodiscard]] static SolidMotion Turn(RotationAxis axis, double angle) noexcept {
        return Screw(axis, angle, 0.);
    }

    /**
     * @brief Rotates at a constant pitch for up to one hundred turns.
     * @param axis World screw axis.
     * @param angle Positive radians.
     * @param rise Signed total displacement along the axis.
     * @return A screw motion or a turn for zero rise.
     */
    [[nodiscard]] static SolidMotion Screw(RotationAxis axis, double angle, double rise) noexcept {
        return SolidMotion({}, axis, angle, rise, false);
    }

private:

    /**
     * @brief Records unnormalized inputs until the motion is applied.
     * @param by Slide displacement.
     * @param axis Axis for a turn or screw.
     * @param angle Rotation in radians.
     * @param rise Axial travel.
     * @param slide Selects pure translation.
     */
    SolidMotion(glm::dvec3 by, RotationAxis axis, double angle, double rise, bool slide) noexcept
        : by_(by), axis_(axis), angle_(angle), rise_(rise), slide_(slide) {
    }

    /**
     * @brief Motion components interpreted by the selected operation.
     */
    glm::dvec3   by_;
    RotationAxis axis_;
    double       angle_, rise_;
    bool         slide_;

    /**
     * @brief Checks the parameters and constructs the complete envelope.
     * @param body Stationary source.
     * @param motion Requested displacement.
     * @return A new snapshot or an empty result.
     */
    friend Body SweptVolume(const Body& body, const SolidMotion& motion);
};

/**
 * @brief Builds the material occupied at any time along a motion, preserving the input snapshot.
 * @param body Closed tool body.
 * @param motion Constant slide, turn or screw.
 * @return A validated closed solid or an empty result for unsupported or unsafe geometry.
 */
[[nodiscard]] Body SweptVolume(const Body& body, const SolidMotion& motion);

}

#endif
