/**
 * @file ik-target.h
 * @brief Describes a position goal and optional bend plane for a bone chain.
 */

#ifndef TS_RIG_POSE_IK_TARGET_H
#define TS_RIG_POSE_IK_TARGET_H

#include "rig/animation/interpolation.h"

#include <optional>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Rig {

/**
 * @brief A tip control and optional pole in the same mesh-local space as the armature.
 */
struct IKTarget {
    /**
     * @brief Desired tail of the last bone.
     */
    glm::dvec3 position_{0};

    /**
     * @brief Point toward which the elbow or knee should bend.
     */
    std::optional<glm::dvec3> pole_ = std::nullopt;

    /**
     * @brief Extra roll in radians for the upper and lower bones of a pole-guided limb.
     */
    glm::dvec2 roll_{0};

    /**
     * @brief Outgoing timing shared by position, pole, roll and influence.
     */
    Interpolation interpolation_ = Interpolation::LINEAR;

    /**
     * @brief Blend between the authored FK rotations (zero) and the IK solution (one).
     */
    double influence_ = 1;
};

}

#endif
