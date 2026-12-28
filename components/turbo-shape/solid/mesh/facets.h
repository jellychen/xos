/**
 * @file facets.h
 * @brief Shares the ordered triangle incidence and bounded work used by both conversion passes.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#ifndef TS_SOLID_MESH_FACETS_H
#define TS_SOLID_MESH_FACETS_H

#include "fit.h"
#include "solid/runtime/work-scope.h"
#include <cstdint>
#include <algorithm>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail::Fit {

using Index    = std::uint32_t;
using Triangle = glm::uvec3;
using Point    = glm::dvec3;
using Pair     = std::uint64_t;

/**
 * @brief Sentinel for a missing triangle or opposite use.
 */
inline constexpr Index kNone = ~Index{};

/**
 * @brief Returns a sortable key for a directed side.
 * @param a Tail vertex.
 * @param b Head vertex.
 * @return Both full indices packed without collisions.
 */
[[nodiscard]] constexpr Pair Directed(Index a, Index b) noexcept {
    return (Pair(a) << 32) | b;
}

/**
 * @brief Orders an undirected side by its smaller endpoint.
 * @param a First endpoint.
 * @param b Second endpoint.
 * @return Canonical pair key.
 */
[[nodiscard]] constexpr Pair Edge(Index a, Index b) noexcept {
    return a < b ? Directed(a, b) : Directed(b, a);
}

/**
 * @brief Evaluates the oriented double-area vector in world coordinates.
 * @param mesh Source positions.
 * @param face Valid triangle indices.
 * @return Cross product before normalization.
 */
[[nodiscard]] inline Point Cross(const MeshRepair& mesh, Triangle face) noexcept {
    const auto& p = mesh.positions_;
    return glm::cross(p[face.y] - p[face.x], p[face.z] - p[face.x]);
}

/**
 * @brief Computes the normal of a repair facet.
 * @param n Double-area vector.
 * @return Zero for a collapsed facet.
 */
[[nodiscard]] inline Point Unit(Point n) noexcept {
    const auto length = glm::length(n);
    return length > 1.e-300 ? n / length : Point(0.);
}

/**
 * @brief One directed side in the sorted incidence table.
 */
struct Side {
    /**
     * @brief Endpoint key and original triangle index times three plus side slot.
     */
    Pair  edge_;
    Index use_;
};

/**
 * @brief Groups matching sides without changing source order within each group.
 * @param tris Indexed triangles with three distinct endpoints each.
 * @return Contiguous incidence sorted by undirected side and use.
 */
[[nodiscard]] std::vector<Side> Sides(std::span<const Triangle> tris);

/**
 * @brief Establishes opposite uses and winding across two-sided edges.
 * @param mesh Detached input. Only the triangle winding may change.
 * @param closedOnly Reject open, crowded or inconsistent edges when building a body.
 * @return Component number per triangle, or an empty list on failure.
 */
[[nodiscard]] std::vector<Index> Orient(MeshRepair& mesh, bool closedOnly);

/**
 * @brief Enforces the source repair work limit across splits, edge pairing and fills.
 */
class Budget {
public:

    /**
     * @brief Borrowed cancellation predicate and remaining trial count.
     */
    const std::function<bool()>& stop_;
    std::uint64_t                left_ = 600000000;

    /**
     * @brief Checks cancellation and reserves work before allocation.
     * @param trials Number of additional comparisons.
     * @return False if the operation must abort.
     */
    [[nodiscard]] bool Allow(std::uint64_t trials = 0) {
        if (trials > left_ || WorkScope::Cancelled() || (stop_ && stop_())) {
            return false;
        }
        left_ -= trials;
        return true;
    }
};

/**
 * @brief Welds input vertices with deterministic first-hit grid traversal.
 * @param mesh Empty result populated with the welded positions and noncollapsed facets.
 * @param positions Input positions in mm.
 * @param triangles Candidate triangles with zero-based vertex indices.
 * @param tolerance Source conversion tolerance. Zero selects repair welding.
 * @param reach Optional maximum initial movement of each representative in mm.
 * @return False for malformed or excessive input.
 */
[[nodiscard]] bool Weld(
    MeshRepair&               mesh,
    std::span<const Point>    positions,
    std::span<const Triangle> triangles,
    double                    tolerance,
    std::vector<double>*      reach = nullptr);

/**
 * @brief Cancels opposite triangle pairs and handles excess same-way copies.
 * @param mesh Welded mesh.
 * @param repair Keep only one majority copy during repair.
 */
void DropCopies(MeshRepair& mesh, bool repair);

/**
 * @brief Resolves unmatched corners and removes unsupported crowded facets.
 * @param mesh Detached indexed input.
 * @param budget Shared stop and work limit.
 * @return True if a consistent sheet orientation exists.
 */
[[nodiscard]] bool Junctions(MeshRepair& mesh, Budget& budget);

/**
 * @brief Subdivides the opposite face of a narrow cap or contracts a short edge.
 * @param mesh Repaired triangle buffer.
 * @param budget Shared cancellation context.
 * @param reach Cumulative movement per representative in mm.
 * @return True unless interrupted.
 */
[[nodiscard]] bool Slivers(MeshRepair& mesh, Budget& budget, std::vector<double>& reach);

/**
 * @brief Closes simple boundary cycles and records rims left open.
 * @param mesh Consistently wound sheets.
 * @param budget Shared work and cancellation limits.
 * @return False on an unsafe or interrupted fill.
 */
[[nodiscard]] bool Fill(MeshRepair& mesh, Budget& budget);

}

#endif
