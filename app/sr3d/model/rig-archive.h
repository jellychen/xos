/**
 * @file rig-archive.h
 * @brief Each part has one binding and an ordered set of independent actions.
 */
#ifndef APP_SR3D_MODEL_RIG_ARCHIVE_H
#define APP_SR3D_MODEL_RIG_ARCHIVE_H
#include "cage.h"
#include "rig-view.h"
#include "rig/session.h"
#include "rig-member.h"

namespace XOS::Sr3d::Detail {
/** @brief A shared rest joint is connected. Offset parents retain their own location channels. */
inline bool RigConnected(std::span<const TS::Rig::Bone> bones, size_t index) {
    const auto& b = bones[index];
    return !b.keep_offset_ && b.parent_ < index && b.head_ == bones[b.parent_].tail_;
}

struct RigClip {
    std::vector<RigStrip>                         strips_;
    std::string                                   name_ = "Action.001";
    int                                           end_ = 120, fps_ = 24, interpolation_ = 0;
    bool                                          loop_ = true;
    std::shared_ptr<const TS::Rig::AnimationClip> data_;
    // Session-only indicator for live changes that have not been keyed.
    std::vector<int> modified_;
};

struct RigClips {
    int                                     active_ = 0;
    std::vector<RigClip>                    items_{RigClip{}};
    std::vector<Nerion::BoneControl::Style> controls_;
    bool                                    reconnected_ = false;
};

struct RigRanges {
    std::vector<size_t> ends_;
    std::vector<size_t> offsets_;
};

[[nodiscard]] std::shared_ptr<const std::string> JoinRig(std::span<const RigMember> members);
[[nodiscard]] std::shared_ptr<const std::string> SplitRig(
    std::string_view bytes,
    const RigRanges& ranges,
    uint64_t         group,
    size_t           ordinal,
    const glm::mat4& toLocal);
[[nodiscard]] std::shared_ptr<const std::string>
EncodeRig(const TS::Rig::Session&, const RigClips& clips, RigRanges* ranges = nullptr);
[[nodiscard]] bool DecodeRig(
    std::string_view        bytes,
    Cage&                   cage,
    TS::Rig::Session&       session,
    RigClips&               clips,
    std::span<const size_t> ends = {});
}
#endif
