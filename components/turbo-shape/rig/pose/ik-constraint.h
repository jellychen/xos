/**
 * @file ik-constraint.h
 * @brief Configures a connected, length-preserving inverse kinematic chain.
 */

#ifndef TS_RIG_POSE_IK_CONSTRAINT_H
#define TS_RIG_POSE_IK_CONSTRAINT_H

#include "ik-target.h"
#include "rig/armature/bone.h"

#include <map>
#include <optional>

namespace XOS::TS::Rig {

/**
 * @brief One positional constraint attached to a tip bone. Both endpoints are inclusive.
 */
struct IKConstraint {
    /**
     * @brief First driven bone, whose head remains anchored.
     */
    BoneId root_ = kNoBone;

    /**
     * @brief Default control when no target keyframes are present.
     */
    IKTarget target_;

    /**
     * @brief Positive maximum endpoint error in model units.
     */
    double tolerance_ = 1e-6;

    /**
     * @brief Maximum passes for chains with three or more bones.
     */
    uint32_t iterations_ = 96;

    /**
     * @brief Project unreachable requests onto the reach interval instead of rejecting them.
     */
    bool clamp_ = false;

    /**
     * @brief Temporarily bypass this chain without deleting its target track.
     */
    bool enabled_ = true;

    /**
     * @brief Optional minimum and maximum bend in radians on two-bone limbs, zero is straight.
     */
    std::optional<glm::dvec2> bend_ = std::nullopt;
};

/**
 * @brief IK controls including roll and influence indexed by continuous frame time.
 */
using IKTrack = std::map<double, IKTarget>;

}

#endif
