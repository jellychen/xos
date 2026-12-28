/**
 * @file grid.cc
 * @brief Check spatial hash queries, stable permutations and bounded gathers.
 */

#include "grid.h"
#include "comparison.h"

#include <parallix/core/hash-grid.h>
#include <parallix/core/nodes/hash-grid.h>
#include <parallix/core/nodes/warp.h>

#include <array>
#include <fstream>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {

/**
 * @brief Record a grid probe with candidate and exact neighborhood sums.
 * @return Reusable graph.
 * @throws std::logic_error For invalid graph operations.
 */
Kernel GridProbe() {
    return Kernel([] {
        /*
         * Probe both ordering conventions and gather a different weight per point.
         */
        const auto table      = Table("grid");
        const auto radii      = Input("radii");
        const auto weights    = Input("weights");
        const auto sorted     = Buffer("sorted");
        const auto candidates = Buffer("candidates");
        const auto neighbors  = Buffer("neighbors");
        const auto i          = Tid();
        const auto radius     = radii[i];
        const auto center     = HashGridPoint(table, i);
        const auto point      = Exercised::Apply("hash_grid_point_id", std::array{table, i});
        sorted.Store(i, Float(point));

        /*
         * Exhaust a resumable cursor, then check a repeated call cannot restart it.
         */
        const auto query = Exercised::Apply(
            "hash_grid_query", std::array{table, center.x_, center.y_, center.z_, radius});
        const auto id  = Local(UInt(0));
        const auto raw = Local(Constant(0));
        While(
            [&] { return Exercised::Apply("hash_grid_query_next", std::array{query, id}); },
            [&] { raw.Set(raw.Get() + weights[id.Get()]); });
        If(Exercised::Apply("hash_grid_query_next", std::array{query, id}),
           [&] { raw.Set(Constant(-1)); });
        candidates.Store(i, raw.Get());

        /*
         * Group -1 must match as an exact bit pattern. Invalid gathers give zero.
         */
        const auto sum = Local(weights[Count()]);
        HashGridNeighbors(table, center, radius, UInt(0xffffffffu), [&](Value j) {
            sum.Set(sum.Get() + weights[j]);
        });
        neighbors.Store(i, sum.Get());
    });
}

/**
 * @brief Compare grouped and rebuilt grids to Warp and direct all-pairs searches.
 * @param computer Execution device for all probes.
 * @throws std::runtime_error For mismatched outputs or missing fixtures.
 */
void TestGrid(const Computer& computer) {
    /*
     * One bit per point lets the reference distinguish every candidate set.
     * Include duplicates, signed groups, hash collisions and a zero radius.
     */
    const auto             graph = GridProbe();
    HashGrid               grid(4, 3, 2);
    std::array<Point3, 12> points{
        {{-0.25f, 0, 0},
         {0, 0, 0},
         {0.25f, 0, 0},
         {0.5f, 0, 0},
         {-0.25f, 0, 0},
         {1.75f, 0, 0},
         {0, -1.5f, 0},
         {0, 0, 1},
         {-1, -1, -1},
         {1, 1, 1},
         {0, 0.25f, 0},
         {-0.5f, -0.5f, -0.5f}}
    };
    const std::array<std::int32_t, 12> groups{-1, 2, -1, 0, -1, 2, 0, -1, -1, 2, -1, 0};
    std::array<float, 12> radii{0, 0.25f, 0.5f, 1, 0.25f, 0, 4, 0.5f, 1, 10, 0.25f, 0.75f};
    std::array<float, 12> weights{}, sorted{}, candidates{}, neighbors{};
    for (std::size_t i = 0; i < weights.size(); ++i) {
        weights[i] = static_cast<float>(1u << i);
    }
    std::ifstream reference("benchmark/parallix/grid-reference.txt");
    for (bool grouped : {true, false}) {
        grid.Build(
            points,
            0.5f,
            grouped ? std::span<const std::int32_t>(groups) : std::span<const std::int32_t>{});
        computer.Run(graph, {radii, weights, sorted, candidates, neighbors}, {}, {grid.Words()});
        for (std::size_t i = 0; i < points.size(); ++i) {
            for (auto actual : {sorted[i], candidates[i], neighbors[i]}) {
                Observe("grid", actual);
                float expected = 0;
                if (!(reference >> expected) || actual != expected) {
                    throw std::runtime_error(
                        "Warp grid mismatch at " + std::to_string(i) + ": " +
                        std::to_string(actual) + " vs " + std::to_string(expected));
                }
            }
        }
    }

    /*
     * Change point count, positions, grid dimensions and cell size without
     * recording another graph. Compare every lane to a quadratic search.
     */
    constexpr std::size_t      kCount = 113;
    HashGrid                   dynamic(7, 5, 3);
    std::array<Point3, kCount> positions{};
    std::array<float, kCount>  sizes{}, masses{}, order{}, raw{}, sums{};
    for (std::size_t i = 0; i < kCount; ++i) {
        positions[i] = {
            float(i * 37 % 23) * 0.125f - 1,
            float(i * 13 % 19) * 0.25f - 2,
            float(i * 5 % 17) * 0.125f - 1};
        masses[i] = float(i + 1);
        sizes[i]  = i % 7 == 0 ? 16.0f : float(i % 6) * 0.25f;
    }
    for (float width : {0.5f, 1.25f}) {
        dynamic.Build(positions, width);
        computer.Run(graph, {sizes, masses, order, raw, sums}, {}, {dynamic.Words()});
        for (std::size_t i = 0; i < kCount; ++i) {
            float expected = 0;
            for (std::size_t j = 0; j < kCount; ++j) {
                float distance = 0;
                for (std::size_t axis = 0; axis < 3; ++axis) {
                    const auto delta = positions[i][axis] - positions[j][axis];
                    distance += delta * delta;
                }
                if (distance <= sizes[i] * sizes[i]) {
                    expected += masses[j];
                }
            }
            if (sums[i] != expected || raw[i] < sums[i]) {
                throw std::runtime_error("Grid differs from all-pairs search");
            }
        }
        positions[0] = {-15, 10, 1};
        positions[1] = positions[2];
    }

    /*
     * Remove all points. No candidate or gather from the previous build may survive.
     */
    dynamic.Build({}, 1.0f);
    computer.Run(graph, {radii, weights, sorted, candidates, neighbors}, {}, {dynamic.Words()});
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (candidates[i] != 0 || neighbors[i] != 0 || sorted[i] != float(UINT32_MAX)) {
            throw std::runtime_error("Empty grid retained stale data");
        }
    }
}

}  // namespace XOS::Parallix
