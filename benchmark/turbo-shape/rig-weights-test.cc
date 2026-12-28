/**
 * @file rig-weights-test.cc
 * @brief Exercises weight diagnostics, rest-space heat refresh and exact COW rollback.
 */

#include "rig/rig.h"
#include "soup/doctor/doctor.h"
#include "soup/embedded/shapes.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string_view>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Rig;
using Ids   = std::vector<uint32_t>;
using Table = std::vector<Weights>;
using Clock = std::chrono::steady_clock;

/**
 * @brief Keeps verification active in optimized benchmarks.
 * @param valid Expected invariant.
 * @param site Originating source line.
 * @throws std::runtime_error When an editor invariant fails.
 */
void Check(bool valid, std::source_location site = std::source_location::current()) {
    if (!valid) {
        std::fprintf(stderr, "Weight regression at line %u\n", site.line());
        throw std::runtime_error("Unexpected weight state");
    }
}

/**
 * @brief Reports a rejected operation together with the first failing vertex.
 * @param result Expected success.
 * @param site Originating source line.
 * @throws std::runtime_error For an unexpected diagnostic.
 */
void Check(Result result, std::source_location site = std::source_location::current()) {
    if (!result) {
        std::fprintf(stderr, "Weight status %d vertex %u\n", int(result.status_), result.vertex_);
        Check(false, site);
    }
}

/**
 * @brief Verifies exact membership, order and floating point values.
 * @param a Previously saved row or independent reference.
 * @param b Session data.
 * @return True when every stored contribution agrees.
 */
bool Same(std::span<const Influence> a, std::span<const Influence> b) {
    return std::ranges::equal(a, b, [](const Influence& left, const Influence& right) {
        return left.bone_ == right.bone_ && left.weight_ == right.weight_;
    });
}

/**
 * @brief Checks imported rows before sorting or normalization and distinguishes warnings.
 */
void Diagnose() {
    const Table raw{
        {},
        {{0, 0}, {1, 0}},
        {{0, 0.25}, {1, 0.5}},
        {{1, 0.5}, {0, 0.25}, {1, 0.25}},
        {{3, 1}, {kNoBone, 0}},
        {{0, -0.1}, {1, 1.1}},
        {{0, std::numeric_limits<double>::infinity()},
         {1, std::numeric_limits<double>::quiet_NaN()}},
        {{1, 0.5}, {0, 0.5}, {2, 0}}
    };
    const auto report = WeightReport::Inspect(raw, 3, 1);
    Check(!report.IsValid() && report.vertices_ == raw.size() && report.bones_ == 3);
    Check(report.unweighted_ == Ids{0, 1, 4, 5, 6});
    Check(report.unnormalized_ == Ids{0, 1, 2});
    Check(report.invalid_bones_ == Ids{4} && report.invalid_values_ == Ids{5, 6});
    Check(report.duplicates_ == Ids{3} && report.unused_bones_ == Ids{2});
    Check(report.over_limit_ == Ids{2, 3, 7} && report.max_influences_ == 2);
    const auto warning = WeightReport::Inspect(std::span(raw).last(1), 3, 1);
    Check(warning.IsValid() && warning.over_limit_ == Ids{0} && warning.unused_bones_ == Ids{2});
    Check(!WeightReport::Inspect({}, 3).IsValid() && !WeightReport::Inspect(raw, 0).IsValid());

    Session rig;
    Check(!rig.InspectWeights().IsValid() && !rig.CanUndo() && !rig.CanRedo());
    Check(!rig.RefreshWeights() && !rig.IsLocked(0) && rig.ChangedWeights({}).empty());
}

/**
 * @brief Checks exact heat shares on coincident sources while retaining protected paint.
 */
