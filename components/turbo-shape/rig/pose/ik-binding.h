/**
 * @file ik-binding.h
 * @brief Keeps a chain definition separate from its animation data.
 */

#ifndef TS_RIG_POSE_IK_BINDING_H
#define TS_RIG_POSE_IK_BINDING_H

#include "ik-constraint.h"

#include <memory>
#include <vector>

namespace XOS::TS::Rig::Detail {

/**
 * @brief A persistent control on a tip bone. Edits detach only the affected track.
 */
struct IKBinding {
    /**
     * @brief Rest target and solver options.
     */
    IKConstraint constraint_;

    /**
     * @brief Prevalidated parent-first path shared by snapshots and repeated frame samples.
     */
    std::shared_ptr<const std::vector<BoneId>> chain_;

    /**
     * @brief Sampled or manually dragged control. Scrubbing replaces unkeyed edits.
     */
    IKTarget control_;

    /**
     * @brief Immutable animated targets overriding the rest target when nonempty.
     */
    std::shared_ptr<const IKTrack> keys_ = std::make_shared<const IKTrack>();
};

}

#endif
