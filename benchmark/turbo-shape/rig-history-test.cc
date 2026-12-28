/**
 * @file rig-history-test.cc
 * @brief Exercises versioned IK and FK edits against a separate planar arm and timeline.
 */

#include "rig/rig.h"
#include "soup/embedded/shapes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <source_location>
#include <stdexcept>
#include <vector>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Rig;
using Point = glm::dvec3;

/**
 * @brief Fixed seed and failing editor operation for exact replay in release builds.
 */
constexpr uint32_t kSeed = 0x71a54d29;
uint32_t           step = 0, action = 0;

/**
 * @brief Independent timeline and retained evidence for one successful publication.
 */
struct Version {
    /**
     * @brief Authored lower-bone rotation and tip control. The pole stays on +X.
     */
    double frame_ = 0, angle_ = 0;
    Point  target_{0, 1, 0};
    bool   bound_ = false, enabled_ = false;

    /**
     * @brief Private reference keys independent of the session's shared track storage.
     */
    std::map<double, double> angles_;
    std::map<double, Point>  targets_;

    /**
     * @brief Published identities and exact vertex values for undo and redo.
     */
    Snapshot                       snapshot_;
    std::shared_ptr<const Track>   poses_;
    std::shared_ptr<const IKTrack> goals_;
    std::vector<glm::vec3>         vertices_;
};

/**
 * @brief Checks an invariant independently of NDEBUG.
 * @param valid Required condition.
 * @param site Original assertion location.
 * @throws std::runtime_error On the first failing transition.
 */
void Check(bool valid, std::source_location site = std::source_location::current()) {
    if (!valid) {
        std::fprintf(
            stderr,
            "Rig history seed %u step %u action %u line %u\n",
            kSeed,
            step,
            action,
            site.line());
        throw std::runtime_error("Rig history invariant failed");
    }
}

/**
 * @brief Requires a successful edit and preserves its exact failing call site.
 * @param result Session operation outcome.
 * @param site Original call site.
 * @throws std::runtime_error On unexpected rejection.
 */
void Check(Result result, std::source_location site = std::source_location::current()) {
    if (!result) {
        std::fprintf(stderr, "Status %d distance %.12g\n", int(result.status_), result.distance_);
        Check(false, site);
    }
}

/**
 * @brief Verifies retained history independently of UI command availability.
 * @param rig Session under test.
 * @param undo Expected predecessors.
 * @param redo Expected successors.
 */
void CheckCounts(const Session& rig, size_t undo, size_t redo) {
    Check(rig.UndoCount() == undo && rig.RedoCount() == redo);
    Check(rig.HistoryCount() == undo + redo && rig.HistoryCount() <= 64);
}

/** @brief Replacing an action preserves binding data and invalidates only successful samples. */
void SwapClip() {
    Session rig;
    Soup    cube;
    SoupShapes::Cube(&cube, 1, 1, 1);
    const std::array<Bone, 1> bones{{{"Root"}}};
    Check(rig.Bind(cube, bones));
    auto blank = rig.CaptureClip();
    Pose pose;
    pose.translation_.x = 2;
    Check(rig.KeyPose(0, 2, pose));
    rig.SetPlaybackCache(64 * 1024);
    Check(rig.SetFrame(2));
    auto       keyed          = rig.CaptureClip();
    const auto saved          = rig.TakeSnapshot();
    const auto preview        = rig.Preview();
    const auto cache          = rig.PlaybackBytes();
    const auto history        = rig.UndoCount();
    auto       invalid        = keyed;
    invalid.pose_[0].scale_.x = 0;
    Check(!rig.SetClip(invalid));
    invalid = keyed;
    invalid.keys_[0].reset();
    Check(!rig.SetClip(invalid));
    invalid           = keyed;
    invalid.goals_[4] = {};
    Check(!rig.SetClip(invalid));
    invalid        = keyed;
    invalid.frame_ = std::numeric_limits<double>::infinity();
    Check(!rig.SetClip(invalid));
    Check(rig.TakeSnapshot() == saved && rig.Preview() == preview && rig.PlaybackBytes() == cache);
    CheckCounts(rig, history, 0);
    Check(rig.Lock(0, true));
    const auto rest = rig.Rest();
    Check(rig.SetClip(blank));
    Check(rig.IsLocked(0) && rig.Rest() == rest && rig.PlaybackBytes() == 0);
    Check(rig.SetFrame(2));
    Check(rig.GetPose(0)->translation_.x == 0 && rig.GetKeys(0)->empty());
    Check(rig.Undo() && rig.GetKeys(0) == keyed.keys_[0] && rig.IsLocked(0));
    Check(rig.Redo() && rig.GetKeys(0)->empty());
    Check(rig.SetClip(keyed));
    Check(rig.Frame() == 2 && rig.GetPose(0)->translation_.x == 2 && rig.Rest() == rest);
}

