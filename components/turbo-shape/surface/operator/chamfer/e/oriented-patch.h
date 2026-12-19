/**
 * @file oriented-patch.h
 * @brief Orients bevel polygons from the unoccupied sides of their incident edges.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_ORIENTED_PATCH_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_ORIENTED_PATCH_H

#include "surface/mesh.h"
#include "surface/topology-exception.h"

#include <algorithm>
#include <unordered_set>
#include <vector>

namespace XOS::TS::Surface::Chamfer::E::Detail {

/**
 * @brief Attaches one disk in the only winding compatible with the existing patch.
 * @param mesh Working halfedge version.
 * @param vertices Simple perimeter of the next rail, corner layer or retained source face.
 * @return New face, or an invalid handle if the perimeter has no consistent free side.
 */
inline Face AttachPatchFace(Mesh* mesh, const std::vector<Vertex>& vertices) {
    if (!mesh || vertices.size() < 3) {
        return {};
    }
    /*
     * The common triangle and quad paths need no hash allocation. Larger
     * caps may have hundreds of sides, so bound the cost of uniqueness.
     */
    constexpr size_t              kSmallRing = 16;
    std::unordered_set<IndexType> seen;
    if (vertices.size() > kSmallRing) {
        seen.reserve(vertices.size());
    }
    bool forward = true, reverse = true;
    auto previous = vertices.back();
    if (!mesh->Available(previous)) {
        return {};
    }
    for (auto it = vertices.begin(); it != vertices.end(); ++it) {
        const auto vertex   = *it;
        const bool repeated = vertices.size() <= kSmallRing
                                  ? std::find(vertices.begin(), it, vertex) != it
                                  : !seen.insert(vertex.Index()).second;
        if (repeated || !mesh->Available(vertex) || !mesh->IsBoundary(vertex)) {
            return {};
        }
        const auto edge = mesh->FindHalfedge(previous, vertex);
        if (edge.IsValid()) {
            forward &= mesh->IsBoundary(edge);
            reverse &= mesh->IsBoundary(mesh->OppositeHalfedge(edge));
            if (!forward && !reverse) {
                return {};
            }
        }
        previous = vertex;
    }
    /*
     * An unattached disk keeps its source winding. A conflicting side
     * never causes a second insertion attempt on a modified mesh.
     */
    try {
        if (forward) {
            return mesh->AddFace(vertices);
        }
        return mesh->AddFace(std::vector<Vertex>(vertices.rbegin(), vertices.rend()));
    } catch (const TopologyException&) {
        return {};
    }
}

}

#endif
