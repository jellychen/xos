/**
 * @file rig-ik-test.cc
 * @brief Checks inverse kinematics against analytic geometry, animation and mesh invariants.
 */

#include "rig/rig.h"
#include "soup/doctor/doctor.h"
#include "soup/embedded/shapes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <numbers>
#include <source_location>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Rig;
using Point = glm::dvec3;

/**
 * @brief Keeps assertions active in optimized test runs.
 * @param valid Required invariant.
 * @param site Original call site.
 * @throws std::runtime_error If the invariant fails.
 */
void Check(bool valid, std::source_location site = std::source_location::current()) {
    if (!valid) {
        std::fprintf(stderr, "IK regression at %s:%u\n", site.file_name(), site.line());
        throw std::runtime_error("IK invariant failed");
    }
}

/**
 * @brief Reports the actual solver failure for an expected success.
 * @param result Candidate operation.
 * @param site Original call site.
 * @throws std::runtime_error For an unexpected rejection.
 */
void Check(Result result, std::source_location site = std::source_location::current()) {
    if (!result) {
        std::fprintf(stderr, "status %d distance %.12g\n", int(result.status_), result.distance_);
        Check(false, site);
    }
}

/**
 * @brief Rejects both excessive endpoint errors and nonfinite coordinates.
 * @param actual Evaluated point.
 * @param expected Independent geometric reference.
 * @param site Original call site.
 * @throws std::runtime_error For any error beyond the solver tolerance.
 */
void Near(
    const Point&         actual,
    const Point&         expected,
    std::source_location site = std::source_location::current()) {
    if (!(glm::distance(actual, expected) <= 2e-6)) {
        std::fprintf(
            stderr,
            "actual (%.9g, %.9g, %.9g) expected (%.9g, %.9g, %.9g)\n",
            actual.x,
            actual.y,
            actual.z,
            expected.x,
            expected.y,
            expected.z);
        Check(false, site);
    }
}

/**
 * @brief Creates one fixed-length chain constraint in mesh-local coordinates.
 * @param root First controlled bone.
 * @param target Desired position of the end bone's tip.
 * @return Unclamped constraint with the standard tolerance.
 */
IKConstraint Goal(BoneId root, const Point& target) {
    IKConstraint constraint;
    constraint.root_             = root;
    constraint.target_.position_ = target;
    return constraint;
}

/**
 * @brief Isolates skeleton solving from skin collapse using an independent support bone.
 * @param rig Session to initialize.
 * @param chain Test bones, excluding the independent support bone.
 */
void BindChain(Session& rig, std::vector<Bone> chain) {
    Soup cube;
    SoupShapes::Cube(&cube, 1, 1, 1);
    const BoneId support = static_cast<BoneId>(chain.size());
    chain.push_back({
        "Support", {3, 0, 0},
         {3, 1, 0}
    });
    const std::vector<Weights> rows(
        cube.Vertices().Count(),
        Weights{
            {support, 1}
    });
    Check(rig.Bind(cube, chain, rows));
    Check(rig.EvaluatedBones().size() == chain.size());
}

/**
 * @brief Checks bone lengths and continuity without relying on a reported residual.
 * @param rig Evaluated rig.
 * @param root Initial joint.
 * @param end Final joint.
 * @param count Number of consecutive unit bones from index zero.
 */
void CheckChain(const Session& rig, const Point& root, const Point& end, size_t count) {
    const auto bones = rig.EvaluatedBones();
    Check(bones.size() >= count && count != 0);
    Near(bones.front().head_, root);
    for (size_t i = 0; i < count; ++i) {
        const auto& bone = bones[i];
        const auto& rest = rig.Bones()[i];
        Check(std::abs(glm::distance(bone.head_, bone.tail_) - 1) < 2e-6);
        Near(Point(bone.matrix_[3]), bone.head_);
        Near(Point(bone.matrix_ * glm::dvec4(0, 1, 0, 1)), bone.tail_);
        Near(Point(bone.deformation_ * glm::dvec4(rest.head_, 1)), bone.head_);
        Near(Point(bone.deformation_ * glm::dvec4(rest.tail_, 1)), bone.tail_);
        Check(std::abs(glm::length(bone.rotation_) - 1) < 1e-9);
        if (i) {
            Near(bones[i - 1].tail_, bone.head_);
        }
    }
    Near(bones[count - 1].tail_, end);
}

/**
 * @brief Checks both bending directions and many pole planes on a unit-length arm.
 */
void TwoBones() {
    Session rig;
    BindChain(
        rig,
        {
            {"Upper"},
            {"Lower", {0, 1, 0}, {0, 2, 0}, 0}
    });
    auto goal = Goal(0, {0, 1, 0});
    for (double sign : {1.0, -1.0}) {
        goal.target_.pole_ = Point(2 * sign, 0, 0);
        Check(rig.SetIK(1, goal));
        CheckChain(rig, Point(0), goal.target_.position_, 2);
        Near(rig.EvaluatedBones()[0].tail_, {sign * std::sqrt(0.75), 0.5, 0});
    }

    /*
     * The intersection of the two unit spheres is a circle normal to the
     * root-target axis. A pole chooses a unique position on that circle.
     */
    double worst = 0;
    for (unsigned i = 0; i < 96; ++i) {
        const double angle  = i * std::numbers::pi / 24;
        const double tilt   = i * std::numbers::pi / 17;
        const double radius = 0.1 + 1.89 * (i % 24) / 23;
        const Point  target = radius * Point(std::cos(angle), std::sin(angle), 0);
        const Point  side(
            -std::sin(angle) * std::cos(tilt), std::cos(angle) * std::cos(tilt), std::sin(tilt));
        const Point elbow      = 0.5 * target + std::sqrt(1 - radius * radius / 4) * side;
        goal.target_.position_ = target;
        goal.target_.pole_     = 0.25 * target + 3.0 * side;
        Check(rig.SetIK(1, goal));
        CheckChain(rig, Point(0), target, 2);
        Near(rig.EvaluatedBones()[0].tail_, elbow);
        worst = std::max(worst, glm::distance(rig.EvaluatedBones()[0].tail_, elbow));
    }
    std::printf("IK pole sweep 96 cases, maximum elbow error %.9g\n", worst);
    Check(rig.ClearIK(1));
    Check(!rig.GetIK(1));
    CheckChain(rig, Point(0), {0, 2, 0}, 2);
}

