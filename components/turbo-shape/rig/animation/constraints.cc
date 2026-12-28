/**
 * @file constraints.cc
 * @brief Edits IK controls and retimes pose and target tracks on private rig versions.
 */

#include "rig/session.h"

#include "rig/pose/solve.h"
#include "sampling.h"
#include "rig/state.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::TS::Rig {

namespace {

/** @brief Rebuild the chain against the destination skeleton, even for dormant IK controls. */
Result MakeChain(
    std::span<const Bone>                       bones,
    BoneId                                      tip,
    const IKConstraint&                         constraint,
    std::shared_ptr<const std::vector<BoneId>>& result) {
    if (tip >= bones.size() || constraint.root_ > tip || !Detail::ValidTarget(constraint.target_) ||
        !std::isfinite(constraint.tolerance_) || constraint.tolerance_ <= 0 ||
        !constraint.iterations_ || constraint.iterations_ > 10000) {
        return {Status::INVALID};
    }

    /*
     * A disabled control must still be a valid chain if the editor enables
     * it later. No pose-dependent checks are needed until it becomes active.
     */
    auto chain = std::make_shared<std::vector<BoneId>>();
    for (auto id = tip; id != constraint.root_;) {
        chain->push_back(id);
        const auto& bone = bones[id];
        if (bone.parent_ == kNoBone || bone.parent_ < constraint.root_ ||
            bone.head_ != bones[bone.parent_].tail_) {
            return {Status::INVALID};
        }
        id = bone.parent_;
    }
    chain->push_back(constraint.root_);
    std::reverse(chain->begin(), chain->end());
    if (!Detail::ValidBend(constraint, chain->size())) {
        return {Status::INVALID};
    }

    result = std::move(chain);
    return {};
}

/**
 * @brief Moves one key in a detached copy of an immutable animation track.
 * @param track Retained track replaced on success. A null track denotes a missing channel.
 * @param from Exact authored frame.
 * @param to Finite, unoccupied destination frame.
 * @return Invalid for a missing key or time, conflict for an occupied destination.
 * @throws std::bad_alloc If the private track cannot be allocated.
 */
template <typename Keys>
[[nodiscard]] Result Retime(std::shared_ptr<const Keys>& track, double from, double to) {
    if (!track || !std::isfinite(from) || !std::isfinite(to) || !track->contains(from)) {
        return {Status::INVALID};
    }
    if (track->contains(to)) {
        return {Status::CONFLICT};
    }

    /*
     * Reuse the existing node in the private copy. Its pose or target stays
     * bit-for-bit identical even when a drag crosses other keys.
     */
    auto copy  = std::make_shared<Keys>(*track);
    auto node  = copy->extract(from);
    node.key() = to;
    copy->insert(std::move(node));
    track = std::move(copy);
    return {};
}

}

double Follow::At(double frame) const {
    if (!keys_ || keys_->empty()) {
        return influence_;
    }
    const auto right = keys_->lower_bound(frame);
    if (right == keys_->end()) {
        return keys_->rbegin()->second.value_;
    }
    if (right == keys_->begin() || right->first == frame) {
        return right->second.value_;
    }
    const auto left = std::prev(right);
    return std::lerp(
        left->second.value_,
        right->second.value_,
        Detail::Fraction(left->first, right->first, frame, left->second.interpolation_));
}

const Follow* Session::GetFollow(BoneId owner) const noexcept {
    if (!current_) {
        return nullptr;
    }
    auto it = current_->follows_.find(owner);
    return it == current_->follows_.end() ? nullptr : &it->second;
}

Result Session::Attach(BoneId owner, BoneId target, Follow::Mode mode) {
    if (auto r = CheckIdle(); !r) {
        return r;
    }
    auto frames = EvaluatedBones();
    if (owner >= frames.size() || target >= frames.size() || owner == target) {
        return {Status::INVALID};
    }
    auto   next = std::make_shared<Detail::State>(*current_);
    Follow f;
    f.target_ = target;
    f.mode_   = mode;
    if (mode != Follow::Mode::AIM) {
        auto rotation = [](const auto& frame) {
            glm::dmat3 axes(frame.matrix_);
            for (int j = 0; j < 3; ++j) {
                axes[j] = glm::normalize(axes[j]);
            }
            return glm::normalize(glm::quat_cast(axes));
        };
        const auto inverse = glm::conjugate(rotation(frames[target]));
        f.offset_          = inverse * (frames[owner].head_ - frames[target].head_);
        f.rotation_        = inverse * rotation(frames[owner]);
    }
    if (auto old = GetFollow(owner)) {
        f.keys_ = old->keys_;
    }
    next->follows_[owner] = f;
    return Publish(next, mode == Follow::Mode::AIM ? Change::EDIT : Change::MATCH);
}

