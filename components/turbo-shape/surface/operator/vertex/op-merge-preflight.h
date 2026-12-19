/**
 * @file op-merge-preflight.h
 * @brief Op merge preflight for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_VERTEX_OP_MERGE_PREFLIGHT_H
#define TS_SURFACE_OPERATOR_VERTEX_OP_MERGE_PREFLIGHT_H

#include "op-merge-plan.h"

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
    const std::unordered_set<IndexType>& selected);

}

}

#endif