void LockedRefresh() {
    Soup mesh;
    SoupShapes::Sphere(&mesh, 1, 16, 10);
    const std::array<Bone, 3> bones{
        {{"A"}, {"B"}, {"Locked"}}
    };
    const size_t count = mesh.Vertices().Count();
    Check(count > 130);

    /*
     * Three pages include locked zeros, missing memberships and a fully locked point.
     * Coincident free sources must split the available weight equally.
     */
    Table original(
        count,
        Weights{
            {0,  0.5},
            {1, 0.25},
            {2, 0.25}
    });
    original[0] = {
        {0, 1},
        {2, 0}
    };
    original[63] = {
        {0, 1}
    };
    original[64] = {
        {2, 1}
    };
    Session rig;
    Check(rig.Bind(mesh, bones, original));
    Check(rig.Lock(2, true));
    Check(rig.IsLocked(2) && !rig.IsLocked(3));
    Check(rig.CanUndo() && !rig.CanRedo());
    const auto  saved    = rig.TakeSnapshot();
    const auto* retained = rig.GetWeights(70).data();
    const auto* modified = rig.GetWeights(129).data();
    Check(rig.RefreshWeights({}) && rig.TakeSnapshot() == saved);
    const auto rejected = rig.RefreshWeights(Ids{0, UINT32_MAX});
    Check(rejected.status_ == Status::INVALID && rig.TakeSnapshot() == saved);
    Check(rig.RefreshWeights(Ids{129, 0, 63, 0, 64}));
    Check(rig.ChangedWeights(saved) == Ids{0, 63, 129});
    Check(retained == rig.GetWeights(70).data() && modified != rig.GetWeights(129).data());
    Check(Same(
        rig.GetWeights(0),
        Weights{
            {0, 0.5},
            {1, 0.5},
            {2,   0}
    }));
    Check(Same(
        rig.GetWeights(63),
        Weights{
            {0, 0.5},
            {1, 0.5}
    }));
    Check(Same(rig.GetWeights(64), original[64]));
    Check(Same(
        rig.GetWeights(129),
        Weights{
            {0, 0.375},
            {1, 0.375},
            {2,  0.25}
    }));
    const auto selected = rig.TakeSnapshot();
    Check(rig.RefreshWeights(Ids{0, 63, 129}) && rig.TakeSnapshot() == selected);
    Check(rig.Undo() && rig.CanRedo() && rig.TakeSnapshot() == saved);
    Check(rig.GetWeights(129).data() == modified);
    Check(rig.ChangedWeights(selected) == Ids{0, 63, 129});
    for (uint32_t v = 0; v < count; ++v) {
        Check(Same(original[v], rig.GetWeights(v)));
    }
    Check(rig.Redo() && rig.TakeSnapshot() == selected);

    /*
     * A table failure in the last row must discard earlier private writes.
     */
    auto bad   = original;
    bad.back() = {
        {0, 0.5},
        {2, 0.5}
    };
    const auto locked = rig.SetWeights(bad);
    Check(locked.status_ == Status::LOCKED && locked.vertex_ == count - 1);
    bad.back() = {
        {0, 0.5},
        {0, 0.5}
    };
    const auto duplicate = rig.SetWeights(bad);
    Check(duplicate.status_ == Status::INVALID_WEIGHTS && duplicate.vertex_ == count - 1);
    Check(!rig.SetWeights(std::span(bad).first(2)) && rig.TakeSnapshot() == selected);
    Check(rig.SetWeights(original));
    Check(rig.ChangedWeights(saved).empty() && rig.Undo() && rig.TakeSnapshot() == selected);
    Check(rig.BeginEdit());
    Check(!rig.CanUndo() && !rig.CanRedo());
    Check(rig.RefreshWeights());
    Check(rig.Lock(0, true));
    Check(rig.Lock(1, true));
    const auto frozen = rig.TakeSnapshot();
    Check(rig.RefreshWeights() && rig.TakeSnapshot() == frozen);
    rig.CancelEdit();
    Check(rig.TakeSnapshot() == selected && rig.CanRedo() && !rig.IsLocked(0));

    std::vector<float> overlay(count, -1);
    Check(!rig.CopyWeights(3, overlay) && !rig.CopyWeights(0, std::span(overlay).first(2)));
    Check(std::ranges::all_of(overlay, [](float weight) { return weight == -1; }));
    Check(rig.CopyWeights(2, overlay));
    Check(overlay[0] == 0 && overlay[63] == 0 && overlay[64] == 1 && overlay[129] == 0.25);
    Check(rig.InspectWeights(2).IsValid() && rig.ChangedWeights({}).size() == count);
}

