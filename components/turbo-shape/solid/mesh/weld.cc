/**
 * @file weld.cc
 * @brief Welds source positions with the reconstruction and repair grid traversal orders.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "facets.h"

#include <array>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <glm/common.hpp>

namespace XOS::TS::Solid::Detail::Fit {

namespace {
using Cell = std::array<std::int64_t, 3>;

/**
 * @brief Hashes the signed cell coordinates. Candidates always retain insertion order.
 */
struct Hash {
    /**
     * @brief Combines all three cell coordinates without signed overflow.
     * @param cell Floored coordinates in grid units.
     * @return Bucket hash.
     */
    std::size_t operator()(const Cell& cell) const noexcept {
        return std::uint64_t(cell[0]) * 73856093u ^ std::uint64_t(cell[1]) * 19349663u ^
               std::uint64_t(cell[2]) * 83492791u;
    }
};
}

/**
 * @brief Builds both the stable representative table and the remapped triangle list.
 * @param mesh Empty detached output.
 * @param positions Input coordinates in mm.
 * @param triangles Source indices.
 * @param tolerance Conversion error bound, or zero for repair.
 * @param reach Optional maximum input displacement by welded vertex.
 * @return False for a bad index, invalid coordinates, cancellation or excessive comparisons.
 */
bool Weld(
    MeshRepair&               mesh,
    std::span<const Point>    positions,
    std::span<const Triangle> triangles,
    double                    tolerance,
    std::vector<double>*      reach) {
    const bool repair = tolerance == 0.;
    if (positions.empty() || triangles.empty() || positions.size() >= kNone ||
        triangles.size() > (repair ? 1000000u : 200000u) ||
        (!repair && positions.size() > 600000u)) {
        return false;
    }
    auto lo = positions.front(), hi = lo;
    for (auto p : positions) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            return false;
        }
        lo = glm::min(p, lo);
        hi = glm::max(p, hi);
    }
    const auto epsilon =
        repair ? 1.e-3
               : std::max(
                     1.e-9, std::min(tolerance * 0.01, std::max(1., glm::length(hi - lo)) * 1.e-7));
    const auto width = repair ? 2. * epsilon : epsilon;
    for (int k = 0; k < 3; k++) {
        const auto extent = std::max(std::abs(lo[k]), std::abs(hi[k]));
        if (repair ? extent >= 1.e9 : extent / epsilon > 1.e15) {
            return false;
        }
    }

    auto& points = mesh.positions_;
    points.reserve(positions.size());
    std::unordered_map<Cell, Index, Hash> cells;
    cells.reserve(positions.size());
    std::vector<Index> remap, next;
    remap.reserve(positions.size());
    next.reserve(positions.size());
    std::size_t comparisons = 0;
    for (auto p : positions) {
        if ((remap.size() & 4095u) == 0 && WorkScope::Cancelled()) {
            return false;
        }
        const auto raw  = p / width;
        const auto base = glm::floor(raw);
        Cell       cell{}, step{};
        for (int k = 0; k < 3; ++k) {
            cell[k] = std::int64_t(base[k]);
            step[k] = repair && raw[k] - base[k] < 0.5 ? -1 : 1;
        }
        Index     hit   = kNone;
        const int first = repair ? 0 : -1;
        for (int x = first; x <= 1 && hit == kNone; ++x) {
            for (int y = first; y <= 1 && hit == kNone; ++y) {
                for (int z = first; z <= 1 && hit == kNone; ++z) {
                    const Cell at{
                        cell[0] + x * step[0], cell[1] + y * step[1], cell[2] + z * step[2]};
                    const auto entry = cells.find(at);
                    if (entry == cells.end()) {
                        continue;
                    }
                    for (auto i = entry->second; i != kNone; i = next[i]) {
                        if (!repair && ++comparisons > 8000000) {
                            return false;
                        }
                        const auto delta = points[i] - p;
                        if (repair ? glm::dot(delta, delta) <= epsilon * epsilon
                                   : glm::length(delta) <= epsilon) {
                            hit = i;
                            break;
                        }
                    }
                }
            }
        }
        if (hit == kNone) {
            hit = Index(points.size());
            points.push_back(p);
            next.push_back(kNone);
            const auto [entry, inserted] = cells.emplace(cell, hit);
            if (!inserted) {
                auto tail = entry->second;
                while (next[tail] != kNone) {
                    tail = next[tail];
                }
                next[tail] = hit;
            }
        }
        remap.push_back(hit);
    }
    if (reach && points.size() != positions.size()) {
        reach->assign(points.size(), 0.);
        for (auto t : triangles) {
            for (int k = 0; k < 3; ++k) {
                const auto i = t[k];
                if (i >= positions.size()) {
                    return false;
                }
                const auto j = remap[i];
                (*reach)[j]  = std::max((*reach)[j], glm::distance(positions[i], points[j]));
            }
        }
    }
    auto& result = mesh.triangles_;
    result.reserve(triangles.size());
    for (auto t : triangles) {
        if (t.x >= positions.size() || t.y >= positions.size() || t.z >= positions.size()) {
            return false;
        }
        const Triangle mapped{remap[t.x], remap[t.y], remap[t.z]};
        if (mapped.x != mapped.y && mapped.x != mapped.z && mapped.y != mapped.z) {
            result.push_back(mapped);
        }
    }
    mesh.report_.triangles_before_  = triangles.size();
    mesh.report_.triangles_removed_ = triangles.size() - result.size();
    return repair || !result.empty();
}

}
