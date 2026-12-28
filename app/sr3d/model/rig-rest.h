/** @file rig-rest.h
 * @brief Stable bone identities while adjusting the rest armature in a draft.
 */
#pragma once
#include "rig-archive.h"

namespace XOS::Sr3d::Detail {
struct RigRest {
    TS::Rig::Snapshot                 original_;
    std::shared_ptr<TS::Rig::Session> session_;
    // Map current indices to the pre-edit binding. New bones start without weights.
    std::vector<TS::Rig::BoneId>                    source_;
    [[nodiscard]] std::shared_ptr<TS::Rig::Session> Restore(
        std::span<const TS::Rig::Bone> bones,
        RigClips&                      actions,
        std::span<const size_t>        ends = {}) const;
};
}