AnimationClip Session::CaptureClip() const {
    AnimationClip clip;
    if (current_) {
        clip.follows_ = current_->follows_;
        clip.frame_   = current_->frame_;
        clip.pose_    = current_->pose_;
        clip.keys_    = current_->keys_;
        for (auto& [tip, binding] : current_->constraints_) {
            clip.goals_[tip] = {binding.constraint_, binding.control_, binding.keys_};
        }
    }
    return clip;
}

Result Session::SampleAction(const AnimationClip& clip, double frame, std::vector<Pose>& output)
    const {
    if (!current_ || !std::isfinite(frame) || clip.keys_.size() != current_->bones_.size() ||
        clip.pose_.size() != clip.keys_.size()) {
        return {Status::INVALID};
    }
    auto poses = clip.pose_;
    for (size_t i = 0; i < poses.size(); ++i) {
        auto& track = clip.keys_[i];
        if (!track) {
            return {Status::INVALID};
        }
        if (!track->empty()) {
            poses[i] = Detail::Sample(*track, frame);
        }
        if (!Detail::ValidPose(poses[i])) {
            return {Status::INVALID};
        }
    }
    if (!clip.goals_.empty() || !clip.follows_.empty()) {
        Detail::State state = *current_;
        state.constraints_.clear();
        state.follows_ = clip.follows_;
        for (auto& [tip, g] : clip.goals_) {
            if (!g.constraint_.enabled_) {
                continue;
            }
            auto& binding = state.constraints_[tip];
            if (!g.keys_) {
                return {Status::INVALID};
            }
            if (auto r = MakeChain(state.bones_, tip, g.constraint_, binding.chain_); !r) {
                return r;
            }
            binding.constraint_ = g.constraint_;
            binding.keys_       = g.keys_;
            binding.control_    = Detail::TargetAt(binding, frame);
        }
        std::vector<BoneTransform> solved;
        if (auto r = Detail::SolvePose(state, poses, frame, solved); !r) {
            return r;
        }
        for (size_t i = 0; i < poses.size(); ++i) {
            poses[i].quaternion_ = solved[i].rotation_;
            if (auto it = clip.follows_.find(i);
                it != clip.follows_.end() && it->second.mode_ == Follow::Mode::HOLD) {
                const auto parent = state.bones_[i].parent_;
                auto       base   = state.frames_[i];
                if (parent != kNoBone) {
                    base = solved[parent].deformation_ * base;
                }
                poses[i].translation_ =
                    glm::dvec3(glm::inverse(base) * glm::dvec4(solved[i].head_, 1));
            }
        }
    }
    output.swap(poses);
    return {};
}

Result Session::SetClip(const AnimationClip& clip) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    const auto n = current_->bones_.size();
    if (!std::isfinite(clip.frame_) || clip.pose_.size() != n || clip.keys_.size() != n) {
        return {Status::INVALID};
    }
    for (size_t i = 0; i < n; ++i) {
        if (!Detail::ValidPose(clip.pose_[i]) || !clip.keys_[i]) {
            return {Status::INVALID};
        }
        for (const auto& [at, pose] : *clip.keys_[i]) {
            if (!std::isfinite(at) || !Detail::ValidPose(pose)) {
                return {Status::INVALID};
            }
        }
    }
    auto next    = std::make_shared<Detail::State>(*current_);
    next->frame_ = clip.frame_;
    next->pose_  = clip.pose_;
    next->keys_  = clip.keys_;
    next->constraints_.clear();
    for (const auto& [id, f] : clip.follows_) {
        if (!f.keys_) {
            return {Status::INVALID};
        }
        for (auto& [at, key] : *f.keys_) {
            if (!std::isfinite(at) || !(key.value_ >= 0 && key.value_ <= 1) ||
                !Detail::ValidInterpolation(key.interpolation_)) {
                return {Status::INVALID};
            }
        }
    }
    next->follows_ = clip.follows_;
    for (auto& [tip, goal] : clip.goals_) {
        if (!goal.keys_ || !Detail::ValidTarget(goal.control_)) {
            return {Status::INVALID};
        }
        for (const auto& [at, target] : *goal.keys_) {
            if (!std::isfinite(at) || !Detail::ValidTarget(target)) {
                return {Status::INVALID};
            }
        }
        auto& binding = next->constraints_[tip];
        if (auto r = MakeChain(next->bones_, tip, goal.constraint_, binding.chain_); !r) {
            return r;
        }
        binding.constraint_ = goal.constraint_;
        binding.control_    = goal.control_;
        binding.keys_       = goal.keys_;
    }
    // Publish once so no partial animation can escape or poison the playback cache.
    return Publish(next);
}

