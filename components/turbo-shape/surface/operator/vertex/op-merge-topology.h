/**
 * @file op-merge-topology.h
 * @brief Op merge topology for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_VERTEX_OP_MERGE_TOPOLOGY_H
#define TS_SURFACE_OPERATOR_VERTEX_OP_MERGE_TOPOLOGY_H

#include "surface/mesh.h"

namespace XOS::TS::Surface::VertexOps {

namespace MergeDetail {

/**
 * @brief Requires a single sector accounting for every expected incident face.
 * @param mesh Candidate with the contracted faces already attached.
 * @param vertex Original or replacement corner at the patch boundary.
 * @param incidentFaces Sum of surviving outside faces and new face corners.
 * @return True if every expected wedge belongs to the representative fan.
 */
bool HasOneManifoldFan(const Mesh* mesh, Vertex vertex, size_t incidentFaces);

}

}

#endif
