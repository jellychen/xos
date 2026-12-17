/**
 * @file topology-snapshot.h
 * @brief Topology snapshot for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_TOPOLOGY_SNAPSHOT_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_TOPOLOGY_SNAPSHOT_H

#include "surface/mesh.h"

namespace XOS::TS::Surface::Chamfer::E {

/**
 * @brief Face loop for chamfer editing.
 */
struct FaceLoop {
    /**
     * @brief Face associated with this record.
     */
    Face face_;

    /**
     * @brief Vertex data in storage order.
     */
    std::vector<Vertex> vertices_;
};

/**
 * @brief Applies the capture face loop operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param face Face to process.
 * @return Capture face loop.
 */
FaceLoop CaptureFaceLoop(const Mesh* mesh, const Face* face);

/**
 * @brief Applies the capture affected face loops operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param selectedEdges Edges selected for the edit.
 * @return Capture affected face loops.
 */
std::vector<FaceLoop> CaptureAffectedFaceLoops(
    const Mesh*           mesh,
    std::span<const Edge> selectedEdges);

/**
 * @brief Tests whether the chamfer editing is valid bevel edge.
 * @param mesh Surface mesh borrowed for the operation.
 * @param edge Edge to process.
 * @return True when the input is valid bevel edge.
 */
bool IsValidBevelEdge(const Mesh* mesh, const Edge* edge);

}

#endif