/**
 * @brief Ensures the pole keeps the same bend direction across opposite FK starting poses.
 */
void PoleDirection() {
    for (double degrees : {0.0, -5.0, 5.0}) {
        Session rig;
        BindChain(
            rig,
            {
                {"Upper"},
                {"Lower", {0, 1, 0}, {0, 2, 0}, 0}
        });
        Pose start;
        start.rotation_.z = glm::radians(degrees);
        Check(rig.SetPose(1, start));
        auto goal          = Goal(0, {1, 1, 0});
        goal.target_.pole_ = Point(0, 2, 0);
        Check(rig.SetIK(1, goal));
        CheckChain(rig, Point(0), goal.target_.position_, 2);
        Near(rig.EvaluatedBones()[0].tail_, {0, 1, 0});
    }
}

/**
 * @brief Tracks independent maximum joint errors in one reach category.
 */
struct Errors {
    /**
     * @brief Number of complete rows and maxima ordered by elbow, tip and child tail.
     */
    size_t                count_ = 0;
    std::array<double, 3> blender_{};
    std::array<double, 3> analytic_{};

    /**
     * @brief Worst orientation error in degrees and transverse marker distance per driven bone.
     */
    std::array<double, 2> angles_{};
    std::array<double, 2> offsets_{};
};

/**
 * @brief Computes a cosine-law reference in the target and pole plane.
 * @param upper Length of the first bone along rest +Y.
 * @param lower Length of the second bone.
 * @param target Requested nonzero end position.
 * @param pole Point outside the root-target axis.
 * @return Elbow, reachable tip and the tip of its parallel unit-length child.
 */
std::array<Point, 3> Reference(double upper, double lower, const Point& target, const Point& pole) {
    const double distance = glm::length(target);
    const double radius   = std::clamp(distance, std::abs(upper - lower), upper + lower);
    Check(distance > 0 && radius > 0);
    const Point axis   = target / distance;
    const Point radial = pole - glm::dot(pole, axis) * axis;
    Check(glm::length(radial) > 1e-9);
    const double cosine = (upper * upper + radius * radius - lower * lower) / (2 * upper * radius);
    const double angle  = std::acos(std::clamp(cosine, -1.0, 1.0));
    const Point elbow = upper * (std::cos(angle) * axis + std::sin(angle) * glm::normalize(radial));
    const Point tip   = radius * axis;
    return {elbow, tip, tip + (tip - elbow) / lower};
}

/**
 * @brief Replays a Blender control without reading the native joint outputs.
 * @param upper First rigid segment length.
 * @param lower Second rigid segment length.
 * @param seed Initial lower-bone rotation about local Z in radians.
 * @param target Requested tail position.
 * @param pole Requested elbow side.
 * @param clamp Whether an unreachable goal must project to the reach boundary.
 * @return Three solved transforms including the unconstrained child.
 */
std::array<BoneTransform, 3> Replay(
    double       upper,
    double       lower,
    double       seed,
    const Point& target,
    const Point& pole,
    bool         clamp) {
    Session      rig;
    const double end = upper + lower;
    BindChain(
        rig,
        {
            {"Upper", {0, 0, 0}, {0, upper, 0}},
            {"Lower", {0, upper, 0}, {0, end, 0}, 0},
            {"Child", {0, end, 0}, {0, end + 1, 0}, 1}
    });
    Pose start;
    start.rotation_.z = seed;
    Check(rig.SetPose(1, start));
    auto goal          = Goal(0, target);
    goal.target_.pole_ = pole;
    if (clamp) {
        Check(rig.SetIK(1, goal).status_ == Status::UNREACHABLE);
        goal.clamp_ = true;
    }
    const auto result = rig.SetIK(1, goal);
    Check(result);
    const auto bones = rig.EvaluatedBones();
    Near(bones[0].head_, Point(0));
    Near(bones[0].tail_, bones[1].head_);
    Near(bones[1].tail_, bones[2].head_);
    Check(std::abs(result.distance_ - glm::distance(bones[1].tail_, target)) < 1e-9);
    return {bones[0], bones[1], bones[2]};
}

/**
 * @brief Checks roll as well as endpoint position across an FK-axis antipode.
 */