/**
 * @brief Checks prefix removal, weak ownership, pinned snapshots and the redo branch.
 */
void TrimHistory() {
    Session rig;
    CheckCounts(rig, 0, 0);
    Check(rig.RemoveOldestHistory() == 0);
    Soup cube;
    SoupShapes::Cube(&cube, 1, 1, 1);
    const std::array<Bone, 1> bones{{{"Root"}}};
    Check(rig.Bind(cube, bones));
    const auto pinned = rig.TakeSnapshot();
    const auto move   = [&](double x) {
        Pose pose;
        pose.translation_.x = x;
        Check(rig.KeyPose(0, 0, pose));
    };
    move(1);
    const std::weak_ptr<const void> first = rig.TakeSnapshot();
    move(2);
    const auto second = rig.TakeSnapshot();
    move(3);
    move(4);
    const auto fourth = rig.TakeSnapshot();
    Check(rig.Undo());
    rig.SetPlaybackCache(64 * 1024);
    Check(rig.SetFrame(3.5));
    const auto shown = rig.Preview();
    const auto saved = rig.TakeSnapshot();
    const auto bytes = rig.PlaybackBytes();
    Check(bytes > 0 && rig.RemoveOldestHistory(0) == 0);
    CheckCounts(rig, 3, 1);

    /*
     * An active editor operation can still query the committed counts. Neither
     * cancellation nor a rejected trim may change the existing history.
     */
    Check(rig.BeginEdit());
    move(5);
    CheckCounts(rig, 3, 1);
    Check(rig.RemoveOldestHistory(2) == 0);
    rig.CancelEdit();
    Check(rig.BeginStroke(0, {}));
    CheckCounts(rig, 3, 1);
    Check(rig.RemoveOldestHistory() == 0);
    rig.CancelStroke();
    Check(rig.SetFrame(3.5));
    const auto active = rig.TakeSnapshot();
    Check(rig.Preview() == shown && rig.PlaybackBytes() == bytes);
    Check(rig.RemoveOldestHistory() == 1 && !first.expired());
    CheckCounts(rig, 2, 1);
    Check(rig.RemoveOldestHistory() == 1 && first.expired());
    CheckCounts(rig, 1, 1);
    Check(rig.TakeSnapshot() == active && rig.Preview() == shown && rig.Frame() == 3.5);
    Check(rig.PlaybackBytes() == bytes && rig.ChangedWeights(saved).empty());

    /*
     * The nearest predecessor and all successors must retain their exact order.
     * A large request may consume the entire past, never a future step.
     */
    Check(rig.Undo() && rig.TakeSnapshot() == second && !rig.Undo());
    CheckCounts(rig, 0, 2);
    Check(rig.RemoveOldestHistory() == 0);
    Check(rig.Redo() && rig.TakeSnapshot() == active);
    Check(rig.Redo() && rig.TakeSnapshot() == fourth);
    move(5);
    move(6);
    const auto sixth = rig.TakeSnapshot();
    Check(rig.Undo());
    CheckCounts(rig, 3, 1);
    Check(rig.RemoveOldestHistory(2) == 2);
    Check(rig.RemoveOldestHistory(std::numeric_limits<size_t>::max()) == 1);
    CheckCounts(rig, 0, 1);
    Check(rig.Redo() && rig.TakeSnapshot() == sixth);
    Check(rig.Rollback(pinned));
    Check(std::ranges::equal(cube.Vertices().View(), rig.Preview()->Vertices().View()));
    CheckCounts(rig, 2, 0);

    /*
     * Cross the automatic cap using grouped edits, then retain only the newest
     * predecessor. A subsequent edit must invalidate the remaining redo step.
     */
    for (size_t i = 1; i <= 70; ++i) {
        Check(rig.BeginEdit());
        move(double(i));
        Check(rig.EndEdit());
    }
    CheckCounts(rig, 64, 0);
    Check(rig.RemoveOldestHistory(63) == 63 && rig.Undo());
    Check(rig.GetPose(0)->translation_.x == 69 && !rig.Undo());
    CheckCounts(rig, 0, 1);
    move(71);
    CheckCounts(rig, 1, 0);
    Check(!rig.Redo());
    Check(rig.Bind(cube, bones));
    CheckCounts(rig, 0, 0);
}

