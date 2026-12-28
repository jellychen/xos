/**
 * @file evaluate.cc
 * @brief Computes parent-relative poses, linear or dual quaternion skinning and pose corrections.
 */

#include "dual-quaternion.h"
#include "rig/animation/sampling.h"
#include "rig/state.h"

#include "base/parallel/parallel.h"

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

namespace XOS::TS::Rig::Detail {

namespace {

/**
 * @brief Rejects vectors unable to define a rest frame or a pose channel.
 * @param value Input components.
 * @return True for finite entries.
 */
bool Finite(const glm::dvec3& value) {
    return !glm::any(glm::isnan(value)) && !glm::any(glm::isinf(value));
}

/**
 * @brief Evaluates a compact smooth angular falloff in local rotation space.
 * @param shape Driver rotation and support radius.
 * @param pose Current local pose.
 * @return Unit peak at the captured pose and zero outside its support.
 */
double Activation(const Corrective& shape, const glm::dquat& pose) {
    const auto   delta = glm::conjugate(shape.rotation_) * pose;
    const double angle = 2 * std::atan2(std::hypot(delta.x, delta.y, delta.z), std::abs(delta.w));
    const double t     = std::max(0.0, 1 - angle / shape.radius_);
    return t * t * (3 - 2 * t);
}

}

/**
 * @brief Builds oriented rest transforms from +Y and local twist.
 * @param state Parent-first armature.
 * @return False for a bad segment or an unresolved ancestor.
 */
bool BuildFrames(State& state) {
    state.frames_.reserve(state.bones_.size());
    for (const auto& bone : state.bones_) {
        const auto   axis   = bone.tail_ - bone.head_;
        const double length = glm::length(axis);
        if ((bone.parent_ != kNoBone && bone.parent_ >= state.frames_.size()) ||
            !Finite(bone.head_) || !Finite(bone.tail_) || !std::isfinite(bone.roll_) ||
            !(length > 0 && std::isfinite(length))) {
            return false;
        }

        /*
         * Shortest rotation from +Y. At the antipode choose a deterministic half turn.
         */
        const auto   y      = axis / length;
        const double radial = std::hypot(y.x, y.z);
        glm::dmat4   frame(1);
        if (radial > 0) {
            frame = glm::rotate(
                frame, std::atan2(radial, y.y), glm::dvec3(y.z / radial, 0, -y.x / radial));
        } else if (y.y < 0) {
            frame[0][0] = frame[1][1] = -1;
        }
        frame    = glm::rotate(frame, bone.roll_, glm::dvec3(0, 1, 0));
        frame[3] = glm::dvec4(bone.head_, 1);
        state.frames_.push_back(frame);
    }
    return !state.frames_.empty();
}

/**
 * @brief Checks the supported local transform domain.
 * @param pose Local bone channels.
 * @return True for finite rotations and translations with positive scales.
 */
bool ValidPose(const Pose& pose) {
    if (pose.curves_) {
        for (const auto& shape : *pose.curves_) {
            for (const auto h : {shape.in_, shape.out_}) {
                if (!(h.x >= 0 && h.x <= 1 && std::isfinite(h.y))) {
                    return false;
                }
            }
        }
    }
    if (pose.quaternion_) {
        const double norm = glm::dot(*pose.quaternion_, *pose.quaternion_);
        if (!(norm > 0 && std::isfinite(norm))) {
            return false;
        }
    }
    return ValidInterpolation(pose.interpolation_) && Finite(pose.translation_) &&
           Finite(pose.rotation_) && Finite(pose.scale_) &&
           glm::all(glm::greaterThan(pose.scale_, glm::dvec3(0)));
}

/**
 * @brief Evaluates keyed channels at an arbitrary time with constant extrapolation.
 * @param keys Time-ordered pose keys for one bone.
 * @param frame Requested frame time.
 * @return Euler interpolation preserves revolutions. Quaternion keys select shortest-arc rotation.
 */
Pose Sample(const std::map<double, Pose>& keys, double frame) {
    if (keys.empty()) {
        return {};
    }
    auto right = keys.lower_bound(frame);
    if (right == keys.end()) {
        --right;
    }
    auto left = right;
    if (left != keys.begin() && left->first > frame) {
        --left;
    }
    const auto& a      = left->second;
    const auto& b      = right->second;
    Pose        sample = a;
    sample.curves_.reset();
    if (left != right) {
        const auto t        = Fraction(left->first, right->first, frame, a.interpolation_);
        sample.translation_ = glm::mix(a.translation_, b.translation_, t);
        sample.scale_       = glm::mix(a.scale_, b.scale_, t);
        if (a.quaternion_ || b.quaternion_) {
            sample.quaternion_ = glm::normalize(glm::slerp(Rotation(a), Rotation(b), t));
        } else {
            sample.rotation_ = glm::mix(a.rotation_, b.rotation_, t);
        }
    }
    if (!a.curves_ && !b.curves_) {
        return sample;
    }
    // Only edited channels need independent neighbors. Untouched tracks keep SLERP.
    for (int axis = 0; axis < 9; ++axis) {
        auto first = left, last = right;
        while (first != keys.begin() && !first->second.Handle(axis).keyed_) {
            --first;
        }
        while (last != keys.end() && !last->second.Handle(axis).keyed_) {
            ++last;
        }
        if (!first->second.Handle(axis).keyed_) {
            first = last;
        }
        if (last == keys.end()) {
            last = first;
        }
        if (first == keys.end()) {
            sample.SetChannel(axis, axis < 6 ? 0 : 1);
            continue;
        }
        auto from = first->second.Handle(axis), to = last->second.Handle(axis);
        if (first == left && last == right && ((!from.bezier_ && !to.bezier_) || first == last)) {
            continue;
        }
        // An isolated location or scale key must not change the shortest rotation arc.
        if (axis == 3 && (first->second.quaternion_ || last->second.quaternion_)) {
            bool intact = true;
            for (int i = 3; i < 6; ++i) {
                const auto a = first->second.Handle(i), b = last->second.Handle(i);
                intact &= a.keyed_ && b.keyed_ && !a.bezier_ && !b.bezier_;
            }
            for (auto it = first; intact && it != last;) {
                if (++it == last) {
                    break;
                }
                for (int i = 3; i < 6; ++i) {
                    intact &= !it->second.Handle(i).keyed_;
                }
            }
            if (intact) {
                auto rotation = Rotation(first->second);
                if (first != last) {
                    auto u =
                        Fraction(first->first, last->first, frame, first->second.interpolation_);
                    rotation = glm::normalize(glm::slerp(rotation, Rotation(last->second), u));
                }
                sample.quaternion_ = rotation;
                axis               = 5;
                continue;
            }
        }
        double x = first->second.Channel(axis), y = last->second.Channel(axis);
        auto   mode  = first->second.interpolation_;
        double value = x;
        if (first != last && mode != Interpolation::STEP) {
            if (!from.bezier_ && !to.bezier_) {
                value = std::lerp(x, y, Fraction(first->first, last->first, frame, mode));
            } else {
                const double u = Fraction(first->first, last->first, frame, Interpolation::LINEAR);
                auto         cubic = [](double a, double b, double c, double d, double t) {
                    auto mid = std::lerp(b, c, t);
                    return std::lerp(
                        std::lerp(std::lerp(a, b, t), mid, t),
                        std::lerp(mid, std::lerp(c, d, t), t),
                        t);
                };
                double lo = 0, hi = 1;
                for (int i = 0; i < 32; ++i) {
                    const auto mid = (lo + hi) * .5;
                    if (cubic(0, from.out_.x, 1 - to.in_.x, 1, mid) < u) {
                        lo = mid;
                    } else {
                        hi = mid;
                    }
                }
                auto slope = mode == Interpolation::LINEAR ? (y - x) / 3 : 0.;
                value      = cubic(
                    x,
                    x + (from.bezier_ ? from.out_.y : slope),
                    y + (to.bezier_ ? to.in_.y : -slope),
                    y,
                    (lo + hi) * .5);
            }
        }
        sample.SetChannel(axis, value);
    }
    return sample;
}

/**
 * @brief Applies the solved bone palette to rest vertices, then driver-local offsets.
 * @param state Frozen candidate state.
 * @param exclude Driver to omit when fitting an absolute target.
 * @param basis Optional output for the excluded driver's linear posed frame.
 * @return Candidate in Soup precision, subject to final solid inspection.
 */
std::shared_ptr<const Soup> Evaluate(const State& state, BoneId exclude, glm::dmat3* basis) {
    const auto&                                frames = *state.evaluated_;
    std::vector<std::pair<BoneId, glm::dmat3>> correctives;
    bool                                       moved = false;
    for (BoneId i = 0; i < frames.size(); ++i) {
        moved |= frames[i].deformation_ != glm::dmat4(1);
        const auto& shape = state.shapes_[i];
        if (i == exclude && basis) {
            *basis = glm::dmat3(frames[i].matrix_);
        } else if (shape.offsets_) {
            const double amount = Activation(shape, frames[i].rotation_);
            if (amount > 0) {
                correctives.emplace_back(i, glm::dmat3(frames[i].matrix_) * amount);
            }
        }
    }
    if (!moved && correctives.empty()) {
        return state.rest_;
    }

    /*
     * Each worker owns one output position. The sparse row order is identical in
     * serial and parallel builds. Never read back a previously deformed position.
     */
    std::vector<DualQuaternion> palette;
    if (state.skinning_ == Skinning::DUAL_QUATERNION) {
        palette.resize(frames.size());
        for (BoneId id = 0; id < frames.size(); ++id) {
            if (!MakeDual(frames[id], state.bones_[id].head_, palette[id])) {
                return nullptr;
            }
        }
    }
    auto mesh   = state.rest_->Duplicate();
    auto output = mesh->Vertices().View();
    Base::ParallelFor(output.size(), 1024, [&](size_t i) {
        const glm::dvec4 rest(state.rest_->GetPosition(i), 1);
        glm::dvec3       point(0);
        const auto&      row = state.rows_.Ref(i);
        if (row.size() == 1) {
            point = glm::dvec3(frames[row.front().bone_].deformation_ * rest);
        } else if (!palette.empty()) {
            point = DualBlend(glm::dvec3(rest), row, palette);
        } else {
            for (const auto& entry : row) {
                point += glm::dvec3(frames[entry.bone_].deformation_ * rest) * entry.weight_;
            }
        }
        for (const auto& [driver, basis] : correctives) {
            point += basis * (*state.shapes_[driver].offsets_)[i];
        }
        output[i] = glm::vec3(point);
    });
    RefreshNormals(*mesh);
    return mesh;
}

}