void Antipode() {
    double maximum = 0;
    for (const double sign : {-1.0, 1.0}) {
        std::array<Point, 2> previous{};
        for (int step = -50; step <= 50; ++step) {
            const auto poses = Replay(1, 1, 0.2, {0, -1, 1}, {sign * step * 1e-6, -1, -1}, false);
            for (size_t i = 0; i < previous.size(); ++i) {
                const auto marker = poses[i].tail_ + 0.1 * Point(poses[i].matrix_[0]);
                if (step > -50) {
                    const double travel = glm::distance(marker, previous[i]);
                    Check(travel < 1e-6);
                    maximum = std::max(maximum, travel);
                }
                previous[i] = marker;
            }
        }
    }
    std::printf("IK antipode maximum marker travel %.9g\n", maximum);
}

/**
 * @brief Reads an orientation and offset point for both driven bones.
 * @param row Remaining Blender columns after the positional reference.
 * @param bones Current C++ evaluation.
 * @param group Aggregate for the current reach category.
 */
void CompareFrames(std::istream& row, std::span<const BoneTransform> bones, Errors& group) {
    for (size_t i = 0; i < 2; ++i) {
        glm::dquat rotation;
        Point      marker;
        row >> rotation.w >> rotation.x >> rotation.y >> rotation.z;
        row >> marker.x >> marker.y >> marker.z;
        Check(row && std::abs(glm::length(rotation) - 1) < 1e-5);
        const auto   q     = glm::normalize(glm::quat_cast(glm::dmat3(bones[i].matrix_)));
        const auto   diff  = glm::conjugate(q) * glm::normalize(rotation);
        const double angle = glm::degrees(
            2 * std::atan2(glm::length(Point(diff.x, diff.y, diff.z)), std::abs(diff.w)));
        const double offset =
            glm::distance(marker, bones[i].tail_ + 0.1 * Point(bones[i].matrix_[0]));
        Check(std::isfinite(angle) && std::isfinite(offset));
        group.angles_[i]  = std::max(group.angles_[i], angle);
        group.offsets_[i] = std::max(group.offsets_[i], offset);
    }
}

/**
 * @brief Compares all three tails to both native Blender and independent geometry.
 * @param path Complete whitespace-separated capture from rig-blender.py.
 * @throws std::runtime_error For incomplete fixtures or inaccurate solutions.
 */
void CompareBlender(const char* path) {
    std::ifstream input(path);
    Check(input.is_open());
    std::array<Errors, 4> groups{};
    size_t                count      = 0;
    bool                  withFrames = false;
    std::string           line;
    while (std::getline(input, line)) {
        std::istringstream   row(line);
        size_t               id;
        int                  kind;
        double               upper, lower, seed;
        Point                target, pole;
        std::array<Point, 3> native;
        row >> id >> kind >> upper >> lower >> seed;
        row >> target.x >> target.y >> target.z >> pole.x >> pole.y >> pole.z;
        for (Point& p : native) {
            row >> p.x >> p.y >> p.z;
        }
        Check(row && id == count && upper > 0 && lower > 0);
        if (count == 0) {
            withFrames = !(row >> std::ws).eof();
        }
        const double radius = glm::length(target);
        const bool   inner  = radius < std::abs(upper - lower);
        const bool   outer  = radius > upper + lower;
        Check(kind == (inner ? -1 : outer ? 1 : seed == 0 ? 2 : 0));
        const auto exact  = Reference(upper, lower, target, pole);
        const auto actual = Replay(upper, lower, seed, target, pole, inner || outer);
        auto&      group  = groups[kind + 1];
        if (withFrames) {
            CompareFrames(row, actual, group);
        }
        Check((row >> std::ws).eof());
        for (size_t i = 0; i < actual.size(); ++i) {
            const double analytic = glm::distance(actual[i].tail_, exact[i]);
            const double blender  = glm::distance(actual[i].tail_, native[i]);

            /*
             * A perfectly straight FK start can leave native IK stationary. Preserve the
             * observed difference while enforcing the same analytic bound on every row.
             */
            const double limit = kind == 0 ? 5e-4 : 8e-3;
            if (!(analytic <= 1e-8 && std::isfinite(blender) && (kind == 2 || blender <= limit))) {
                std::fprintf(
                    stderr,
                    "row %zu, joint %zu, analytic %.12g, Blender %.12g\n",
                    id,
                    i,
                    analytic,
                    blender);
                Check(false);
            }
            group.analytic_[i] = std::max(group.analytic_[i], analytic);
            group.blender_[i]  = std::max(group.blender_[i], blender);
        }
        ++group.count_;
        ++count;
    }
    Check(input.eof());
    constexpr std::array<size_t, 4> kExpected{16, 260, 24, 12};
    for (size_t i = 0; i < groups.size(); ++i) {
        const auto& group = groups[i];
        Check(group.count_ == kExpected[i]);
        const auto& a = group.analytic_;
        const auto& b = group.blender_;
        std::printf(
            "IK kind %d, n=%zu, max elbow/tip/child errors vs Blender %.9g %.9g %.9g, "
            "vs analytic %.9g %.9g %.9g\n",
            int(i) - 1,
            group.count_,
            b[0],
            b[1],
            b[2],
            a[0],
            a[1],
            a[2]);
        if (withFrames) {
            std::printf(
                "   max angle (deg) %.9g %.9g, marker %.9g %.9g\n",
                group.angles_[0],
                group.angles_[1],
                group.offsets_[0],
                group.offsets_[1]);
            if (i == 1) {
                Check(std::ranges::max(group.angles_) <= 0.1);
                Check(std::ranges::max(group.offsets_) <= 0.001);
            } else if (i != 3) {
                Check(std::ranges::max(group.angles_) <= 0.5);
                Check(std::ranges::max(group.offsets_) <= 0.008);
            }
        }
    }
}