/**
 * @brief Rejects a weight change that collapses the current pose even with valid rows.
 */
void RejectCollapse() {
    Soup mesh;
    SoupShapes::Cube(&mesh, 2, 2, 2);
    const std::array<Bone, 2> bones{
        {{"Static"}, {"Twist"}}
    };
    Session rig;
    Check(rig.Bind(
        mesh,
        bones,
        Table(
            mesh.Vertices().Count(),
            Weights{
                {0, 1}
    })));
    Pose half;
    half.quaternion_ = glm::dquat(0, 0, 1, 0);
    Check(rig.KeyPose(1, 0, half));
    rig.SetPlaybackCache(64 * 1024);
    Check(rig.SetFrame(0));
    const auto saved   = rig.TakeSnapshot();
    const auto preview = rig.Preview();
    const auto bytes   = rig.PlaybackBytes();
    Check(bytes != 0);
    Check(rig.RefreshWeights().status_ == Status::UNSAFE_MESH);
    Check(
        rig.SetWeights(Table(
                           mesh.Vertices().Count(),
                           Weights{
                               {0, 0.5},
                               {1, 0.5}
    }))
            .status_ == Status::UNSAFE_MESH);
    Check(rig.TakeSnapshot() == saved && rig.Preview() == preview && rig.PlaybackBytes() == bytes);
    Check(rig.Undo() && !rig.CanUndo() && rig.CanRedo());
    Check(rig.Redo() && rig.TakeSnapshot() == saved);
}

/**
 * @brief Compares full and partial refresh against an independent rest binding after a mesh edit.
 * @param iterations Number of separately generated ellipsoids.
 */
