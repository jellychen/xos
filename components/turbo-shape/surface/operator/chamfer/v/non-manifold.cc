/**
 * @file non-manifold.cc
 * @brief Trims independent boundary sectors at shared vertices.
 */

#include "non-manifold.h"

#include "op.h"
#include "surface/operator/vertex/op.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace XOS::TS::Surface::Chamfer::V {

/**
 * @brief Separates each pinched rim, then bevels the resulting manifold corners.
 * @param mesh Active mesh. Failed splits and bevels leave its contents unchanged.
 * @param weight Positive fraction of the shortest incident edge.
 * @return True if the separated and beveled patch was committed.
 */
bool NonManifold::Exec(std::shared_ptr<Mesh>& mesh, float weight) {
    if (!mesh || !std::isfinite(weight) || weight <= 0 || weight >= 1) {
        return false;
    }

    /*
     * A boundary halfedge identifies the same sector after splitting, even if
     * the new vertex reuses a deleted slot. Preserve one anchor per sector.
     */
    std::vector<Vertex>   pinches;
    std::vector<Halfedge> anchors;
    float                 shortest = std::numeric_limits<float>::max();
    for (auto vertex : mesh->Vertices()) {
        if (!mesh->IsBoundary(vertex) || mesh->IsManifold(vertex)) {
            continue;
        }

        pinches.push_back(vertex);
        for (auto side : mesh->Halfedges(vertex)) {
            if (mesh->IsBoundary(side)) {
                anchors.push_back(side);
            }
            shortest = std::min(shortest, float(EdgeLength(*mesh, mesh->GetEdge(side))));
        }
    }
    if (pinches.empty()) {
        return false;
    }

    auto          candidate = mesh->MakeSnapshot();
    VertexOps::OP split(candidate);
    for (auto vertex : pinches) {
        if (!split.ExplodeIfNonManifold(vertex)) {
            return false;
        }
    }

    OP bevel(candidate);
    for (auto side : anchors) {
        bevel.AddSelectedVertex(candidate->FromVertex(side));
    }

    /*
     * Bevel publishes only its complete manifold patch. Reuse that result
     * directly without running a second mesh-wide inspection.
     */
    if (!bevel.Bevel(weight * shortest)) {
        return false;
    }
    *mesh = *candidate;
    return true;
}

}