/**
 * @brief Validates quaternion shortest arcs, multi-turn Euler keys and interval timing.
 */
void RotationKeys() {
    Session rig;
    BindChain(rig, {{"Root"}});
    const Point axis(0, 1, 0);
    Pose        start, finish;
    start.rotation_.y     = glm::radians(170.0);
    finish.quaternion_    = 3.0 * glm::angleAxis(glm::radians(-170.0), axis);
    finish.translation_.x = 2;
    Check(rig.KeyPose(0, 0, start));
    Check(rig.KeyPose(0, 4, finish));
    std::vector<BoneTransform> out;
    const auto                 pinned = rig.TakeSnapshot();
    for (const double time : {2.0, 3.0, 0.0, 4.0, 0.25, 2.0}) {
        Check(rig.Sample(time, out));
        const auto turn = glm::angleAxis(glm::radians(170.0 + 5.0 * time), axis);
        Near(Point(out[0].matrix_[0]), turn * Point(1, 0, 0));
        Near(out[0].head_, Point(0.5 * time, 0, 0));
    }
    Check(rig.TakeSnapshot() == pinned);
    start.interpolation_ = Interpolation::SMOOTH;
    Check(rig.KeyPose(0, 0, start));
    Check(rig.SetFrame(1));
    Check(rig.GetPose(0)->quaternion_.has_value());
    Near(rig.EvaluatedBones()[0].head_, Point(0.3125, 0, 0));
    start.interpolation_ = Interpolation::STEP;
    Check(rig.KeyPose(0, 0, start));
    Check(rig.SetFrame(3.9999));
    Near(rig.EvaluatedBones()[0].head_, Point(0));
    Check(rig.SetFrame(4));
    Near(rig.EvaluatedBones()[0].head_, Point(2, 0, 0));

    /*
     * Euler endpoints still express two full revolutions. Antipodal quaternion
     * keys for the same rotation must instead remain stationary.
     */
    finish             = {};
    finish.rotation_.y = 4 * std::numbers::pi;
    Check(rig.KeyPose(0, 0, {}));
    Check(rig.KeyPose(0, 4, finish));
    Check(rig.Sample(0.5, out));
    Near(Point(out[0].matrix_[0]), Point(0, 0, -1));
    start              = {};
    start.quaternion_  = glm::angleAxis(0.8, axis);
    finish.quaternion_ = -*start.quaternion_;
    Check(rig.KeyPose(0, 0, start));
    Check(rig.KeyPose(0, 4, finish));
    Check(rig.Sample(2, out));
    Near(Point(out[0].matrix_[0]), *start.quaternion_ * Point(1, 0, 0));
    const auto saved   = rig.TakeSnapshot();
    finish.quaternion_ = glm::dquat(0, 0, 0, 0);
    Check(!rig.KeyPose(0, 4, finish));
    finish.quaternion_ = glm::dquat(1, 0, 0, std::numeric_limits<double>::quiet_NaN());
    Check(!rig.SetPose(0, finish));
    finish                = {};
    finish.interpolation_ = static_cast<Interpolation>(255);
    Check(!rig.SetPose(0, finish) && rig.TakeSnapshot() == saved);
}

/**
 * @brief Checks bend limits, animated influence, roll and descendants against exact geometry.
 */
void BlendAndLimits() {
    Session rig;
    BindChain(
        rig,
        {
            {"Upper"},
            {"Lower", {0, 1, 0}, {0, 2, 0}, 0},
            {"Child", {0, 2, 0}, {0, 3, 0}, 1}
    });
    auto goal          = Goal(0, {0, 2, 0});
    goal.target_.pole_ = Point(2, 0, 0);
    goal.bend_         = glm::dvec2(glm::radians(30.0), glm::radians(120.0));
    Check(rig.SetIK(1, goal).status_ == Status::UNREACHABLE);
    goal.clamp_ = true;
    Check(rig.SetIK(1, goal));
    Near(rig.EvaluatedBones()[1].tail_, Point(0, 2 * std::cos(glm::radians(15.0)), 0));
    goal.target_.position_.y = 0.2;
    Check(rig.SetIK(1, goal));
    Near(rig.EvaluatedBones()[1].tail_, Point(0, 1, 0));
    const auto state = rig.TakeSnapshot();
    goal.bend_       = glm::dvec2(2, 1);
    Check(!rig.SetIK(1, goal) && rig.TakeSnapshot() == state);
    goal.bend_ = glm::dvec2(0, 1);
    Check(!rig.SetIK(2, goal));
    goal.bend_.reset();
    goal.target_.position_.y    = 1;
    goal.target_.influence_     = 0;
    goal.target_.interpolation_ = Interpolation::SMOOTH;
    Check(rig.SetIK(1, goal));
    Check(rig.KeyIK(1));
    auto target       = goal.target_;
    target.influence_ = 1;
    Check(rig.KeyIK(1, 1, target));
    for (int i = 100; i >= 0; --i) {
        const double t     = i * 0.01;
        const double angle = t * t * (3 - 2 * t) * std::numbers::pi / 3;
        Check(rig.SetFrame(t));
        const auto bones = rig.EvaluatedBones();
        Near(bones[0].tail_, {std::sin(angle), std::cos(angle), 0});
        Near(bones[1].tail_, {0, 2 * std::cos(angle), 0});
        Near(bones[2].tail_, {-std::sin(angle), 3 * std::cos(angle), 0});
    }
    target.roll_ = {std::numbers::pi / 2, -std::numbers::pi / 2};
    Check(rig.SetIKTarget(1, target));
    Near(Point(rig.EvaluatedBones()[0].matrix_[0]), {0, 0, -1});
    Near(Point(rig.EvaluatedBones()[1].matrix_[0]), {0, 0, 1});
    Check(rig.KeyIK(1, 1, target));
    Check(rig.SetFrame(0.5));
    Near(Point(rig.GetIKTarget(1)->roll_, 0), {std::numbers::pi / 4, -std::numbers::pi / 4, 0});
    const auto saved  = rig.TakeSnapshot();
    target.influence_ = -0.1;
    Check(!rig.SetIKTarget(1, target));
    target.influence_ = 1.1;
    Check(!rig.KeyIK(1, 1, target));
    target.influence_ = std::numeric_limits<double>::quiet_NaN();
    Check(!rig.KeyIK(1, 1, target));
    target.influence_ = 1;
    target.roll_.x    = std::numeric_limits<double>::infinity();
    Check(!rig.KeyIK(1, 1, target) && rig.TakeSnapshot() == saved);
}