void RefreshSweep(unsigned iterations) {
    const std::array<Bone, 2> bones{
        {{"Upper"}, {"Lower", {0, 1, 0}, {0, 2, 0}, 0}}
    };
    size_t     comparisons = 0, rejected = 0;
    const auto start = Clock::now();
    for (unsigned test = 0; test < iterations; ++test) {
        Soup mesh;
        SoupShapes::Sphere(&mesh, 1, 12 + test % 10, 8 + test % 9);
        for (auto& point : mesh.Vertices().View()) {
            point = {0.25f * point.x, 1 + 0.7f * point.z, -0.2f * point.y};
        }
        const auto  count = mesh.Vertices().Count();
        const Table manual(
            count,
            Weights{
                {0, 0.625},
                {1, 0.375}
        });
        Session rig, reference;
        Check(rig.Bind(mesh, bones, manual));
        const auto oldRest = rig.TakeSnapshot();
        for (auto& point : mesh.Vertices().View()) {
            point.x *= 0.75f + 0.0004f * test;
        }
        Check(rig.SetPositions(mesh.Vertices().View()));
        Check(rig.ChangedWeights(oldRest).size() == count);
        Check(reference.Bind(*rig.Rest(), bones));
        Check(rig.SetSkinning(test % 2 ? Skinning::LINEAR : Skinning::DUAL_QUATERNION));
        IKConstraint chain;
        chain.root_   = 0;
        chain.target_ = {
            {0, 1.97, 0},
            glm::dvec3(1, 0, 0)
        };
        Check(rig.SetIK(1, chain));
        Check(rig.KeyIK(1));
        Check(rig.KeyPose(1, 0, {}));
        Check(rig.SetFrame(7.5));
        Check(reference.SetSkinning(rig.GetSkinning()));
        Check(reference.SetIK(1, chain));
        const auto             manualSkin = rig.Preview();
        const auto             shown      = manualSkin->Vertices().View();
        std::vector<glm::vec3> target(shown.begin(), shown.end());
        for (auto& point : target) {
            point.z += 0.001f;
        }
        Check(rig.SetCorrective(1, target, 0.1));

        /*
         * Group multiple passes into one history entry. A fresh independent
         * binding of the edited rest mesh must produce the same unlocked rows.
         */
        const auto keys   = rig.GetKeys(1);
        const auto goals  = rig.GetIKKeys(1);
        const auto rest   = rig.Rest();
        const auto saved  = rig.TakeSnapshot();
        const auto before = rig.Preview();
        Check(rig.BeginEdit());
        const auto chosen = uint32_t(test % count);

        /*
         * Stitch the selected position of the independent full solution into
         * the original preview. A single discontinuous row can invert a face.
         */
        auto       expected = before->Duplicate();
        const auto delta    = target[chosen] - shown[chosen];
        expected->SetPosition(chosen, reference.Preview()->GetPosition(chosen) + delta);
        const bool safe   = SoupDoctor::Inspect(*expected).IsClean();
        const auto result = rig.RefreshWeights(Ids{chosen});
        if (safe) {
            Check(result);
            Check(
                glm::distance(expected->GetPosition(chosen), rig.Preview()->GetPosition(chosen)) <
                1e-6f);
        } else {
            ++rejected;
            Check(result.status_ == Status::UNSAFE_MESH);
            Check(rig.TakeSnapshot() == saved && rig.Preview() == before);
        }
        for (uint32_t v = 0; v < count; ++v) {
            Check(Same(
                rig.GetWeights(v),
                safe && v == chosen ? reference.GetWeights(v)
                                    : std::span<const Influence>(manual[v])));
        }
        Check(rig.RefreshWeights());
        Check(rig.EndEdit());
        const auto after = rig.TakeSnapshot();
        Check(rig.RefreshWeights() && after == rig.TakeSnapshot());
        Check(rig.Rest() == rest && rig.GetKeys(1) == keys && rig.GetIKKeys(1) == goals);
        Check(rig.Frame() == 7.5 && rig.GetIK(1)->enabled_);
        Check(rig.InspectWeights().IsValid() && SoupDoctor::Inspect(*rig.Preview()).IsClean());
        for (uint32_t v = 0; v < count; ++v) {
            Check(Same(rig.GetWeights(v), reference.GetWeights(v)));
        }
        comparisons += 2 * count;
        for (uint32_t v = 0; v < count; ++v) {
            const auto position = reference.Preview()->GetPosition(v) + (target[v] - shown[v]);
            Check(glm::distance(position, rig.Preview()->GetPosition(v)) < 1e-6f);
        }
        const auto refreshed = rig.Preview();
        Check(rig.Undo() && rig.TakeSnapshot() == saved);
        Check(std::ranges::equal(before->Vertices().View(), rig.Preview()->Vertices().View()));
        Check(rig.Redo() && rig.TakeSnapshot() == after);
        Check(std::ranges::equal(refreshed->Vertices().View(), rig.Preview()->Vertices().View()));
        Check(rig.ClearCorrective(1));
        Check(
            std::abs(refreshed->GetPosition(0).z - rig.Preview()->GetPosition(0).z - 0.001) < 1e-6);
        Check(rig.Rollback(saved));
        Check(rig.ChangedWeights(saved).empty());
        Check(std::ranges::equal(before->Vertices().View(), rig.Preview()->Vertices().View()));
    }
    std::printf(
        "Weight refresh %u meshes, %zu row comparisons, %zu unsafe partial edits rejected, %.3f "
        "s\n",
        iterations,
        comparisons,
        rejected,
        std::chrono::duration<double>(Clock::now() - start).count());
}

/**
 * @brief Times full heat refresh separately from a one-point selection on the same field.
 */