/**
 * @brief Retimes a local pose key and evaluates the affected bone at the playhead.
 * @param bone Stable bone index.
 * @param from Existing key time in frames.
 * @param to Unoccupied destination time in frames.
 * @return Failure leaves the track, current pose and history untouched.
 * @throws std::bad_alloc If the candidate cannot be allocated.
 */
Result Session::MoveKey(BoneId bone, double from, double to) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }

    /*
     * Detach only this track. Sampling the entire clip would discard unkeyed
     * manual poses on unrelated bones.
     */
    auto track = GetKeys(bone);
    if (const auto moved = Retime(track, from, to); !moved) {
        return moved;
    }
    auto next         = std::make_shared<Detail::State>(*current_);
    next->pose_[bone] = Detail::Sample(*track, next->frame_);
    next->keys_[bone] = std::move(track);
    return Publish(next);
}

/**
 * @brief Defines an IK chain while retaining any existing target animation.
 * @param tip Last driven bone in parent-first order.
 * @param constraint Static chain settings and fallback control in mesh space.
 * @return Solver and mesh validation result for the current frame.
 * @throws std::bad_alloc If the candidate cannot be allocated.
 */
Result Session::SetIK(BoneId tip, const IKConstraint& constraint) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    std::shared_ptr<const std::vector<BoneId>> chain;
    if (auto result = MakeChain(current_->bones_, tip, constraint, chain); !result) {
        return result;
    }
    auto  next          = std::make_shared<Detail::State>(*current_);
    auto& binding       = next->constraints_[tip];
    binding.chain_      = std::move(chain);
    binding.constraint_ = constraint;
    binding.control_    = Detail::TargetAt(binding, next->frame_);
    return Publish(next);
}

/**
 * @brief Looks up a static chain definition without sampling its target track.
 * @param tip Last driven bone.
 * @return Definition borrowed until the next edit, or null for a missing chain.
 */
const IKConstraint* Session::GetIK(BoneId tip) const noexcept {
    if (!current_) {
        return nullptr;
    }
    const auto it = current_->constraints_.find(tip);
    return it == current_->constraints_.end() ? nullptr : &it->second.constraint_;
}

/**
 * @brief Retains one immutable IK target track across later timeline edits.
 * @param tip Last driven bone.
 * @return Possibly empty track, or null for a missing chain.
 */
std::shared_ptr<const IKTrack> Session::GetIKKeys(BoneId tip) const noexcept {
    if (!current_) {
        return nullptr;
    }
    const auto it = current_->constraints_.find(tip);
    return it == current_->constraints_.end() ? nullptr : it->second.keys_;
}

/**
 * @brief Removes a chain and its animated controls while preserving the authored pose.
 * @param tip Last driven bone.
 * @return Failure for a missing chain or an unsafe resulting pose.
 * @throws std::bad_alloc If the candidate cannot be allocated.
 */
Result Session::ClearIK(BoneId tip) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (!GetIK(tip)) {
        return {Status::INVALID};
    }
    auto next = std::make_shared<Detail::State>(*current_);
    next->constraints_.erase(tip);
    return Publish(next);
}

/**
 * @brief Inserts or replaces a target key on an existing constraint.
 * @param tip Last driven bone.
 * @param frame Finite key time in frames.
 * @param target Mesh-local endpoint and optional pole.
 * @return Failure for an invalid key, missing chain or unsafe current frame.
 * @throws std::bad_alloc If the candidate cannot be allocated.
 */
