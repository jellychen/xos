/**
 * @file rig-chain-test.cc
 * @brief Exercises arbitrary subframe sampling, straight configurations and reach boundaries.
 */

#include "rig/rig.h"
#include "soup/embedded/shapes.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Rig;
using Point = glm::dvec3;

/**
 * @brief Keeps structural and geometric assertions active in release mode.
 * @param valid Required property.
 * @param site Location of the assertion.
 * @throws std::runtime_error On a regression.
 */
void Check(bool valid, std::source_location site = std::source_location::current()) {
    if (!valid) {
        std::fprintf(stderr, "Rig chain failure at line %u\n", site.line());
        throw std::runtime_error("Invalid chain sample");
    }
}

/**
 * @brief Checks multiple chains at unrelated times with independent length and reach bounds.
 * @param segments Number of driven bones, including the tip.
 * @param samples Number of subframes sampled in scrambled order.
 * @return Count of unsolved controls.
 */
unsigned Sweep(unsigned segments, unsigned samples) {
    /*
     * The three-bone chain has a nonzero minimum reach. Longer chains have a mixture
     * of lengths. Roll changes the local frame without moving any bind joints.
     */
    Session rig;
    Soup    cube;
    SoupShapes::Cube(&cube, 1, 1, 1);
    std::vector<Bone> bones;
    double            total = 0, longest = 0;
    for (unsigned i = 0; i < segments; ++i) {
        const double length = segments == 3 && i == 1 ? 4 : (4 + (i * 7) % 12) * 0.125;
        bones.push_back({
            "Joint", {0,          total, 0},
             {0, total + length, 0},
             i ? i - 1 : kNoBone, 0.3 * i
        });
        total += length;
        longest = std::max(length, longest);
    }
    const double inner = std::max(0.0, 2 * longest - total);
    const BoneId tip   = segments - 1;
    bones.push_back({
        "Support", {3, 0, 0},
         {3, 1, 0}
    });
    const std::vector<Weights> rows(
        cube.Vertices().Count(),
        Weights{
            {segments, 1}
    });
    Check(bool(rig.Bind(cube, bones, rows)));

    /*
     * The trajectory includes a near-straight interval, the origin, reversed
     * directions and a non-axial arc. All samples use the public default budget.
     */
    IKConstraint constraint;
    constraint.root_             = 0;
    constraint.clamp_            = true;
    constraint.target_.position_ = {0, total, 0};
    Check(bool(rig.SetIK(tip, constraint)));
    const std::vector<Point> path{
        {            0,           total,            0},
        {            0, 0.99999 * total,            0},
        {            0,               0,            0},
        {            0,          -total,            0},
        {        total,               0,            0},
        {-0.25 * total,     0.2 * total, 0.75 * total},
        {            0,               0,            0},
        {  0.5 * total,     0.6 * total, 0.65 * total},
        {            0,           total,            0}
    };
    for (unsigned i = 0; i < path.size(); ++i) {
        Check(bool(rig.KeyIK(tip, i, {path[i], Point(2, -0.2, 1)})));
    }
    const auto                 saved = rig.TakeSnapshot();
    const auto                 shown = rig.Preview();
    std::vector<BoneTransform> result;
    unsigned                   failures = 0;
    double                     worst = 0, drift = 0;
    for (unsigned i = 0; i < samples; ++i) {
        const double time     = double((i * 7919) % samples) * (path.size() - 1) / samples;
        const auto   index    = size_t(time);
        const Point  goal     = path[index] + (time - index) * (path[index + 1] - path[index]);
        const double distance = glm::length(goal);
        const double radius   = std::clamp(distance, inner, total);
        const auto   sampled  = rig.Sample(time, result);
        if (!sampled) {
            ++failures;
            continue;
        }
        Check(result.size() == bones.size());
        const auto&  end   = result[tip].tail_;
        const double error = distance > 1e-12 ? glm::length(end - radius * (goal / distance))
                                              : std::abs(glm::length(end) - radius);
        Check(std::isfinite(error) && error <= constraint.tolerance_ + 1e-9);
        Check(std::abs(sampled.distance_ - glm::distance(end, goal)) <= 1e-9);
        worst = std::max(worst, error);
        Point anchor(0);
        for (unsigned j = 0; j < segments; ++j) {
            const auto&  bone   = result[j];
            const auto&  rest   = bones[j];
            const double length = glm::distance(rest.head_, rest.tail_);
            drift = std::max(drift, std::abs(glm::distance(bone.head_, bone.tail_) - length));
            Check(glm::distance(bone.head_, anchor) < 1e-9);
            Check(
                glm::distance(bone.tail_, Point(bone.deformation_ * glm::dvec4(rest.tail_, 1))) <
                1e-9);
            Check(std::abs(glm::length(bone.rotation_) - 1) < 1e-10);
            anchor = bone.tail_;
        }
    }
    Check(rig.TakeSnapshot() == saved && rig.Preview() == shown && drift < 1e-9);
    std::printf(
        "IK bones %2u, samples %u, failed %u, max error %.9g, length drift %.9g\n",
        segments,
        samples,
        failures,
        worst,
        drift);
    return failures;
}

/**
 * @brief Generates a direction independent of bone coordinates and the solver's fallback axes.
 * @param random Reproducible source of unsigned samples.
 * @return Unit vector drawn from a ball with its center excluded.
 */
Point Direction(std::mt19937& random) {
    const auto scalar = [&]() { return 2.0 * random() / random.max() - 1; };
    for (;;) {
        const Point  point{scalar(), scalar(), scalar()};
        const double square = glm::dot(point, point);
        if (square > 1e-6 && square <= 1) {
            return point / std::sqrt(square);
        }
    }
}