/**
 * @brief Builds a planar position with an unambiguous right-hand elbow.
 * @param point Desired tip.
 * @return Control in rest mesh coordinates.
 */
IKTarget Control(const Point& point) {
    return {point, Point(2, 0, 0)};
}

/**
 * @brief Computes linear interpolation and constant endpoint extension.
 * @param keys Independent key map.
 * @param frame Subframe to evaluate.
 * @param fallback Unkeyed value.
 * @return Reference rotation or target position.
 */
template <typename T>
T At(const std::map<double, T>& keys, double frame, const T& fallback) {
    if (keys.empty()) {
        return fallback;
    }
    const auto next = keys.lower_bound(frame);
    if (next == keys.end()) {
        return keys.rbegin()->second;
    }
    if (next == keys.begin() || next->first == frame) {
        return next->second;
    }
    const auto   prev = std::prev(next);
    const double t    = (frame - prev->first) / (next->first - prev->first);
    return prev->second + (next->second - prev->second) * t;
}

/**
 * @brief Derives elbow and tip positions independently of the session's bone matrices.
 * @param bones Evaluated unit segments.
 * @param enabled Whether the IK control overrides the FK channels.
 * @param angle FK rotation around local Z in radians.
 * @param target Reachable tip with strictly positive Y.
 * @return Expected elbow and tip for the rigid mesh oracle.
 */
std::array<Point, 2>
CheckArm(std::span<const BoneTransform> bones, bool enabled, double angle, const Point& target) {
    Point elbow(0, 1, 0);
    Point tip = elbow + Point(-std::sin(angle), std::cos(angle), 0);
    if (enabled) {
        const double radius = glm::length(target);
        const double offset = std::sqrt(1 - radius * radius / 4) / radius;
        elbow               = 0.5 * target + offset * Point(target.y, -target.x, 0);
        tip                 = target;
    }
    Check(bones.size() == 2);
    Check(glm::length(bones[0].head_) < 1e-10);
    Check(glm::distance(bones[0].tail_, elbow) < 1e-10);
    Check(glm::distance(bones[1].head_, elbow) < 1e-10);
    Check(glm::distance(bones[1].tail_, tip) < 1e-10);
    return {elbow, tip};
}

/**
 * @brief Verifies that retained tracks have never been edited through shared storage.
 * @param version Current or historical version.
 */
void CheckKeys(const Version& version) {
    Check(version.poses_ && version.poses_->size() == version.angles_.size());
    for (const auto& [frame, angle] : version.angles_) {
        const auto& pose = version.poses_->at(frame);
        Check(pose.rotation_ == Point(0, 0, angle));
        Check(pose.translation_ == Point(0) && pose.scale_ == Point(1));
    }
    Check(bool(version.goals_) == version.bound_);
    if (version.bound_) {
        Check(version.goals_->size() == version.targets_.size());
        for (const auto& [frame, target] : version.targets_) {
            const auto& key = version.goals_->at(frame);
            Check(key.position_ == target && key.pole_ == Point(2, 0, 0));
        }
    }
}

