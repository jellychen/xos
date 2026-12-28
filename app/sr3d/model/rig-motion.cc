/** @file rig-motion.cc
 * @brief Sample a bounded, sliding window of poses. No playback or preview mutations.
 */
#include "rig-motion.h"
#include <algorithm>
#include <cmath>
#include <set>

namespace XOS::Sr3d::Detail {
namespace R = TS::Rig;

void RigMotion::Describe(RigView& v, const R::Session& s) {
    v.motion_.reset();
    v.prev_pose_ = v.next_pose_ = -1;
    if (!v.Posing() || v.Sequence() || !v.tracks_) {
        frames_.clear();
        return;
    }
    if (source_.lock() != v.tracks_) {
        frames_.clear();
        source_ = v.tracks_;
    }
    if ((!v.path_ && !v.ghosts_) || v.hidden_) {
        if (!v.hidden_) {
            frames_.clear();
        }
        return;
    }
    // The active tip also follows its ancestors and any IK chain that drives them.
    std::vector<bool> follows(v.bones_.size());
    std::vector<int>  pending{v.active_};
    std::vector<int>  tips(follows.size(), -1);
    for (size_t i = 0; i < follows.size(); ++i) {
        if (auto ik = s.GetIK(i); ik && ik->enabled_) {
            tips[ik->root_] = int(i);
        }
    }
    while (!pending.empty()) {
        auto i = pending.back();
        pending.pop_back();
        if (i < 0 || follows[i]) {
            continue;
        }
        follows[i] = true;
        pending.push_back(v.bones_[i].parent_);
        pending.push_back(v.bones_[i].target_);
        pending.push_back(tips[i]);
    }
    std::set<int> marks;
    for (size_t i = 0; i < follows.size(); ++i) {
        if (follows[i]) {
            auto& lane = v.tracks_->at(i);
            auto  next = std::ranges::upper_bound(lane, v.frame_);
            if (next != lane.end() && *next <= v.end_ &&
                (v.next_pose_ < 0 || *next < v.next_pose_)) {
                v.next_pose_ = *next;
            }
            auto prev = std::ranges::lower_bound(lane, v.frame_);
            if (prev != lane.begin()) {
                v.prev_pose_ = std::max(v.prev_pose_, *std::prev(prev));
            }
            if (v.path_) {
                auto begin = std::ranges::lower_bound(lane, v.frame_ - 60);
                marks.insert(begin, std::ranges::upper_bound(lane, v.frame_ + 60));
            }
        }
    }
    // Prefer the animator's own poses to incidental motion from a keyed parent.
    const auto& active = (*v.tracks_)[v.active_];
    if (!active.empty()) {
        auto earlier = std::ranges::lower_bound(active, v.frame_);
        auto later   = std::ranges::upper_bound(active, v.frame_);
        if (earlier != active.begin()) {
            v.prev_pose_ = *std::prev(earlier);
        }
        if (later != active.end() && *later <= v.end_) {
            v.next_pose_ = *later;
        }
        if (v.path_) {
            marks.clear();
            marks.insert(
                std::ranges::lower_bound(active, v.frame_ - 60),
                std::ranges::upper_bound(active, v.frame_ + 60));
        }
    }
    const int lo = std::max(0, v.frame_ - 60), hi = std::min(v.end_, v.frame_ + 60);
    std::erase_if(frames_, [&](auto& slot) {
        return (!v.path_ || slot.first < lo || slot.first > hi) && slot.first != v.prev_pose_ &&
               slot.first != v.next_pose_;
    });
    using Guide   = Nerion::MotionGuide;
    auto motion   = std::make_shared<Guide>();
    motion->time_ = v.frame_;
    auto sample   = [&](int frame) -> const std::vector<Guide::Segment>& {
        auto [it, added] = frames_.try_emplace(frame);
        auto& segments   = it->second;
        if (added) {
            std::vector<R::BoneTransform> posed;
            if (s.Sample(frame, posed)) {
                segments.reserve(posed.size());
                for (const auto& b : posed) {
                    segments.push_back({b.head_, b.tail_, false});
                }
            }
        }
        return segments;
    };
    if (v.path_) {
        motion->path_.reserve(hi - lo + 1);
        for (int f = lo; f <= hi; ++f) {
            const auto& pose = sample(f);
            if (!pose.empty()) {
                motion->path_.push_back({pose[v.active_].tail_, f, marks.contains(f)});
            }
        }
    }
    if (v.ghosts_) {
        auto ghost = [&](int at, auto& dest) {
            if (at < 0) {
                return;
            }
            dest = sample(at);
            if (!dest.empty()) {
                dest[v.active_].active_ = true;
            }
        };
        ghost(v.prev_pose_, motion->past_);
        ghost(v.next_pose_, motion->future_);
    }
    v.motion_ = std::move(motion);
}

namespace {
// Endpoints are strictly on either side of the playhead, even when editing a key.
template <class T, class Keyed>
auto Neighbors(const T& track, double frame, Keyed keyed) {
    auto lo = track.lower_bound(frame);
    while (lo != track.begin()) {
        --lo;
        if (keyed(lo->second)) {
            break;
        }
    }
    auto hi = track.upper_bound(frame);
    while (hi != track.end() && !keyed(hi->second)) {
        ++hi;
    }
    if (lo == track.end() || lo->first >= frame || !keyed(lo->second)) {
        lo = track.end();
    }
    return std::pair{lo, hi};
}

template <class T>
auto Neighbors(const T& track, double frame) {
    return Neighbors(track, frame, [](const auto&) { return true; });
}

template <class T>
T Mix(const T& a, const T& b, double t) {
    return a + (b - a) * t;
}

glm::dquat Mix(const glm::dquat& a, const glm::dquat& b, double t) {
    return glm::normalize(glm::slerp(a, b, t));
}

struct Blend {
    RigTweenMode mode;
    double       factor, frame;