/**
 * @brief Checks arbitrary three-dimensional bind axes, scales and drag transactions.
 * @param count Number of independently generated armatures.
 * @param steps Number of fresh control positions per armature.
 */
void Drag(unsigned count, unsigned steps) {
    /*
     * Each limb has a double-precision rest curve and a separate unposed support.
     * The support makes it possible to check a fully folded limb independently
     * of the mesh collision rejection exercised by the weighted skin tests.
     */
    constexpr uint32_t kSeed = 0x43a9ef;
    std::mt19937       random(kSeed);
    Soup               cube;
    SoupShapes::Cube(&cube, 1, 1, 1);
    double worst = 0, drift = 0;
    for (unsigned trial = 0; trial < count; ++trial) {
        const unsigned    size   = 2 + random() % 31;
        const double      scale  = std::pow(10.0, int(trial % 7) - 3);
        const Point       anchor = scale * Direction(random);
        std::vector<Bone> bones;
        bones.reserve(size + 1);
        Point  joint = anchor;
        double total = 0, longest = 0;
        for (unsigned i = 0; i < size; ++i) {
            const double span = scale * (0.05 + double(random()) / random.max());
            const auto   next = joint + span * Direction(random);
            bones.push_back(
                {"Joint", joint, next, i ? i - 1 : kNoBone, 6.0 * random() / random.max()});
            const double length = glm::distance(joint, next);
            longest             = std::max(longest, length);
            total += length;
            joint = next;
        }
        const double inner = std::max(0.0, 2 * longest - total);
        bones.push_back({"Support"});
        const Weights support{
            {size, 1}
        };
        const std::vector<Weights> rows(cube.Vertices().Count(), support);
        Session                    rig;
        Check(bool(rig.Bind(cube, bones, rows)));

        /*
         * Alternate the normal iteration budget with a single projection pass.
         * The latter stresses geometric completion even far from singularities.
         */
        IKConstraint constraint;
        constraint.root_             = 0;
        constraint.clamp_            = true;
        constraint.target_.position_ = joint;
        if (trial % 2 == 0) {
            constraint.iterations_ = 1;
        }
        Check(bool(rig.SetIK(size - 1, constraint)));
        const auto saved = rig.TakeSnapshot();
        const auto shown = rig.Preview();
        Check(bool(rig.BeginEdit()));
        for (unsigned step = 0; step < steps; ++step) {
            const auto     axis   = Direction(random);
            const double   radius = step == 0 ? 0 : 1.2 * total * random() / random.max();
            const IKTarget goal{anchor + radius * axis, anchor + scale * Direction(random)};
            const auto     moved = rig.SetIKTarget(size - 1, goal);
            if (!moved) {
                std::fprintf(
                    stderr,
                    "seed %u chain %u step %u status %d residual %.12g\n",
                    kSeed,
                    trial,
                    step,
                    int(moved.status_),
                    moved.distance_);
                Check(false);
            }
            const auto   frames   = rig.EvaluatedBones();
            const Point  tip      = frames[size - 1].tail_;
            const double expected = std::clamp(radius, inner, total);
            const double error    = radius > 0 ? glm::distance(tip, anchor + expected * axis)
                                               : std::abs(glm::distance(tip, anchor) - expected);
            Check(error <= constraint.tolerance_ + 1e-9);
            Check(std::abs(moved.distance_ - glm::distance(tip, goal.position_)) < 1e-9);
            worst          = std::max(worst, error);
            Point previous = anchor;
            for (unsigned i = 0; i < size; ++i) {
                const auto&  posed     = frames[i];
                const auto&  rest      = bones[i];
                const double length    = glm::distance(rest.head_, rest.tail_);
                const double change    = std::abs(glm::distance(posed.head_, posed.tail_) - length);
                const double tolerance = 1e-9 * scale;
                Check(change < tolerance && glm::distance(previous, posed.head_) < tolerance);
                Check(
                    glm::distance(
                        posed.tail_, Point(posed.deformation_ * glm::dvec4(rest.tail_, 1))) <
                    tolerance);
                Check(std::abs(glm::length(posed.rotation_) - 1) < 1e-10);
                drift    = std::max(drift, change);
                previous = posed.tail_;
            }
            Check(std::ranges::equal(cube.Vertices().View(), rig.Preview()->Vertices().View()));
        }
        rig.CancelEdit();
        Check(rig.TakeSnapshot() == saved && rig.Preview() == shown);
    }
    std::printf(
        "IK drag seed %u, %u chains, %u targets, max error %.9g, length drift %.9g\n",
        kSeed,
        count,
        count * steps,
        worst,
        drift);
}

}

/**
 * @brief Runs 100,000 public animation samples, counting all convergence failures.
 * @param argc Argument count including the program.
 * @param argv Pass --stress to add 100,000 drags on independent armatures.
 * @return Nonzero if a reachable or explicitly clamped sample failed.
 */
int main(int argc, char** argv) {
    const auto start    = std::chrono::steady_clock::now();
    unsigned   failures = 0;
    for (unsigned segments : {1, 2, 3, 4, 5, 6, 8, 12, 16, 32}) {
        failures += Sweep(segments, 10000);
    }
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
    std::printf("Rig chain sweep 100000 samples, %u failed, %.3f s\n", failures, elapsed.count());
    if (argc == 2 && std::string_view(argv[1]) == "--stress") {
        Drag(1000, 100);
    } else {
        Drag(8, 10);
    }
    return failures ? 1 : 0;
}
