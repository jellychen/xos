/**
 * @file kinematics.cc
 * @brief Evaluates authored channels, rigid IK chains and their descendants in parent order.
 */

#include "solve.h"

#include "rig/animation/sampling.h"
#include "rig/state.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

#include <glm/gtc/matrix_transform.hpp>

namespace XOS::TS::Rig::Detail {

/**
 * @brief Interpolates mesh-space controls, holding the preceding pole on an optional transition.
 * @param binding Static configuration and optional keyframes.
 * @param time Requested frame.
 * @return Goal for the current solve.
 */
IKTarget TargetAt(const IKBinding& binding, double time) {
    const auto& keys = *binding.keys_;
    if (keys.empty()) {
        return binding.constraint_.target_;
    }
    const auto right = keys.lower_bound(time);
    if (right == keys.end()) {
        return keys.rbegin()->second;
    }
    if (right == keys.begin() || right->first == time) {
        return right->second;
    }
    const auto   left = std::prev(right);
    const double t    = Fraction(left->first, right->first, time, left->second.interpolation_);
    if (t == 0) {
        return left->second;
    }
    auto target       = left->second;
    target.influence_ = std::lerp(target.influence_, right->second.influence_, t);
    target.roll_      = glm::mix(target.roll_, right->second.roll_, t);
    target.position_  = glm::mix(target.position_, right->second.position_, t);
    if (target.pole_ && right->second.pole_) {
        target.pole_ = glm::mix(*target.pole_, *right->second.pole_, t);
    }
    return target;
}

namespace {

/**
 * @brief Rejects an unusable transform even if no mesh vertex uses this bone.
 * @param transform Bone frame under construction.
 * @return True for finite invertible transforms with distinct endpoints.
 */
bool ValidFrame(const BoneTransform& transform) {
    for (int i = 0; i < 4; ++i) {
        const auto& column = transform.deformation_[i];
        if (glm::any(glm::isnan(column)) || glm::any(glm::isinf(column))) {
            return false;
        }
    }
    const double length = glm::distance(transform.head_, transform.tail_);
    const double volume = glm::determinant(glm::dmat3(transform.matrix_));
    return length > 0 && std::isfinite(length) && volume > 0 && std::isfinite(volume);
}

/**
 * @brief Checks the rigid rotation assumption for an IK basis, allowing uniform scale.
 * @param matrix Posed frame.
 * @return True for an orthogonal basis of equal-length vectors.
 */
bool Uniform(const glm::dmat4& matrix) {
    const glm::dmat3 linear(matrix);
    const glm::dmat3 metric = glm::transpose(linear) * linear;
    const double     scale  = metric[0][0];
    for (int axis = 0; axis < 3; ++axis) {
        if (glm::length(metric[axis] - glm::dmat3(scale)[axis]) > 1e-10 * scale) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Evaluates one local transform using its already solved parent.
 * @param state Frozen bind frames.
 * @param id Bone to evaluate.
 * @param pose Authored local transform.
 * @param output Working bone array.
 * @return False for an unusable pose or singular transform.
 */
bool Forward(const State& state, BoneId id, const Pose& pose, std::span<BoneTransform> output) {
    if (!ValidPose(pose)) {
        return false;
    }
    const auto& bone  = state.bones_[id];
    const auto& rest  = state.frames_[id];
    auto&       posed = output[id];
    posed.rotation_   = Rotation(pose);
    posed.deformation_ =
        bone.parent_ == kNoBone ? glm::dmat4(1) : output[bone.parent_].deformation_;
    if (pose.translation_ != glm::dvec3(0) || pose.quaternion_ || pose.rotation_ != glm::dvec3(0) ||
        pose.scale_ != glm::dvec3(1)) {
        const auto local =
            glm::translate(glm::dmat4(1), pose.translation_) * glm::mat4_cast(posed.rotation_);
        posed.deformation_ *= rest * glm::scale(local, pose.scale_) * glm::inverse(rest);
    }
    posed.matrix_ = posed.deformation_ * rest;
    posed.head_   = glm::dvec3(posed.matrix_[3]);
    posed.tail_   = glm::dvec3(posed.deformation_ * glm::dvec4(bone.tail_, 1));
    return ValidFrame(posed);
}

/**
 * @brief Derives the normal from the requested controls even at full extension.
 * @param joints Solved points from root to tip.
 * @param target Mesh-local position and pole.
 * @return Unit normal for a well-defined limb plane, otherwise no roll constraint.
 */
std::optional<glm::dvec3> LimbPlane(std::span<const glm::dvec3> joints, const IKTarget& target) {
    if (joints.size() != 3 || !target.pole_) {
        return {};
    }
    const auto axis = joints.back() - joints.front();
    if (glm::length(axis) <= 1e-13 * glm::distance(joints[0], joints[1])) {
        return {};
    }
    const auto   side   = *target.pole_ - joints.front();
    const auto   normal = glm::cross(side, axis);
    const double length = glm::length(normal);
    if (!(length > 1e-12 * glm::length(side) * glm::length(axis))) {
        return {};
    }
    return normal / length;
}

/**
 * @brief Rotates a bone about its head using the bend plane or the shortest free swing.
 * @param rest Bind frame.
 * @param start Fixed head.
 * @param end Desired tip.
 * @param plane Unit normal of the pole plane, when defined.
 * @param roll Rest roll plus the animated offset about the new length axis.
 * @param bone FK transform evaluated with the solved parent.
 * @return True for a valid result.
 */
bool Aim(
    const glm::dmat4&                rest,
    const glm::dvec3&                start,
    const glm::dvec3&                end,
    const std::optional<glm::dvec3>& plane,
    double                           roll,
    BoneTransform&                   bone) {
    const glm::dmat3 basis(bone.matrix_);
    const auto       desired     = glm::normalize(end - start);
    const auto       orientation = glm::normalize(glm::quat_cast(basis / glm::length(basis[1])));
    glm::dmat3       solved;
    if (plane) {
        /*
         * The pole determines both transverse axes. A shortest swing alone loses
         * the roll when the solved direction crosses the antipode of the FK axis.
         */
        const auto x = glm::normalize(glm::cross(desired, *plane));
        solved       = glm::dmat3(x, desired, glm::cross(x, desired));
        if (roll != 0) {
            solved *= glm::mat3_cast(glm::angleAxis(roll, glm::dvec3(0, 1, 0)));
        }
        bone.rotation_ =
            glm::normalize(bone.rotation_ * glm::conjugate(orientation) * glm::quat_cast(solved));
        solved *= glm::length(basis[1]);
    } else {
        const auto   axis   = glm::normalize(basis[1]);
        const auto   cross  = glm::cross(axis, desired);
        const double sine   = glm::length(cross);
        const double cosine = glm::dot(axis, desired);

        /*
         * A half turn has infinitely many axes. Keep the transverse bind direction
         * fixed so random access and reverse playback agree at this singularity.
         */
        glm::dquat swing(1, 0, 0, 0);
        if (sine > 1e-14) {
            swing = glm::angleAxis(std::atan2(sine, cosine), cross / sine);
        } else if (cosine < 0) {
            swing = glm::angleAxis(std::numbers::pi, glm::normalize(basis[0]));
        }
        bone.rotation_ =
            glm::normalize(bone.rotation_ * glm::conjugate(orientation) * swing * orientation);
        solved = glm::mat3_cast(swing) * basis;
    }
    bone.matrix_      = glm::dmat4(solved);
    bone.matrix_[3]   = glm::dvec4(start, 1);
    bone.deformation_ = bone.matrix_ * glm::inverse(rest);
    bone.tail_ =
        start + glm::normalize(glm::dvec3(bone.matrix_[1])) * glm::distance(bone.head_, bone.tail_);
    bone.head_ = start;
    return ValidFrame(bone);
}

/**
 * @brief Solves one connected chain and reconstructs rotations before evaluating side branches.
 * @param state Bind definitions.
 * @param poses Sampled FK input.
 * @param chain Driven bone IDs, in parent order.
 * @param constraint Constraint with sampled target.
 * @param output Private working palette.
 * @return Solver result or an unsupported pose diagnostic.
 */
Result Resolve(
    const State&             state,
    std::span<const Pose>    poses,
    std::span<const BoneId>  chain,
    const IKConstraint&      constraint,
    std::span<BoneTransform> output) {
    const double influence = constraint.target_.influence_;
    if (influence == 0) {
        for (const auto id : chain) {
            if (!Forward(state, id, poses[id], output)) {
                return {Status::INVALID};
            }
        }
        return {};
    }
    /*
     * The common one- and two-bone solves require no per-chain heap allocation.
     */
    std::array<glm::dvec3, 3> limb;
    std::vector<glm::dvec3>   storage;
    if (chain.size() > 2) {
        storage.resize(chain.size() + 1);
    }
    const std::span<glm::dvec3> joints(
        chain.size() > 2 ? storage.data() : limb.data(), chain.size() + 1);
    for (size_t i = 0; i < chain.size(); ++i) {
        const auto id = chain[i];
        if ((i && poses[id].translation_ != glm::dvec3(0)) ||
            !Forward(state, id, poses[id], output) || !Uniform(output[id].matrix_)) {
            return {Status::INVALID};
        }
        if (i == 0) {
            joints.front() = output[id].head_;
        }
        joints[i + 1] = output[id].tail_;
    }
    const auto reference = glm::normalize(glm::dvec3(output[chain.front()].matrix_[0]));
    const auto result    = Solve(joints, constraint, reference);
    if (!result) {
        return result;
    }
    const auto plane = LimbPlane(joints, constraint.target_);
    for (size_t i = 0; i < chain.size(); ++i) {
        const auto   id   = chain[i];
        const double roll = plane ? state.bones_[id].roll_ + constraint.target_.roll_[i] : 0;
        if ((i && !Forward(state, id, poses[id], output)) ||
            !Aim(state.frames_[id], joints[i], joints[i + 1], plane, roll, output[id])) {
            return {Status::INVALID};
        }
    }
    /*
     * Verify the reconstructed rigid frames as well as the temporary joint
     * solution. The caller consumes the actual tail for picking and skinning.
     */
    const auto&  tail     = output[chain.back()].tail_;
    const double residual = glm::distance(tail, constraint.target_.position_);
    if (!std::isfinite(residual) || glm::distance(tail, joints.back()) > constraint.tolerance_ ||
        (!constraint.clamp_ && residual > constraint.tolerance_)) {
        return {Status::NOT_CONVERGED, UINT32_MAX, residual};
    }
    if (influence < 1) {
        /*
         * Blend local rotations, then rebuild parent-first. Interpolating joint
         * positions directly would shorten the bones and detach side branches.
         */
        for (const auto id : chain) {
            Pose pose        = poses[id];
            pose.quaternion_ = glm::slerp(Rotation(pose), output[id].rotation_, influence);
            if (!Forward(state, id, pose, output)) {
                return {Status::INVALID};
            }
        }
        return {
            Status::OK,
            UINT32_MAX,
            glm::distance(output[chain.back()].tail_, constraint.target_.position_)};
    }
    return {Status::OK, UINT32_MAX, residual};
}

// A target may be indexed after its owner or driven by an entire IK chain.
// Collapse each chain to a single node. Use an explicit stack for deep rigs.
Result FollowOrder(
    const State&                         state,
    const std::vector<const IKBinding*>& owners,
    std::vector<BoneId>&                 order) {
    const auto n    = state.bones_.size();
    auto       root = [&](BoneId i) {
        return owners.empty() || !owners[i] ? i : owners[i]->chain_->front();
    };
    for (auto& [id, f] : state.follows_) {
        if (id >= n || f.target_ >= n || f.mode_ < Follow::Mode::AIM ||
            f.mode_ > Follow::Mode::HOLD || !(f.influence_ >= 0 && f.influence_ <= 1) ||
            !(std::abs(glm::length(f.rotation_) - 1.) < 1e-8) ||
            !std::isfinite(glm::length(f.offset_))) {
            return {Status::INVALID};
        }
        const auto& bone = state.bones_[id];
        if ((!owners.empty() && owners[id]) ||
            (f.mode_ == Follow::Mode::HOLD && !bone.keep_offset_ && bone.parent_ != kNoBone &&
             bone.head_ == state.bones_[bone.parent_].tail_)) {
            return {Status::CONFLICT};
        }
    }
    std::vector<uint8_t>                 mark(n);
    std::vector<std::pair<BoneId, bool>> stack;
    order.reserve(n);
    for (BoneId i = 0; i < n; ++i) {
        if (mark[i] || root(i) != i) {
            continue;
        }
        stack.emplace_back(i, false);
        while (!stack.empty()) {
            auto [id, exit] = stack.back();
            stack.pop_back();
            if (exit) {
                mark[id] = 2;
                order.push_back(id);
                continue;
            }
            if (mark[id] == 2) {
                continue;
            }
            if (mark[id]) {
                return {Status::CONFLICT};
            }
            mark[id] = 1;
            stack.emplace_back(id, true);
            if (auto it = state.follows_.find(id); it != state.follows_.end()) {
                stack.emplace_back(root(it->second.target_), false);
            }
            if (auto parent = state.bones_[id].parent_; parent != kNoBone) {
                stack.emplace_back(root(parent), false);
            }
        }
    }
    return {};
}

// Evaluate in mesh coordinates, then recover the owner's local channels.
// Reject sheared reference frames instead of publishing a bad quaternion.
bool Drive(
    const State&             state,
    BoneId                   id,
    const Follow&            f,
    Pose                     pose,
    std::span<BoneTransform> output) {
    if (f.influence_ == 0) {
        return true;
    }
    auto base = state.frames_[id];
    if (auto parent = state.bones_[id].parent_; parent != kNoBone) {
        base = output[parent].deformation_ * base;
    }
    if (!Uniform(base)) {
        return false;
    }
    const auto& target   = output[f.target_];
    const auto& current  = output[id];
    auto        rotation = [](const glm::dmat4& matrix) {
        return glm::normalize(
            glm::quat_cast(glm::dmat3(matrix) / glm::length(glm::dvec3(matrix[0]))));
    };
    glm::dquat desired;
    if (f.mode_ == Follow::Mode::AIM) {
        auto d = target.head_ - current.head_;
        if (glm::length(d) < 1e-12) {
            return false;
        }
        const auto   a     = glm::normalize(current.tail_ - current.head_);
        const auto   b     = glm::normalize(d);
        const double w     = 1. + glm::dot(a, b);
        const auto   delta = w > 1e-12
                                 ? glm::normalize(glm::dquat(w, glm::cross(a, b)))
                                 : glm::dquat(0., glm::normalize(glm::dvec3(current.matrix_[0])));
        desired = glm::conjugate(rotation(base)) * delta * rotation(base) * current.rotation_;
    } else {
        if (!Uniform(target.matrix_)) {
            return false;
        }
        auto q  = rotation(target.matrix_);
        desired = glm::conjugate(rotation(base)) * q * f.rotation_;
        if (f.mode_ == Follow::Mode::HOLD) {
            const auto p      = target.head_ + q * f.offset_;
            pose.translation_ = glm::mix(
                pose.translation_, glm::dvec3(glm::inverse(base) * glm::dvec4(p, 1)), f.influence_);
        }
    }
    pose.quaternion_ =
        glm::normalize(glm::slerp(current.rotation_, glm::normalize(desired), f.influence_));
    return Forward(state, id, pose, output);
}

}

/**
 * @brief Computes the entire skeleton from authored channels and nonoverlapping chains.
 * @param state Bone definitions and target tracks.
 * @param poses Current local FK channels, one per bone.
 * @param frame Time for sampling IK tracks, or no value for the current editor controls.
 * @param output Private output workspace.
 * @return Largest endpoint residual, or a failure with no published changes.
 */
Result SolvePose(
    const State&                state,
    std::span<const Pose>       poses,
    std::optional<double>       frame,
    std::vector<BoneTransform>& output) {
    const size_t count = state.bones_.size();
    output.resize(count);

    /*
     * Each driven bone points into immutable storage owned by this state.
     * Disabled chains do not reserve their bones, so another chain may drive them.
     */
    std::vector<const IKBinding*> owners;
    if (!state.constraints_.empty()) {
        owners.resize(count);
    }
    for (const auto& [tip, binding] : state.constraints_) {
        if (!binding.constraint_.enabled_) {
            continue;
        }
        for (const BoneId id : *binding.chain_) {
            if (owners[id]) {
                return {Status::CONFLICT};
            }
            owners[id] = &binding;
        }
    }

    /*
     * Resolve a chain as soon as its root is visited. A sibling can be indexed
     * before the tip and must still see its parent's final orientation.
     */
    Result              summary;
    std::vector<BoneId> order;
    const bool          linked = !state.follows_.empty();
    if (linked) {
        if (auto r = FollowOrder(state, owners, order); !r) {
            return r;
        }
    }
    for (BoneId i = 0; i < (linked ? order.size() : count); ++i) {
        const auto id = linked ? order[i] : i;
        if (owners.empty() || !owners[id]) {
            if (!Forward(state, id, poses[id], output)) {
                return {Status::INVALID};
            }
            if (linked) {
                const auto it = state.follows_.find(id);
                if (it != state.follows_.end()) {
                    auto f = it->second;
                    if (frame) {
                        f.influence_ = f.At(*frame);
                    }
                    if (!f.keys_ || !(f.influence_ >= 0 && f.influence_ <= 1) ||
                        !Drive(state, id, f, poses[id], output)) {
                        return {Status::INVALID};
                    }
                }
            }
            continue;
        }
        const auto& binding = *owners[id];
        const auto& chain   = *binding.chain_;
        if (chain.front() != id) {
            continue;
        }
        auto constraint    = binding.constraint_;
        constraint.target_ = frame ? TargetAt(binding, *frame) : binding.control_;
        const auto result  = Resolve(state, poses, chain, constraint, output);
        if (!result) {
            return result;
        }
        summary.distance_ = std::max(summary.distance_, result.distance_);
    }
    return summary;
}

/**
 * @brief Builds the skeleton cache of an unpublished version.
 * @param state Candidate binding and channels.
 * @return Solver result with the maximum endpoint residual.
 */
Result UpdatePose(State& state) {
    auto       frames = std::make_shared<std::vector<BoneTransform>>();
    const auto result = SolvePose(state, state.pose_, std::nullopt, *frames);
    if (result) {
        state.evaluated_ = std::move(frames);
    }
    return result;
}

}