void HeatCost() {
    Soup mesh;
    SoupShapes::Sphere(&mesh, 1, 100, 102);
    const size_t              count = mesh.Vertices().Count();
    const std::array<Bone, 2> bones{
        {{"A"}, {"B"}}
    };
    const Weights half{
        {0, 0.5},
        {1, 0.5}
    };
    Session rig;
    Check(rig.Bind(
        mesh,
        bones,
        Table(
            count,
            Weights{
                {0, 1}
    })));
    const auto                    saved = rig.TakeSnapshot();
    const std::array<uint32_t, 1> selection{42};
    double                        single = 0, full = 0;
    constexpr int                 kRuns = 5;
    for (int i = 0; i < kRuns; ++i) {
        const auto start = Clock::now();
        Check(rig.RefreshWeights(selection));
        single += std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        Check(rig.ChangedWeights(saved) == Ids{42} && Same(rig.GetWeights(42), half));
        Check(rig.Undo() && rig.TakeSnapshot() == saved);
        const auto reset = Clock::now();
        Check(rig.RefreshWeights());
        full += std::chrono::duration<double, std::milli>(Clock::now() - reset).count();
        for (uint32_t v = 0; v < count; ++v) {
            Check(Same(rig.GetWeights(v), half));
        }
        Check(rig.Undo() && rig.TakeSnapshot() == saved);
    }
    std::printf(
        "Weight heat %zu vertices, %d passes, mean selected %.3f full %.3f ms\n",
        count,
        kRuns,
        single / kRuns,
        full / kRuns);
}

/**
 * @brief Measures a single-row COW edit and compares the overlay against known values.
 */
void LargeTable() {
    Soup mesh;
    SoupShapes::Sphere(&mesh, 1, 320, 315);
    const size_t count = mesh.Vertices().Count();
    Check(count >= 100000);
    const std::array<Bone, 2> bones{
        {{"A"}, {"B"}}
    };
    Session rig;
    Check(rig.Bind(
        mesh,
        bones,
        Table(
            count,
            Weights{
                {0, 1}
    })));
    const auto         saved     = rig.TakeSnapshot();
    const auto*        untouched = rig.GetWeights(0).data();
    std::vector<float> overlay(count);
    double             edit = 0, delta = 0, inspect = 0, copy = 0;
    constexpr int      kPasses = 100;
    for (uint32_t i = 0; i < kPasses; ++i) {
        const uint32_t v     = 64 + (i * 7919) % (count - 64);
        const auto     start = Clock::now();
        Check(rig.SetWeights(
            v,
            Weights{
                {0, 0.25},
                {1, 0.75}
        }));
        const auto edited   = Clock::now();
        const auto changes  = rig.ChangedWeights(saved);
        const auto compared = Clock::now();
        const auto report   = rig.InspectWeights(1);
        const auto audited  = Clock::now();
        Check(rig.CopyWeights(1, overlay));
        const auto copied = Clock::now();
        edit += std::chrono::duration<double, std::milli>(edited - start).count();
        delta += std::chrono::duration<double, std::milli>(compared - edited).count();
        inspect += std::chrono::duration<double, std::milli>(audited - compared).count();
        copy += std::chrono::duration<double, std::milli>(copied - audited).count();
        Check(report.IsValid() && report.over_limit_ == Ids{v} && changes == Ids{v});
        Check(rig.GetWeights(0).data() == untouched);
        for (size_t j = 0; j < count; ++j) {
            Check(overlay[j] == (v == j ? 0.75f : 0.f));
        }
        Check(rig.Undo() && rig.TakeSnapshot() == saved);
    }
    std::printf(
        "Weight rest mesh %zu vertices, %d passes, mean edit %.6f delta %.6f inspect %.6f overlay "
        "%.6f ms\n",
        count,
        kPasses,
        edit / kPasses,
        delta / kPasses,
        inspect / kPasses,
        copy / kPasses);
}

}

/**
 * @brief Runs deterministic editor checks and optional large-table stress.
 * @param argc Number of command line arguments.
 * @param argv Pass --stress for a thousand edited meshes and 100,000-vertex COW checks.
 * @return Zero on complete success.
 */
int main(int argc, char** argv) {
    const bool stress = argc == 2 && std::string_view(argv[1]) == "--stress";
    if (argc != 1 && !stress) {
        return 2;
    }
    Diagnose();
    LockedRefresh();
    RejectCollapse();
    RefreshSweep(stress ? 1000 : 5);
    if (stress) {
        HeatCost();
        LargeTable();
    }
    std::puts("Rig weight tests passed");
    return 0;
}
