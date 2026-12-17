/**
 * @file non-manifold.cc
 * @brief Non manifold for halfedge mesh.
 */

#include "non-manifold.h"

#include "op.h"

namespace XOS::TS::Surface::Chamfer::V {

/**
 * @brief Evaluates the prepared topology using the supplied positions.
 * @param mesh Shared mesh handle passed by reference.
 * @param weight Weight.
 * @return True if the requested operation succeeds.
 */
bool NonManifold::Exec(std::shared_ptr<Mesh>& mesh, float weight) {
    if (!mesh || XOS::TS::Base::IsZero(weight) || weight < 0) {
        return false;
    }

    std::vector<Vertex> vertices;
    float               edgeShortestLength = std::numeric_limits<float>::max();
    for (auto vertex : mesh->Vertices()) {
        if (mesh->IsIsolated(vertex)) {
            continue;
        }

        if (mesh->IsManifold(vertex)) {
            continue;
        }

        vertices.emplace_back(vertex);

        for (auto h : mesh->Halfedges(vertex)) {
            auto       e      = mesh->GetEdge(h);
            const auto length = EdgeLength(*mesh, e);
            if (length < edgeShortestLength) {
                edgeShortestLength = length;
            }
        }
    }

    if (vertices.empty()) {
        return false;
    }

    OP op(mesh);
    for (const auto& v : vertices) {
        op.AddSelectedVertex(v);
    }

    return op.Bevel(weight * edgeShortestLength);
}

}
