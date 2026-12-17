/**
 * @file subdivision-test.cc
 * @brief Rejects malformed control meshes and verifies that cached plans survive rejected edits.
 */

#include <subdivision/subdivision.h>
#include <subdivision/subdivision-consecutiveness.h>

#include <array>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {
using namespace XOS::TS::Parallel;

/**
 * @brief Keeps validation active in optimized builds.
 * @param passed Expected condition.
 * @throws std::runtime_error When a subdivision invariant fails.
 */
void Check(bool passed) {
    if (!passed) {
        throw std::runtime_error("Invalid Catmull-Clark output or lost cached topology");
    }
}

/**
 * @brief Exercises an open quad and retries the cached plan after invalid topology updates.
 */
void CheckPlan() {
    std::array<float, 12>      points{0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0};
    unsigned                   degree = 4;
    std::array<unsigned, 4>    corners{0, 1, 2, 3};
    SubdivisionConsecutiveness plan;
    Check(plan.BuildTopo({4, 1, &degree, corners.data()}, 2));
    Check(plan.Exec(points.data(), 4) && plan.nverts_ == 25 && plan.nfaces_ == 16);

    /*
     * Cached geometry and the ordered corner buffer must remain usable when a
     * replacement plan fails. A boundary fan plus a second closed fan at the same
     * vertex is deliberately included alongside more obvious edge failures.
     */
    const auto*                      vertices = plan.verts_.Data();
    const auto*                      topology = plan.vert_indices_.Data();
    const std::vector<PositionV3F32> saved(vertices, vertices + plan.nverts_);
    const auto                       reject = [&](unsigned              count,
                            std::vector<unsigned> sizes,
                            std::vector<unsigned> indices) {
        Check(!plan.BuildTopo({count, unsigned(sizes.size()), sizes.data(), indices.data()}, 1));
        Check(
            plan.Level() == 2 && topology == plan.vert_indices_.Data() &&
            vertices == plan.verts_.Data() && plan.Exec(points.data(), 4));
        Check(std::memcmp(vertices, saved.data(), saved.size() * sizeof(PositionV3F32)) == 0);
    };
    reject(4, {3, 3}, {0, 1, 2, 0, 1, 3});
    reject(5, {3, 3, 3}, {0, 1, 2, 1, 0, 3, 0, 1, 4});
    reject(5, {6}, {0, 1, 2, 0, 3, 4});
    reject(5, {3, 3}, {0, 1, 2, 0, 3, 4});
    reject(6, {3, 3, 3, 3, 3}, {0, 1, 2, 0, 3, 1, 1, 3, 2, 2, 3, 0, 0, 4, 5});
    reject(7, {3, 3, 3, 3, 3, 3, 3, 3}, {0, 1, 2, 0, 3, 1, 1, 3, 2, 2, 3, 0,
                                         0, 4, 5, 0, 6, 4, 4, 6, 5, 5, 6, 0});
    reject(4, {3}, {0, 1, 2});
    reject(3, {3}, {0, 1, 3});

    Subdivision result;
    Check(result.CheckAndExec({4, 1, points.data(), &degree, corners.data(), true}, 2));
    Check(std::memcmp(result.verts_.Data(), vertices, saved.size() * sizeof(PositionV3F32)) == 0);
    Check(std::memcmp(result.vert_indices_.Data(), topology, 64 * sizeof(unsigned)) == 0);
    points[0] = std::numeric_limits<float>::infinity();
    Check(!plan.Exec(points.data(), 4));
    Check(std::memcmp(vertices, saved.data(), saved.size() * sizeof(PositionV3F32)) == 0);
    plan.Reset();
    Check(!plan.IsTopoBuilded() && !plan.Exec(points.data(), 4));
}
}

/**
 * @brief Runs the cached and one-shot subdivision regression checks.
 * @return Zero on success.
 */
int main() {
    CheckPlan();
    return 0;
}