    template <class T>
    T operator()(const T& from, const T& current, const T& to, double a, double b) const {
        if (mode == RigTweenMode::BREAKDOWN) {
            return Mix(from, to, factor);
        }
        if (mode == RigTweenMode::NEIGHBOR) {
            return Mix(current, factor < 0 ? from : to, std::abs(factor));
        }
        auto line = Mix(from, to, (frame - a) / (b - a));
        return Mix(current, line, mode == RigTweenMode::PUSH ? -factor : factor);
    }
};
}

bool RigTween::Begin(const RigView& v, const R::Session& s) {
    base_ = s.CaptureClip();
    affected_.clear();
    for (int i : v.selected_) {
        const auto& track     = *base_.keys_[i];
        bool        available = false;
        for (int axis = 0; axis < 9 && !available; ++axis) {
            auto [a, b] = Neighbors(
                track, base_.frame_, [&](const auto& p) { return p.Handle(axis).keyed_; });
            available = a != track.end() && b != track.end();
        }
        if (auto it = base_.goals_.find(i);
            it != base_.goals_.end() && it->second.constraint_.enabled_ && it->second.keys_) {
            const auto& goals = *it->second.keys_;
            auto [a, b]       = Neighbors(goals, base_.frame_);
            available |= a != goals.end() && b != goals.end();
        }
        if (available) {
            affected_.push_back(i);
        }
    }
    return !affected_.empty();
}

R::Result RigTween::Preview(R::Session& session, RigTweenMode mode, double amount) const {
    Blend blend{mode, amount, base_.frame_};
    auto  clip = base_;
    for (auto i : affected_) {
        const auto& track = *base_.keys_[i];
        auto&       p     = clip.pose_[i];
        for (int axis = 0; axis < 9; ++axis) {
            auto [a, b] = Neighbors(
                track, base_.frame_, [&](const auto& key) { return key.Handle(axis).keyed_; });
            if (a == track.end() || b == track.end()) {
                continue;
            }
            const auto& from = a->second;
            const auto& to   = b->second;
            if (axis == 3 && (from.quaternion_ || to.quaternion_ || p.quaternion_) &&
                !from.curves_ && !to.curves_) {
                auto rotation = [](const auto& key) {
                    return key.quaternion_.value_or(glm::dquat(key.rotation_));
                };
                p.quaternion_ =
                    blend(rotation(from), rotation(p), rotation(to), a->first, b->first);
                axis = 5;
                continue;
            }
            double value =
                blend(from.Channel(axis), p.Channel(axis), to.Channel(axis), a->first, b->first);
            p.SetChannel(axis, axis < 6 ? value : std::max(.001, value));
        }
        if (auto it = clip.goals_.find(i);
            it != clip.goals_.end() && it->second.constraint_.enabled_ && it->second.keys_) {
            const auto& goals = *it->second.keys_;
            auto [a, b]       = Neighbors(goals, base_.frame_);
            if (a == goals.end() || b == goals.end()) {
                continue;
            }
            auto&       g    = it->second.control_;
            const auto &from = a->second, &to = b->second;
            g.position_  = blend(from.position_, g.position_, to.position_, a->first, b->first);
            g.roll_      = blend(from.roll_, g.roll_, to.roll_, a->first, b->first);
            g.influence_ = std::clamp(
                blend(from.influence_, g.influence_, to.influence_, a->first, b->first), 0., 1.);
            if (g.pole_ && from.pole_ && to.pole_) {
                g.pole_ = blend(*from.pole_, *g.pole_, *to.pole_, a->first, b->first);
            }
        }
    }
    return session.SetClip(clip);
}
}
