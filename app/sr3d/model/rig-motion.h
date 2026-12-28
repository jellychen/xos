/** @file rig-motion.h
 * @brief Non-destructive motion review and in-between pose editing.
 */
#pragma once
#include "rig-view.h"
#include "rig/session.h"
#include <map>

namespace XOS::Sr3d::Detail {
class RigMotion {
public:

    void Describe(RigView&, const TS::Rig::Session&);

private:

    // Lanes are immutable and replaced on every authored track or rig edit.
    std::weak_ptr<const RigLanes>                            source_;
    std::map<int, std::vector<Nerion::MotionGuide::Segment>> frames_;
};

class RigTween {
public:

    bool             Begin(const RigView&, const TS::Rig::Session&);
    TS::Rig::Result  Preview(TS::Rig::Session&, RigTweenMode, double) const;
    std::vector<int> affected_;

private:

    TS::Rig::AnimationClip base_;
};
}