/**
 * @brief Matches a rolled, translated, uniformly scaled arm including its offset child.
 */
void MatchedSwitches() {
    Session rig;
    BindChain(
        rig,
        {
            {"Body"},
            {"Upper", {0, 1, 0}, {0, 2, 0}, 0, 0.47},
            {"Lower", {0, 2, 0}, {0, 3, 0}, 1, -0.36},
            {"Side", {0, 2, 0}, {1, 2, 0}, 1}
    });
    Pose body;
    body.translation_ = {0.5, 1, -2};
    body.rotation_    = {0.25, 0.1, 0.8};
    body.scale_       = Point(1.3);
    Check(rig.SetPose(0, body));
    auto goal     = Goal(1, {0, 0, 0});
    goal.enabled_ = false;
    Check(rig.SetIK(2, goal));
    const auto keys    = rig.GetIKKeys(2);
    double     maximum = 0;
    for (int step = 0; step < 1000; ++step) {
        const double time = step * 0.127;
        Pose         upper, lower;
        upper.rotation_ = {std::sin(time), 2.8 * std::sin(2 * time), std::cos(time)};
        lower.rotation_ = {1.5 * std::sin(3 * time), std::sin(time), 1.3 * std::sin(0.7 * time)};
        Check(rig.SetPose(1, upper));
        Check(rig.SetPose(2, lower));
        const auto                       before = rig.EvaluatedBones();
        const std::vector<BoneTransform> saved(before.begin(), before.end());
        for (const bool enabled : {true, false}) {
            Check(rig.MatchIK(2, enabled));
            Check(rig.GetIK(2)->enabled_ == enabled && rig.GetIKKeys(2) == keys);
            const auto now = rig.EvaluatedBones();
            for (size_t bone = 0; bone < now.size(); ++bone) {
                for (int col = 0; col < 4; ++col) {
                    const double error =
                        glm::distance(now[bone].matrix_[col], saved[bone].matrix_[col]);
                    Check(error < 1e-8);
                    maximum = std::max(maximum, error);
                }
            }
        }
    }
    Check(rig.Undo() && rig.GetIK(2)->enabled_);
    Check(rig.Redo() && !rig.GetIK(2)->enabled_);
    goal.bend_  = glm::dvec2(0, 0);
    goal.clamp_ = true;
    Check(rig.SetIK(2, goal));
    const auto saved = rig.TakeSnapshot();
    Check(rig.MatchIK(2, true).status_ == Status::NO_MATCH && rig.TakeSnapshot() == saved);
    std::printf("IK/FK 2000 switches, maximum matrix column error %.9g\n", maximum);
}

/**
 * @brief Verifies the minimum and maximum reach of unequal bones and atomic rejection.
 */
void ReachLimits() {
    Session rig;
    BindChain(
        rig,
        {
            {"Long", {0, 0, 0}, {0, 2, 0}},
            {"Short", {0, 2, 0}, {0, 3, 0}, 0}
    });
    for (const auto& [distance, reachable] : std::array<std::pair<double, double>, 2>{
             {{5.0, 3.0}, {0.25, 1.0}}
    }) {
        auto       goal   = Goal(0, {distance, 0, 0});
        const auto saved  = rig.TakeSnapshot();
        const auto shown  = rig.Preview();
        const auto result = rig.SetIK(1, goal);
        Check(result.status_ == Status::UNREACHABLE);
        Check(rig.TakeSnapshot() == saved && rig.Preview() == shown && !rig.GetIK(1));
        Check(!rig.Undo());
        goal.clamp_        = true;
        const auto limited = rig.SetIK(1, goal);
        Check(limited);
        Check(std::abs(limited.distance_ - std::abs(distance - reachable)) < 2e-6);
        Near(rig.EvaluatedBones()[0].tail_, {2, 0, 0});
        Near(rig.EvaluatedBones()[1].tail_, {reachable, 0, 0});
        Check(rig.Undo() && !rig.GetIK(1));
    }
}

/**
 * @brief Exercises a straight chain shortening on its own axis and a general 3D target.
 */
