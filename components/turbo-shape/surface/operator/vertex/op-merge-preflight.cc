/**
 * @file op-merge-preflight.cc
 * @brief Op merge preflight for halfedge mesh.
 */

#include "op-merge-preflight.h"

#include <unordered_set>
#include <vector>

namespace XOS::TS::Surface::VertexOps {

namespace MergeDetail {

/**
 * @brief Traverses only selected edges to exclude a contraction of disjoint fans.
 * @param mesh Manifold source with valid selected handles.
 * @param first One member of the selection.
 * @param selected Original vertex indices to contract.
 * @return True when the induced edge graph is connected.
 */
bool ConnectedSelection(
    const Mesh&                          mesh,
    Vertex                               first,
    const std::unordered_set<IndexType>& selected) {
    std::unordered_set<IndexType> visited{first.Index()};
    std::vector<Vertex>           pending{first};
    while (!pending.empty()) {
        const auto vertex = pending.back();
        pending.pop_back();
        for (auto neighbor : mesh.Vertices(vertex)) {
            if (selected.contains(neighbor.Index()) && visited.insert(neighbor.Index()).second) {
                if (visited.size() == selected.size()) {
                    return true;
                }
                pending.push_back(neighbor);
            }
        }
    }
    return visited.size() == selected.size();
}

}

}