/**
 * @brief Saves the published version and a detached copy of all deformed vertices.
 * @param rig Editor after a successful mutation.
 * @param version Reference state to associate with this immutable snapshot.
 */
void Capture(const Session& rig, Version& version) {
    Check(rig.TakeSnapshot() != version.snapshot_);
    version.snapshot_   = rig.TakeSnapshot();
    const auto vertices = rig.Preview()->Vertices().View();
    version.vertices_.assign(vertices.begin(), vertices.end());
}

/**
 * @brief Checks timeline identity, editable channels, joint coordinates and all skin vertices.
 * @param rig Editor under test.
 * @param version Independently tracked state with the expected published identities.
 * @param cube Original unmodified geometry.
 */
void Verify(const Session& rig, const Version& version, const Soup& cube) {
    Check(rig.TakeSnapshot() == version.snapshot_ && rig.Frame() == version.frame_);
    Check(rig.GetKeys(1) == version.poses_ && rig.GetIKKeys(1) == version.goals_);
    CheckKeys(version);
    const auto* definition = rig.GetIK(1);
    const auto* target     = rig.GetIKTarget(1);
    Check(bool(definition) == version.bound_ && bool(target) == version.bound_);
    if (version.bound_) {
        Check(definition->enabled_ == version.enabled_ && !definition->clamp_);
        Check(definition->root_ == 0 && definition->target_.position_ == Point(0, 1, 0));
        Check(glm::distance(target->position_, version.target_) < 1e-12);
        Check(target->pole_ == Point(2, 0, 0));
    }
    const auto* pose = rig.GetPose(1);
    Check(pose && glm::distance(pose->rotation_, Point(0, 0, version.angle_)) < 1e-12);
    const auto [elbow, tip] =
        CheckArm(rig.EvaluatedBones(), version.enabled_, version.angle_, version.target_);

    /*
     * The whole cube is bound to the lower segment. Its rest head is (0,1,0).
     * Local +Y follows the forearm. Local +X is its clockwise perpendicular.
     */
    const auto  mesh = rig.Preview();
    const Point y    = tip - elbow, x(y.y, -y.x, 0);
    Check(std::ranges::equal(mesh->Vertices().View(), version.vertices_));
    Check(std::ranges::equal(cube.Vertices().View(), rig.Rest()->Vertices().View()));
    Check(std::ranges::equal(cube.FacesIndices().View(), mesh->FacesIndices().View()));
    Check(std::ranges::equal(cube.FacesVerticesCount().View(), mesh->FacesVerticesCount().View()));
    for (uint32_t i = 0; i < cube.Vertices().Count(); ++i) {
        const auto weights = rig.GetWeights(i);
        Check(weights.size() == 1 && weights[0].bone_ == 1 && weights[0].weight_ == 1);
        const Point p        = cube.GetPosition(i);
        const Point expected = elbow + p.x * x + (p.y - 1) * y + Point(0, 0, p.z);
        Check(glm::distance(Point(mesh->GetPosition(i)), expected) < 5e-7);
    }
}

/**
 * @brief Advances a session and a reference history in lockstep.
 * @param rig Editor retaining a bounded undo stack.
 * @param current Reference version replaced by the restored one on success.
 * @param from Source history, possibly empty.
 * @param to Destination history.
 * @param redo True for forward traversal.
 */
void Restore(
    Session&             rig,
    Version&             current,
    std::deque<Version>& from,
    std::deque<Version>& to,
    bool                 redo) {
    const auto previous = rig.Preview();
    Check((redo ? rig.Redo() : rig.Undo()) == !from.empty());
    if (from.empty()) {
        CheckCounts(rig, redo ? to.size() : 0, redo ? 0 : to.size());
        Check(rig.Preview() == previous);
        return;
    }
    to.push_back(std::move(current));
    current = std::move(from.back());
    from.pop_back();
    CheckCounts(rig, redo ? to.size() : from.size(), redo ? from.size() : to.size());
}