void LongChain() {
    Session rig;
    BindChain(
        rig,
        {
            {"A"},
            {"B", {0, 1, 0}, {0, 2, 0}, 0},
            {"C", {0, 2, 0}, {0, 3, 0}, 1},
            {"D", {0, 3, 0}, {0, 4, 0}, 2}
    });
    for (const Point target : {Point(0, 2.5, 0), Point(1.25, 1.7, -0.55), Point(0, 4, 0)}) {
        auto goal        = Goal(0, target);
        goal.iterations_ = 256;
        Check(rig.SetIK(3, goal));
        CheckChain(rig, Point(0), target, 4);
    }
    const auto saved = rig.TakeSnapshot();
    Check(rig.SetIK(2, Goal(1, {1, 1, 0})).status_ == Status::CONFLICT);
    Check(rig.TakeSnapshot() == saved);
    Check(rig.SetIK(3, Goal(0, {0, 4.5, 0})).status_ == Status::UNREACHABLE);
    Check(rig.TakeSnapshot() == saved);
}

/**
 * @brief Requires a moved parent and its unconstrained descendants to follow the same FK frame.
 */
void Subtrees() {
    Session rig;
    BindChain(
        rig,
        {
            {"Carrier"},
            {"Upper", {0, 1, 0}, {0, 2, 0}, 0},
            {"Lower", {0, 2, 0}, {0, 3, 0}, 1},
            {"Hand", {0, 3, 0}, {0, 4, 0}, 2},
            {"Other", {4, 0, 0}, {4, 1, 0}},
            {"Sibling", {0, 2, 0}, {0, 3, 0}, 1}
    });
    Pose shift;
    shift.translation_ = {1, 0, 0};
    Check(rig.SetPose(0, shift));
    auto arm          = Goal(1, {2, 2, 0});
    arm.target_.pole_ = Point(1, 2, 0);
    Check(rig.SetIK(2, arm));
    Check(rig.SetIK(4, Goal(4, {4, 0, 1})));
    const auto solved = rig.EvaluatedBones();
    Near(solved[0].head_, {1, 0, 0});
    Near(solved[1].head_, {1, 1, 0});
    Near(solved[1].tail_, {1, 2, 0});
    Near(solved[2].tail_, {2, 2, 0});
    Near(solved[3].head_, {2, 2, 0});
    Near(solved[3].tail_, {3, 2, 0});
    Near(solved[4].tail_, {4, 0, 1});
    Near(solved[5].head_, {1, 2, 0});
    Near(solved[5].tail_, {1, 3, 0});
}

/**
 * @brief Checks a rolled chain with mixed bind axes and a branch indexed before its tip.
 */
void RolledChain() {
    Session rig;
    BindChain(
        rig,
        {
            {"Upper", {0, 0, 0}, {1, 0, 0}, kNoBone, 0.6},
            {"Side", {1, 0, 0}, {1, 0, 1}, 0},
            {"Lower", {1, 0, 0}, {1, 0, 1}, 0, -0.4}
    });
    Pose root;
    root.translation_ = {0.1, 0.25, 0.2};
    root.rotation_    = {0.25, -0.4, 0.1};
    root.scale_       = Point(1.5);
    Check(rig.SetPose(0, root));
    const Point anchor   = rig.EvaluatedBones()[0].head_;
    const auto  side     = rig.EvaluatedBones()[1].matrix_;
    const auto  lower    = rig.EvaluatedBones()[2].matrix_;
    const auto  relative = glm::inverse(side) * lower;
    auto        goal     = Goal(0, anchor + Point(0, 1.5, 0));
    goal.target_.pole_   = anchor + Point(0, 0, 1);
    Check(rig.SetIK(2, goal));
    const auto bones = rig.EvaluatedBones();
    Near(bones[0].head_, anchor);
    Near(bones[0].tail_, anchor + Point(0, 0.75, 1.5 * std::sqrt(0.75)));
    Near(bones[1].head_, bones[0].tail_);
    Near(bones[2].head_, bones[0].tail_);
    Near(bones[2].tail_, goal.target_.position_);

    /*
     * The side branch retains its local frame. Recover the rest roll of the
     * driven child from it and replay the reported parent-relative rotation.
     */
    const auto replay = bones[1].matrix_ * relative * glm::mat4_cast(bones[2].rotation_);
    for (int column = 0; column < 4; ++column) {
        Near(Point(replay[column]), Point(bones[2].matrix_[column]));
    }
    const auto saved = rig.TakeSnapshot();
    root.scale_.x *= 2;
    Check(rig.SetPose(0, root).status_ == Status::INVALID);
    Pose offset;
    offset.translation_.x = 0.01;
    Check(rig.SetPose(2, offset).status_ == Status::INVALID);
    Check(rig.TakeSnapshot() == saved);
    Check(rig.EnableIK(2, false));
    Check(rig.SetIK(1, goal));
    Check(rig.EnableIK(2, true).status_ == Status::CONFLICT);
    Check(!rig.GetIK(2)->enabled_ && rig.GetIK(1)->enabled_);
}

/**
 * @brief Rejects invalid endpoints, non-ancestors, disconnected joints and bad target data.
 */
