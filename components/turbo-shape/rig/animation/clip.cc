/**
 * @file clip.cc
 * @brief Edits local pose keys and samples an action in either time direction.
 */

#include "rig/session.h"

#include "rig/state.h"

#include <cmath>

namespace XOS::TS::Rig {

/**
 * @brief Borrows the bound rest skeleton.
 * @return Current parent-first definitions or an empty view.
 */
std::span<const Bone> Session::Bones() const noexcept {
    return current_ ? std::span<const Bone>(current_->bones_) : std::span<const Bone>{};
}

/**
 * @brief Reads a local pose after sampling or manual changes.
 * @param bone Stable bone index.
 * @return Borrowed transform, or null for a missing bone.
 */
const Pose* Session::GetPose(BoneId bone) const noexcept {
    return current_ && bone < current_->pose_.size() ? &current_->pose_[bone] : nullptr;
}

/**
 * @brief Shares a bone's immutable clip data without copying all keyframes.
 * @param bone Stable bone index.
 * @return Retained track, or null for a missing bone.
 */
std::shared_ptr<const Track> Session::GetKeys(BoneId bone) const noexcept {
    return current_ && bone < current_->keys_.size() ? current_->keys_[bone] : nullptr;
}

/**
 * @brief Reads the current sample time.
 * @return Time in frames or zero before binding.
 */
double Session::Frame() const noexcept {
    return current_ ? current_->frame_ : 0;
}

/**
 * @brief Samples the clip without recording a history step or retaining unkeyed poses.
 * @param frame Finite frame time, including subframes.
 * @return Failure keeps the previous time and preview.
 */
Result Session::SetFrame(double frame) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (!std::isfinite(frame)) {
        return {Status::INVALID};
    }
    auto next    = std::make_shared<Detail::State>(*current_);
    next->frame_ = frame;
    for (size_t i = 0; i < next->keys_.size(); ++i) {
        next->pose_[i] = Detail::Sample(*next->keys_[i], frame);
    }
    for (auto& [tip, binding] : next->constraints_) {
        binding.control_ = Detail::TargetAt(binding, frame);
    }
    for (auto& [id, f] : next->follows_) {
        f.influence_ = f.At(frame);
    }
    return Publish(next, Change::FRAME);
}

/**
 * @brief Edits a local bone transform at the current time.
 * @param bone Stable bone index.
 * @param pose New local channels. Keying is explicit.
 * @return Failure if the final skin cannot be published.
 */
Result Session::SetPose(BoneId bone, const Pose& pose) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (bone >= current_->bones_.size() || !Detail::ValidPose(pose)) {
        return {Status::INVALID};
    }
    auto next         = std::make_shared<Detail::State>(*current_);
    next->pose_[bone] = pose;
    return Publish(next);
}

/**
 * @brief Inserts or replaces a local pose key and evaluates the current time.
 * @param bone Stable bone index.
 * @param frame Finite key time in frames.
 * @param pose Local channels, with rotation in radians.
 * @return Success after the current frame passes validation.
 */
Result Session::KeyPose(BoneId bone, double frame, const Pose& pose) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (bone >= current_->bones_.size() || !std::isfinite(frame) || !Detail::ValidPose(pose)) {
        return {Status::INVALID};
    }
    auto next  = std::make_shared<Detail::State>(*current_);
    auto track = std::make_shared<Track>(*next->keys_[bone]);
    track->insert_or_assign(frame, pose);
    next->keys_[bone] = track;
    next->pose_[bone] = Detail::Sample(*track, next->frame_);
    return Publish(next);
}

/**
 * @brief Deletes a key and resamples its track.
 * @param bone Stable bone index.
 * @param frame Exact authored time.
 * @return Failure if the key does not exist.
 */
Result Session::DeleteKey(BoneId bone, double frame) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (bone >= current_->keys_.size() || !std::isfinite(frame) ||
        !current_->keys_[bone]->contains(frame)) {
        return {Status::INVALID};
    }
    auto next  = std::make_shared<Detail::State>(*current_);
    auto track = std::make_shared<Track>(*next->keys_[bone]);
    track->erase(frame);
    next->keys_[bone] = track;
    next->pose_[bone] = Detail::Sample(*track, next->frame_);
    return Publish(next);
}

}
