/**
 * @file op-merge-topology.cc
 * @brief Op merge topology for halfedge mesh.
 */

#include "op-merge-topology.h"

namespace XOS::TS::Surface::VertexOps {

namespace MergeDetail {

/**
 * @brief Requires a single sector accounting for every expected incident face.
 * @param mesh Candidate with the contracted faces already attached.
 * @param vertex Original or replacement corner at the patch boundary.
 * @param incidentFaces Sum of surviving outside faces and new face corners.
 * @return True if every expected wedge belongs to the representative fan.
 */
bool HasOneManifoldFan(const Mesh* mesh, const Vertex vertex, const size_t incidentFaces) {
    return mesh && mesh->Available(vertex) && mesh->IsManifold(vertex) && incidentFaces > 0 &&
           mesh->Valence(vertex) == incidentFaces + mesh->IsBoundary(vertex);
}

}

}