void InvalidChains() {
    Session rig;
    BindChain(
        rig,
        {
            {"First"},
            {"Offset", {0, 1.5, 0}, {0, 2.5, 0}, 0}
    });
    const auto saved = rig.TakeSnapshot();
    Check(!rig.SetIK(1, Goal(0, {1, 1, 0})));
    Check(!rig.SetIK(0, Goal(1, {1, 1, 0})));
    Check(!rig.SetIK(1, Goal(2, {1, 1, 0})));
    Check(!rig.SetIK(kNoBone, Goal(0, {1, 1, 0})));
    auto bad                = Goal(0, {1, 0, 0});
    bad.target_.position_.x = std::numeric_limits<double>::quiet_NaN();
    Check(!rig.SetIK(0, bad));
    bad               = Goal(0, {1, 0, 0});
    bad.target_.pole_ = Point(std::numeric_limits<double>::infinity(), 0, 0);
    Check(!rig.SetIK(0, bad));
    Check(rig.TakeSnapshot() == saved && !rig.Undo());
}

/**
 * @brief Tests random access, overlapping key moves and one-step undo of a drag.
 */
void Animation() {
    Session rig;
    BindChain(
        rig,
        {
            {"Upper"},
            {"Lower", {0, 1, 0}, {0, 2, 0}, 0}
    });
    auto goal          = Goal(0, {0, 1, 0});
    goal.target_.pole_ = Point(0, 0, 1);
    Check(rig.SetIK(1, goal));
    auto first = goal.target_, last = goal.target_;
    first.position_.x = -0.5;
    last.position_.x  = 0.5;
    Check(rig.KeyIK(1, -2, first));
    Check(rig.KeyIK(1, 2, last));
    const auto keys = rig.GetIKKeys(1);
    Check(keys && keys->size() == 2);
    const auto                 before  = rig.TakeSnapshot();
    const auto                 preview = rig.Preview();
    std::vector<BoneTransform> sample;
    for (double time : {2.0, -2.0, 0.5, 0.0, -1.5, 2.0}) {
        Check(rig.Sample(time, sample));
        Check(sample.size() == 3);
        Near(sample[1].tail_, {time * 0.25, 1, 0});
    }
    Check(!rig.Sample(std::numeric_limits<double>::quiet_NaN(), sample));
    Check(sample.size() == 3);
    Near(sample[1].tail_, last.position_);
    Check(rig.TakeSnapshot() == before && rig.Preview() == preview && rig.Frame() == 0);
    Check(!rig.MoveIKKey(1, -2, 2));
    Check(!rig.DeleteIKKey(1, 3));
    Check(rig.TakeSnapshot() == before);

    /*
     * A cancelled drag must not replace the retained keys. Replaying the same drag
     * and committing it produces exactly one undo step despite two preview moves.
     */
    Check(rig.BeginEdit());
    Check(rig.MoveIKKey(1, 2, 4));
    Check(rig.MoveIKKey(1, 4, 6));
    rig.CancelEdit();
    Check(rig.TakeSnapshot() == before && rig.Preview() == preview);
    Check(rig.GetIKKeys(1) == keys);
    Check(rig.BeginEdit());
    Check(rig.MoveIKKey(1, 2, 4));
    Check(rig.MoveIKKey(1, 4, 6));
    Check(rig.EndEdit());
    Check(keys->contains(2) && !keys->contains(6));
    Check(rig.GetIKKeys(1)->contains(6) && !rig.GetIKKeys(1)->contains(2));
    Check(rig.Undo() && rig.GetIKKeys(1) == keys);
    Check(rig.Redo() && rig.GetIKKeys(1)->contains(6));
    Check(rig.SetFrame(2));
    Near(rig.EvaluatedBones()[1].tail_, {0, 1, 0});
    Check(rig.DeleteIKKey(1, 6));
    Check(rig.SetFrame(0));
    Near(rig.EvaluatedBones()[1].tail_, first.position_);
    Check(rig.DeleteIKKey(1, -2));
    Near(rig.EvaluatedBones()[1].tail_, goal.target_.position_);
    Check(rig.ClearIK(1));
    Check(!rig.GetIKKeys(1));
    CheckChain(rig, Point(0), {0, 2, 0}, 2);
}

/**
 * @brief Checks temporary dragging, explicit auto-keying and nondestructive FK switching.
 */
void Controls() {
    Session rig;
    BindChain(
        rig,
        {
            {"Upper"},
            {"Lower", {0, 1, 0}, {0, 2, 0}, 0}
    });
    const auto goal = Goal(0, {0, 1, 0});
    Check(!rig.GetIKTarget(1) && !rig.KeyIK(1) && !rig.EnableIK(1, true));
    Check(rig.SetIK(1, goal));
    Check(rig.KeyIK(1));
    Check(rig.SetFrame(12.5));
    const auto     initial = rig.TakeSnapshot();
    const auto     keys    = rig.GetIKKeys(1);
    const IKTarget moved{
        {1, 1, 0},
        Point(0, 2, 0)
    };
    Check(rig.BeginEdit());
    Check(!rig.BeginEdit() && !rig.Undo() && !rig.Rollback(initial));
    Check(!rig.BeginStroke(0, {}));
    Check(rig.SetIKTarget(1, moved));
    const auto shown = rig.Preview();
    Check(!rig.SetIKTarget(
        1,
        {
            {5, 0, 0}
    }));
    Check(rig.Preview() == shown && rig.GetIKKeys(1) == keys);
    Near(rig.GetIKTarget(1)->position_, moved.position_);
    Near(rig.EvaluatedBones()[1].tail_, moved.position_);
    std::vector<BoneTransform> sample;
    Check(rig.Sample(12.5, sample));
    Near(sample[1].tail_, goal.target_.position_);
    Check(rig.KeyIK(1));
    Check(rig.EndEdit());
    Check(!rig.EndEdit() && rig.GetIKKeys(1)->contains(12.5));
    Check(rig.Undo() && rig.TakeSnapshot() == initial);
    Check(rig.Redo());
    const auto authored = rig.GetIKKeys(1);
    Check(rig.EnableIK(1, false));
    Check(!rig.GetIK(1)->enabled_ && !rig.SetIKTarget(1, moved));
    Near(rig.EvaluatedBones()[1].tail_, {0, 2, 0});
    Check(rig.SetFrame(6.25));
    Near(rig.GetIKTarget(1)->position_, {0.5, 1, 0});
    Check(rig.EnableIK(1, true));
    Near(rig.EvaluatedBones()[1].tail_, {0.5, 1, 0});
    Check(rig.GetIKKeys(1) == authored);
    Check(rig.SetIKTarget(1, moved));
    Check(rig.SetFrame(6.25));
    Near(rig.EvaluatedBones()[1].tail_, {0.5, 1, 0});

    /*
     * A failed solve at a later frame preserves both the playhead and the caller's
     * last valid sampled skeleton.
     */
    Check(rig.KeyIK(
        1,
        24,
        {
            {0, 4, 0}
    }));
    const auto saved = rig.TakeSnapshot();
    Check(!rig.SetFrame(24) && !rig.Sample(24, sample));
    Check(rig.TakeSnapshot() == saved && rig.Frame() == 6.25);
    Near(sample[1].tail_, goal.target_.position_);
}

