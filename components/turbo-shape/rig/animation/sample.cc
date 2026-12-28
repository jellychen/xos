/**
 * @file sample.cc
 * @brief Samples an editor skeleton without evaluating or publishing a mesh.
 */

#include "rig/state.h"

#include <cmath>

namespace XOS::TS::Rig {

/**
 * @brief Reads the FK and IK result of the current frame.
 * @return Posed bones borrowed until the next edit, empty before binding.
 */
std::span<const BoneTransform> Session::EvaluatedBones() const noexcept {
    return current_ ? std::span<const BoneTransform>(*current_->evaluated_)
                    : std::span<const BoneTransform>{};
}

/**
 * @brief Evaluates animation and constraints without moving the playhead or deforming the mesh.
 * @param frame Finite time in frames, including subframes.
 * @param output Replaced only after complete success.
 * @return Solver result. No mesh validation is implied by a bone-only sample.
 */
Result Session::Sample(double frame, std::vector<BoneTransform>& output) const {
    if (!current_ || !std::isfinite(frame)) {
        return {Status::INVALID};
    }
    std::vector<Pose> poses;
    poses.reserve(current_->keys_.size());
    for (const auto& track : current_->keys_) {
        poses.push_back(Detail::Sample(*track, frame));
    }
    std::vector<BoneTransform> candidate;
    const auto                 result = Detail::SolvePose(*current_, poses, frame, candidate);
    if (result) {
        output.swap(candidate);
    }
    return result;
}

}