/**
 * @brief Samples a clip in both time directions without advancing the editor.
 * @param rig Frozen session.
 * @param current Expected timeline and enabled state.
 * @param time Random frame in the editable interval.
 */
void Scrub(const Session& rig, const Version& current, double time) {
    std::vector<BoneTransform> sample;
    for (double frame : {time, -16.0, time + 0.125, 16.0, time}) {
        Check(rig.Sample(frame, sample));
        CheckArm(
            sample,
            current.enabled_,
            At(current.angles_, frame, 0.0),
            At(current.targets_, frame, Point(0, 1, 0)));
    }
    const auto retained = sample.data();
    Check(!rig.Sample(std::numeric_limits<double>::infinity(), sample));
    Check(sample.data() == retained);
    CheckArm(
        sample,
        current.enabled_,
        At(current.angles_, time, 0.0),
        At(current.targets_, time, Point(0, 1, 0)));
}

/**
 * @brief Exercises a drag transaction with a rejected step and optional cancellation.
 * @param rig Bound editor.
 * @param next Reference state to update only on commit.
 * @param goal Final target before rejection.
 * @param cancel Whether to discard both successful previews.
 */
void Drag(Session& rig, Version& next, const Point& goal, bool cancel) {
    Check(rig.BeginEdit());
    Check(rig.BeginEdit().status_ == Status::CONFLICT);
    Check(!rig.Undo() && !rig.Redo());
    Check(rig.Rollback(next.snapshot_).status_ == Status::CONFLICT);
    Check(rig.EnableIK(1, true));
    Check(rig.SetIKTarget(1, Control({0, 1.5, 0})));
    CheckArm(rig.EvaluatedBones(), true, next.angle_, {0, 1.5, 0});
    Check(rig.SetIKTarget(1, Control(goal)));
    const auto saved   = rig.TakeSnapshot();
    const auto preview = rig.Preview();
    Check(rig.SetIKTarget(1, Control({3, 0, 0})).status_ == Status::UNREACHABLE);
    Check(rig.TakeSnapshot() == saved && rig.Preview() == preview);
    CheckArm(rig.EvaluatedBones(), true, next.angle_, goal);
    if (cancel) {
        rig.CancelEdit();
    } else {
        Check(rig.EndEdit());
        next.enabled_ = true;
        next.target_  = goal;
    }
    Check(!rig.EndEdit());
}

/**
 * @brief Runs a seeded random state machine with depth overflow and long-lived snapshots.
 * @param bytes Budget for previously validated timeline results.
 */
