/**
 * @file shell-validation.cc
 * @brief Validates complete shell geometry before committing a new thickness.
 */

#include "shell-validation.h"

#include "surface/algorithms/normals.h"

namespace XOS::TS::Surface::Doctor {

/**
 * @brief Preserves edge direction and closed shell connectivity at the requested thickness.
 * @param source Control surface or the last accepted drag version.
 * @param candidate Newly offset private copy.
 * @param partners Optional original vertex to back vertex correspondence.
 * @return True only after a complete inspection.
 */
bool AcceptShell(const Mesh& source, Mesh& candidate, std::span<const Vertex> partners) {
    for (auto edge : source.Edges()) {
        const auto a = source.GetVertex(edge, 0), b = source.GetVertex(edge, 1);
        const auto initial = source.GetPosition(b) - source.GetPosition(a);
        const auto aligned = [&](Vertex u, Vertex v) {
            const auto delta = candidate.GetPosition(v) - candidate.GetPosition(u);
            return Dot(initial, delta) > 0;
        };
        if (!aligned(a, b) ||
            (!partners.empty() && !aligned(partners[a.Index()], partners[b.Index()]))) {
            return false;
        }
    }
    if (!candidate.IsManifoldTopology(true)) {
        return false;
    }
    return RefreshNormalCaches(candidate);
}

}