Result Session::KeyIK(BoneId tip, double frame, const IKTarget& target) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    const auto source = GetIKKeys(tip);
    if (!source || !std::isfinite(frame) || !Detail::ValidTarget(target)) {
        return {Status::INVALID};
    }
    auto track = std::make_shared<IKTrack>(*source);
    track->insert_or_assign(frame, target);
    auto  next       = std::make_shared<Detail::State>(*current_);
    auto& binding    = next->constraints_.at(tip);
    binding.keys_    = std::move(track);
    binding.control_ = Detail::TargetAt(binding, next->frame_);
    return Publish(next);
}

/**
 * @brief Retimes an endpoint and its optional pole together.
 * @param tip Last driven bone.
 * @param from Existing key time in frames.
 * @param to Unoccupied destination time in frames.
 * @return Failure leaves the target track and preview untouched.
 * @throws std::bad_alloc If the candidate cannot be allocated.
 */
Result Session::MoveIKKey(BoneId tip, double from, double to) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    auto track = GetIKKeys(tip);
    if (const auto moved = Retime(track, from, to); !moved) {
        return moved;
    }
    auto  next       = std::make_shared<Detail::State>(*current_);
    auto& binding    = next->constraints_.at(tip);
    binding.keys_    = std::move(track);
    binding.control_ = Detail::TargetAt(binding, next->frame_);
    return Publish(next);
}

/**
 * @brief Removes a target key and reevaluates the current frame.
 * @param tip Last driven bone.
 * @param frame Exact authored time in frames.
 * @return Failure for a missing key or an unsafe sampled or fallback target.
 * @throws std::bad_alloc If the candidate cannot be allocated.
 */
Result Session::DeleteIKKey(BoneId tip, double frame) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    const auto source = GetIKKeys(tip);
    if (!source || !std::isfinite(frame) || !source->contains(frame)) {
        return {Status::INVALID};
    }

    /*
     * Keep the binding even when the detached track becomes empty so the
     * solver can resume its static target and validate it before publication.
     */
    auto track = std::make_shared<IKTrack>(*source);
    track->erase(frame);
    auto  next       = std::make_shared<Detail::State>(*current_);
    auto& binding    = next->constraints_.at(tip);
    binding.keys_    = std::move(track);
    binding.control_ = Detail::TargetAt(binding, next->frame_);
    return Publish(next);
}

/**
 * @brief Reads the control currently displayed by the editor, before any reach clamping.
 * @param tip Constrained bone.
 * @return Control borrowed until the next edit, or null if missing.
 */
const IKTarget* Session::GetIKTarget(BoneId tip) const noexcept {
    if (!current_) {
        return nullptr;
    }
    const auto it = current_->constraints_.find(tip);
    return it == current_->constraints_.end() ? nullptr : &it->second.control_;
}

/**
 * @brief Previews a control without changing animation keys or the persistent default.
 * @param tip Enabled end bone.
 * @param target Mesh-space control. SetFrame discards manual changes.
 * @return Validation result for the solved preview.
 */
Result Session::SetIKTarget(BoneId tip, const IKTarget& target) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    const auto* chain = GetIK(tip);
    if (!chain || !chain->enabled_ || !Detail::ValidTarget(target)) {
        return {Status::INVALID};
    }
    auto next                           = std::make_shared<Detail::State>(*current_);
    next->constraints_.at(tip).control_ = target;
    return Publish(next);
}

/**
 * @brief Records the displayed target and pole at the current frame.
 * @param tip End bone of an existing constraint.
 * @return Result of updating the target track.
 */
Result Session::KeyIK(BoneId tip) {
    const auto* target = GetIKTarget(tip);
    return target ? KeyIK(tip, Frame(), *target) : Result{Status::INVALID};
}

/**
 * @brief Switches between constrained and authored poses without deleting animation.
 * @param tip Constrained bone.
 * @param enabled Whether this chain should drive its bones.
 * @return Failure if the resulting pose or mesh is invalid.
 */
Result Session::EnableIK(BoneId tip, bool enabled) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    const auto* chain = GetIK(tip);
    if (!chain) {
        return {Status::INVALID};
    }
    if (chain->enabled_ == enabled) {
        return {};
    }
    auto next                                       = std::make_shared<Detail::State>(*current_);
    next->constraints_.at(tip).constraint_.enabled_ = enabled;
    return Publish(next);
}

}
