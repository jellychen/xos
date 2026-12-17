/**
 * @file uv-test.cc
 * @brief Checks UV call compatibility, pins, seams, topology rejection and repeatability.
 */

#include "uv-shapes.h"
#include <unfold/uv.h>

#include <stdexcept>
#include <type_traits>

namespace {
using namespace XOS::TS;
using Pair = std::array<float, 2>;
static_assert(std::is_same_v<decltype(&UV::Solve), void (UV::*)(bool, bool, bool, bool)>);
static_assert(std::is_same_v<
              decltype(&UV::GeoAddFace),
              void (UV::*)(UV::KEY, size_t, const UV::KEY*, const float**, float**)>);

/**
 * @brief Turns a failed geometry contract into a test failure in all build modes.
 * @param valid Condition under test.
 * @param message Diagnostic on failure.
 */
void Verify(bool valid, const char* message) {
    if (!valid) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Reuses the same solver through successful and unsuccessful construction cycles.
 */
void Lifecycle() {
    UV solver;
    for (int pass = 0; pass < 20; ++pass) {
        const auto        shape = Test::Generate(pass, 2, 1);
        std::vector<Pair> result(shape.triangles_.size() * 3);
        solver.GeoBegin();
        unsigned int f = 0;
        for (const auto& tri : shape.triangles_) {
            const float* xyz[] = {
                shape.points_[tri[0]].data(),
                shape.points_[tri[1]].data(),
                shape.points_[tri[2]].data()};
            float* uv[] = {
                result[f * 3].data(), result[f * 3 + 1].data(), result[f * 3 + 2].data()};
            solver.GeoAddFace(f++, 3, tri.data(), xyz, uv);
        }

        for (auto edge : shape.seams_) {
            solver.GeoSetSeam(edge.data());
        }
        solver.GeoEnd(true, true);
        const size_t expected = pass == 19 ? 6 : (pass == 15 || pass == 18 ? 2 : 1);
        Verify(solver.ChartCount() == expected, "unexpected island count");
        Verify(solver.TrySolve() && solver.FailedCount() == 0, "parameterization failed");
        const auto snapshot = result;
        solver.Restore();
        for (const auto& p : result) {
            Verify(p == Pair{}, "restore modified a corner");
        }
        solver.Flush();
        Verify(result == snapshot, "flush lost a corner");
        solver.Solve(true, false, false, false);
        solver.Solve();
        Verify(result == snapshot, "atlas transforms accumulated across calls");
        Verify(solver.Relax(2, .25), "stretch relaxation failed");
        solver.GeoBegin();
        Verify(!solver.TrySolve(), "unconstructed chart must fail");
        solver.GeoEnd();
        Verify(!solver.TrySolve(), "empty chart must fail");
    }
}

/**
 * @brief Checks that the two endpoints of a pinned edge survive a new live solve.
 */
void Pins() {
    UV solver;
    solver.GeoBegin();
    const float   a[] = {0, 0, 0}, b[] = {1, 0, 0}, c[] = {0, 1, 0};
    const float*  positions[] = {a, b, c};
    const UV::KEY ids[]       = {3, 4, 5};
    Pair          origin{2, 3}, end{4, 3}, last{};
    float*        uv[]   = {origin.data(), end.data(), last.data()};
    const bool    pins[] = {true, true, false};
    solver.GeoAddFaceWithPins(9, 3, ids, positions, uv, nullptr, pins);
    solver.GeoEnd();
    Verify(solver.TrySolve(), "pinned solve failed");
    Verify(origin == Pair{2, 3} && end == Pair{4, 3} && std::abs(last[1] - 5) < 1e-5f, "pin drift");
    end[0] = 5;
    Verify(solver.TrySolve() && std::abs(last[1] - 6) < 1e-5f, "live pin was stale");
    solver.Restore();
    Verify(end == Pair{4, 3} && last == Pair{}, "initial pins lost");
}

/**
 * @brief Ensures invalid input is rejected before any borrowed pair is modified.
 * @throws std::runtime_error Zero-length edge accepted.
 */
void Rejection() {
    UV solver;
    solver.GeoBegin();
    const float   point[3]{};
    const float*  xyz[] = {point, point, point};
    Pair          p{3, 7};
    float*        uv[]  = {p.data(), p.data(), p.data()};
    const UV::KEY ids[] = {0, 0, 1};
    try {
        solver.GeoAddFace(0, 3, ids, xyz, uv);
    } catch (const std::invalid_argument&) {
        Verify(p == Pair{3, 7}, "invalid face overwrote UVs");
        return;
    }

    throw std::runtime_error("zero-length edge accepted");
}
}

/**
 * @brief Executes the UV API contract tests.
 * @return Zero on success.
 */
int main() {
    Lifecycle();
    Pins();
    Rejection();
}
