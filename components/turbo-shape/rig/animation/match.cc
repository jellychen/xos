/**
 * @file match.cc
 * @brief Matches a control or a local rotation to the currently displayed bone frames.
 */

#include "rig/state.h"

#include <cmath>
#include <numbers>

namespace XOS::TS::Rig {

namespace {

/**
 * @brief Recovers a limb's bend plane and independent roll offsets from the posed frames.
 * @param state Current armature and evaluated transforms.
 * @param binding Writable copy of the selected chain.
 */
void FitControl(const Detail::State& state, Detail::IKBinding& binding) {
    const auto& chain  = *binding.chain_;
    const auto& frames = *state.evaluated_;
    auto&       target = binding.control_;
    target.position_   = frames[chain.back()].tail_;
    target.influence_  = 1;
    target.pole_.reset();
    if (chain.size() != 2) {
        /*
         * With the endpoint already satisfied, longer chains retain the FK
         * configuration. An old pole could otherwise rotate the entire chain.
         */
        return;
    }
    const auto&  upper   = frames[chain.front()];
    const auto   segment = upper.tail_ - upper.head_;
    const auto   delta   = target.position_ - upper.head_;
    const double length  = glm::length(segment);
    if (glm::length(delta) <= length * 1e-13) {
        target.pole_ = upper.tail_;
        return;
    }
    const auto axis = glm::normalize(delta);
    auto       side = segment - axis * glm::dot(segment, axis);
    if (glm::length(side) < length * 1e-12) {
        side = glm::dvec3(upper.matrix_[0]);
    }
    target.pole_      = upper.head_ + length * glm::normalize(side);
    const auto normal = glm::normalize(glm::cross(side, axis));
    for (size_t i = 0; i < chain.size(); ++i) {
        const auto   id    = chain[i];
        const auto&  frame = frames[id].matrix_;
        const auto   x     = glm::normalize(glm::dvec3(frame[0]));
        const auto   y     = glm::normalize(glm::dvec3(frame[1]));
        const double roll  = std::atan2(-glm::dot(x, normal), glm::dot(x, glm::cross(y, normal))) -
                            state.bones_[id].roll_;

        /*
         * Choose the equivalent angle nearest the current control to avoid
         * inserting a full revolution when a user keys the matched pose.
         */
        target.roll_[i] += std::remainder(roll - target.roll_[i], 2 * std::numbers::pi);
    }
}

}

Result Session::SwitchIK(BoneId tip) {
    if (auto r = CheckIdle(); !r) {
        return r;
    }
    const auto bones = Bones();
    if (tip >= bones.size()) {
        return {Status::INVALID};
    }
    auto next        = std::make_shared<Detail::State>(*current_);
    auto [it, fresh] = next->constraints_.try_emplace(tip);
    auto& binding    = it->second;
    auto& ik         = binding.constraint_;
    if (fresh) {
        const auto parent = bones[tip].parent_;
        if (parent == kNoBone || bones[tip].keep_offset_ ||
            bones[tip].head_ != bones[parent].tail_) {
            return {Status::INVALID};
        }
        ik.root_    = parent;
        ik.enabled_ = false;
        ik.clamp_   = true;
        binding.chain_ =
            std::make_shared<const std::vector<BoneId>>(std::initializer_list<BoneId>{parent, tip});
    }
    const auto at       = next->frame_;
    const auto previous = at - 1.;
    const bool enable   = !ik.enabled_ || binding.control_.influence_ == 0;
    auto       goals    = std::make_shared<IKTrack>(*binding.keys_);
    // A previously disabled track cannot drive the part of the take before the switch.
    if (!ik.enabled_) {
        for (auto& [time, value] : *goals) {
            if (time < at) {
                value.influence_ = 0;
            }
        }
    }
    if (at > 0) {
        auto guard = Detail::TargetAt(binding, previous);
        if (!ik.enabled_) {
            guard.influence_ = 0;
        }
        guard.interpolation_ = Interpolation::STEP;
        (*goals)[previous]   = guard;
    }
    if (enable) {
        FitControl(*current_, binding);
        binding.control_.interpolation_ = Interpolation::LINEAR;
    } else {
        binding.control_.influence_     = 0;
        binding.control_.interpolation_ = Interpolation::STEP;
    }
    (*goals)[at]  = binding.control_;
    binding.keys_ = goals;
    ik.enabled_   = true;
    if (fresh) {
        ik.target_ = binding.control_;
    }

    // Store the visible local orientation on both sides of the handoff. Do not
    // resample other bones or discard their pending, unkeyed edits.
    for (const auto id : *binding.chain_) {
        auto keys = std::make_shared<Track>(*next->keys_[id]);
        if (at > 0 && !keys->contains(previous)) {
            (*keys)[previous] = Detail::Sample(*keys, previous);
        }
        auto pose        = next->pose_[id];
        pose.quaternion_ = (*current_->evaluated_)[id].rotation_;
        pose.rotation_   = {};
        if (auto k = keys->find(at); k != keys->end()) {
            pose.interpolation_ = k->second.interpolation_;
            if (k->second.curves_) {
                auto curves = std::make_shared<Pose::Curves>(*k->second.curves_);
                for (int axis = 3; axis < 6; ++axis) {
                    (*curves)[axis].keyed_ = true;
                }
                pose.curves_ = curves;
            }
        }
        (*keys)[at]     = pose;
        next->keys_[id] = keys;
        next->pose_[id] = Detail::Sample(*keys, at);
    }
    return Publish(next, Change::MATCH);
}

/**
 * @brief Matches the visible pose before toggling the constraint and validating the result.
 * @param tip Last bone of an existing constraint.
 * @param enabled Direction of the switch, true for FK to IK.
 * @return One undoable manual edit, or a diagnostic without any state publication.
 */
Result Session::MatchIK(BoneId tip, bool enabled) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    const auto* constraint = GetIK(tip);
    if (!constraint) {
        return {Status::INVALID};
    }
    if (constraint->enabled_ == enabled) {
        return {};
    }
    auto  next    = std::make_shared<Detail::State>(*current_);
    auto& binding = next->constraints_.at(tip);
    if (enabled) {
        FitControl(*current_, binding);
    } else {
        for (const auto id : *binding.chain_) {
            auto& pose       = next->pose_[id];
            pose.quaternion_ = (*current_->evaluated_)[id].rotation_;
            pose.rotation_   = glm::dvec3(0);
        }
    }
    binding.constraint_.enabled_ = enabled;
    return Publish(next, Change::MATCH);
}

}