void Run(size_t bytes) {
    Soup cube;
    SoupShapes::Cube(&cube, 1, 1, 1);
    const std::array<Bone, 2> bones{
        {{"Upper"}, {"Lower", {0, 1, 0}, {0, 2, 0}, 0}}
    };
    const std::vector<Weights> weights(
        cube.Vertices().Count(),
        Weights{
            {1, 1}
    });
    Session rig;
    Check(rig.Bind(cube, bones, weights));
    rig.SetPlaybackCache(bytes);

    Version current;
    current.poses_ = rig.GetKeys(1);
    Capture(rig, current);
    const auto             original = current;
    std::deque<Version>    undo, redo;
    std::vector<Version>   pins{original};
    std::mt19937           random(kSeed);
    constexpr uint32_t     kSteps        = 24000;
    constexpr size_t       kHistoryLimit = 64;
    std::array<size_t, 24> visits{};
    size_t                 recorded = 0, undone = 0, redone = 0;

    for (step = 0; step < kSteps; ++step) {
        action = random() % visits.size();
        if (!current.bound_ && action >= 4) {
            action = 4;
        }
        ++visits[action];
        const auto before = rig.Preview();
        if (action < 4) {
            if (action < 2) {
                undone += !undo.empty();
                Restore(rig, current, undo, redo, false);
            } else {
                redone += !redo.empty();
                Restore(rig, current, redo, undo, true);
            }
            Verify(rig, current, cube);
            continue;
        }

        /*
         * Times use a small discrete grid to force key replacement and collisions.
         * The control rectangle and its interpolants lie strictly within the arm's reach.
         */
        const double frame = (int(random() % 33) - 16) * 0.5;
        const double to    = (int(random() % 33) - 16) * 0.5;
        const double x     = (int(random() % 121) - 60) * 0.01;
        const double y     = 0.75 + (random() % 71) * 0.01;
        const Point  target(x, y, 0);
        Pose         pose;
        pose.rotation_.z = (int(random() % 101) - 50) * 0.01;
        Version next     = current;
        bool    changed  = true;
        switch (action) {
        case 4: {
            IKConstraint chain;
            chain.root_   = 0;
            chain.target_ = Control({0, 1, 0});
            Check(rig.SetIK(1, chain));
            next.enabled_ = next.bound_ = true;
            next.target_                = At(next.targets_, next.frame_, Point(0, 1, 0));
            if (!current.bound_) {
                next.goals_ = rig.GetIKKeys(1);
            }
            break;
        }
        case 5:
        case 6:
            Drag(rig, next, target, action == 6);
            changed = action == 5;
            break;
        case 7:
            next.enabled_ = !current.enabled_;
            Check(rig.EnableIK(1, next.enabled_));
            break;
        case 8:
            Check(rig.SetFrame(frame));
            next.frame_  = frame;
            next.angle_  = At(next.angles_, frame, 0.0);
            next.target_ = At(next.targets_, frame, Point(0, 1, 0));
            break;
        case 9:
            Scrub(rig, current, frame);
            changed = false;
            break;
        case 10:
        case 11:
        case 12:
        case 13: {
            if (action == 10) {
                Check(rig.KeyIK(1, frame, Control(target)));
                next.targets_[frame] = target;
            } else if (action == 11) {
                /*
                 * Interpolation formulas may round differently. Keying a displayed
                 * control must preserve its actual value exactly across all restores.
                 */
                const auto displayed = rig.GetIKTarget(1)->position_;
                Check(glm::distance(displayed, next.target_) < 1e-12);
                Check(rig.KeyIK(1));
                next.targets_[next.frame_] = displayed;
            } else if (next.targets_.empty()) {
                Check(!rig.DeleteIKKey(1, frame));
                changed = false;
            } else {
                const auto key = std::next(next.targets_.begin(), random() % next.targets_.size());
                if (action == 12) {
                    Check(rig.DeleteIKKey(1, key->first));
                    next.targets_.erase(key);
                } else if (next.targets_.contains(to)) {
                    Check(rig.MoveIKKey(1, key->first, to).status_ == Status::CONFLICT);
                    changed = false;
                } else {
                    Check(rig.MoveIKKey(1, key->first, to));
                    next.targets_[to] = key->second;
                    next.targets_.erase(key);
                }
            }
            if (changed) {
                next.goals_ = rig.GetIKKeys(1);
                Check(next.goals_ != current.goals_);
                next.target_ = At(next.targets_, next.frame_, Point(0, 1, 0));
            }
            break;
        }
        case 14:
            Check(rig.SetPose(1, pose));
            next.angle_ = pose.rotation_.z;
            break;
        case 15:
        case 16:
        case 17: {
            if (action == 15) {
                Check(rig.KeyPose(1, frame, pose));
                next.angles_[frame] = pose.rotation_.z;
            } else if (next.angles_.empty()) {
                Check(!rig.MoveKey(1, frame, to));
                changed = false;
            } else {
                const auto key = std::next(next.angles_.begin(), random() % next.angles_.size());
                if (action == 16) {
                    Check(rig.DeleteKey(1, key->first));
                    next.angles_.erase(key);
                } else if (next.angles_.contains(to)) {
                    Check(rig.MoveKey(1, key->first, to).status_ == Status::CONFLICT);
                    changed = false;
                } else {
                    Check(rig.MoveKey(1, key->first, to));
                    next.angles_[to] = key->second;
                    next.angles_.erase(key);
                }
            }
            if (changed) {
                next.poses_ = rig.GetKeys(1);
                Check(next.poses_ != current.poses_);
                next.angle_ = At(next.angles_, next.frame_, 0.0);
            }
            break;
        }
        case 18:
            next = pins[random() % pins.size()];
            Check(rig.Rollback(next.snapshot_));
            break;
        case 19:
            Check(rig.ClearIK(1));
            next.enabled_ = next.bound_ = false;
            next.goals_.reset();
            next.targets_.clear();
            break;
        case 20:
            Check(rig.EnableIK(1, next.enabled_));
            Check(!rig.SetFrame(std::numeric_limits<double>::quiet_NaN()));
            Check(!rig.KeyIK(kNoBone, frame, Control(target)));
            Check(!rig.DeleteKey(1, 100));
            changed = false;
            break;
        case 21:
            Check(
                rig.SetIKTarget(1, Control({4, 0, 0})).status_ ==
                (next.enabled_ ? Status::UNREACHABLE : Status::INVALID));
            changed = false;
            break;
        case 22:
            if (next.enabled_) {
                Check(rig.SetIKTarget(1, Control(target)));
                next.target_ = target;
            } else {
                Check(!rig.SetIKTarget(1, Control(target)));
                changed = false;
            }
            break;
        case 23:
            Check(rig.BeginEdit());
            Check(rig.EndEdit());
            changed = false;
            break;
        }

        CheckKeys(current);
        if (changed) {
            if (action != 8) {
                undo.push_back(std::move(current));
                if (undo.size() > kHistoryLimit) {
                    undo.pop_front();
                }
                redo.clear();
                ++recorded;
            }
            Capture(rig, next);
            current = std::move(next);
        } else {
            Check(rig.Preview() == before);
        }
        CheckCounts(rig, undo.size(), redo.size());
        Verify(rig, current, cube);
        if (step % 257 == 0) {
            pins.push_back(current);
        }
        CheckKeys(pins[random() % pins.size()]);
    }

    /*
     * Exhaust both ends of the bounded history, then restore a snapshot retained
     * before the first operation. A rebind would hide history or COW corruption.
     */
    for (bool forward : {false, true}) {
        auto& source      = forward ? redo : undo;
        auto& destination = forward ? undo : redo;
        while (!source.empty()) {
            Restore(rig, current, source, destination, forward);
            Verify(rig, current, cube);
        }
        Restore(rig, current, source, destination, forward);
        Verify(rig, current, cube);
    }
    for (auto& pin : pins) {
        Check(rig.Rollback(pin.snapshot_));
        pin.snapshot_ = rig.TakeSnapshot();
        Verify(rig, pin, cube);
    }
    Check(rig.Rollback(original.snapshot_));
    auto reset      = original;
    reset.snapshot_ = rig.TakeSnapshot();
    Verify(rig, reset, cube);
    Check(std::ranges::equal(cube.Vertices().View(), rig.Preview()->Vertices().View()));
    Check(std::ranges::all_of(visits, [](size_t hits) { return hits > 100; }));
    std::printf(
        "Rig history cache=%zu seed %u, %u steps, %zu edits, %zu undo, %zu redo, "
        "%zu drags, %zu cancelled, %zu samples, %zu pinned versions\n",
        bytes,
        kSeed,
        kSteps,
        recorded,
        undone,
        redone,
        visits[5],
        visits[6],
        5 * visits[9],
        pins.size());
}

}

/**
 * @brief Runs all history checks without requiring external fixture files.
 * @return Zero on complete success.
 */
int main() {
    SwapClip();
    TrimHistory();
    Run(0);
    Run(64 * 1024);
    return 0;
}