/**
 * @brief Checks actual skinning of every vertex through a one-bone IK rotation.
 */
void RigidMesh() {
    Soup cube;
    SoupShapes::Cube(&cube, 1, 1, 1);
    const std::array<Bone, 1> bones{{{"Root"}}};
    Session                   rig;
    Check(rig.Bind(cube, bones));
    Check(rig.SetIK(0, Goal(0, {1, 0, 0})));
    CheckChain(rig, Point(0), {1, 0, 0}, 1);
    const auto mesh = rig.Preview();
    Check(mesh->IsManifoldSurface(true) && SoupDoctor::Inspect(*mesh).IsClean());
    for (uint32_t v = 0; v < cube.Vertices().Count(); ++v) {
        const Point original = cube.GetPosition(v), posed = mesh->GetPosition(v);
        Check(std::abs(posed.x - original.y) < 1e-6);
        for (uint32_t w = 0; w < v; ++w) {
            const double before = glm::distance(original, Point(cube.GetPosition(w)));
            const double after  = glm::distance(posed, Point(mesh->GetPosition(w)));
            Check(std::abs(before - after) < 1e-6);
        }
    }
    Check(rig.Undo());
    Check(std::ranges::equal(cube.Vertices().View(), rig.Preview()->Vertices().View()));
}

/**
 * @brief Rejects a reachable target when solving it would intersect two rigid shells.
 */
void CollisionRollback() {
    Soup cube;
    SoupShapes::Cube(&cube, 1, 1, 1);
    const auto           vertices = cube.Vertices().Count(), corners = cube.FacesIndices().Count();
    const auto           faces = cube.FacesVerticesCount().Count();
    Soup                 mesh(2 * vertices, 0, 0, 0, 0, 2 * corners, 0, 2 * faces, 0);
    std::vector<Weights> rows;
    for (BoneId body = 0; body < 2; ++body) {
        const glm::vec3 offset = body == 0 ? glm::vec3(0, 3, 0) : glm::vec3(3, 0, 0);
        for (size_t i = 0; i < vertices; ++i) {
            mesh.Vertices().Data()[body * vertices + i] = cube.GetPosition(i) + offset;
            rows.push_back({
                {body, 1}
            });
        }
        for (size_t i = 0; i < corners; ++i) {
            mesh.FacesIndices().Data()[body * corners + i] =
                cube.FacesIndices().Data()[i] + body * vertices;
        }
        std::ranges::copy(
            cube.FacesVerticesCount().View(), mesh.FacesVerticesCount().Data() + body * faces);
    }
    const std::array<Bone, 2> bones{
        {{"Moving"}, {"Fixed"}}
    };
    Session rig;
    Check(rig.Bind(mesh, bones, rows));
    const auto saved = rig.TakeSnapshot();
    const auto shown = rig.Preview();
    Check(rig.SetIK(0, Goal(0, {1, 0, 0})).status_ == Status::UNSAFE_MESH);
    Check(rig.TakeSnapshot() == saved && rig.Preview() == shown && !rig.GetIK(0));
    Check(!rig.Undo());
    CheckChain(rig, Point(0), {0, 1, 0}, 1);
}

}

/**
 * @brief Runs deterministic IK regressions against exact endpoint and geometry checks.
 * @param argc Number of command line arguments including the program name.
 * @param argv Optional --blender followed by the capture path.
 * @return Zero for complete success.
 */
int main(int argc, char** argv) {
    if (argc != 1 && !(argc == 3 && std::string_view(argv[1]) == "--blender")) {
        std::fprintf(stderr, "Usage: %s [--blender reference.txt]\n", argv[0]);
        return 2;
    }
    TwoBones();
    PoleDirection();
    Antipode();
    RotationKeys();
    BlendAndLimits();
    MatchedSwitches();
    ReachLimits();
    LongChain();
    Subtrees();
    RolledChain();
    InvalidChains();
    Animation();
    Controls();
    RigidMesh();
    CollisionRollback();
    if (argc == 3) {
        CompareBlender(argv[2]);
    }
    std::puts("Rig IK tests passed");
    return 0;
}
