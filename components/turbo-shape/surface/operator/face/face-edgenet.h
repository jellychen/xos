/**
 * @file face-edgenet.h
 * @brief Face edgenet for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_FACE_FACE_EDGENET_H
#define TS_SURFACE_OPERATOR_FACE_FACE_EDGENET_H

#include "surface/mesh.h"

#include <span>

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Face edge net edge for face editing.
 */
struct FaceEdgeNetEdge final {
    /**
     * @brief First.
     */
    Vertex first_;

    /**
     * @brief Second.
     */
    Vertex second_;
};

/**
 * @brief Splits the face edge net.
 * @param mesh Surface mesh borrowed for the operation.
 * @param face Face to process.
 * @param edges Edges participating in the operation.
 * @return True if the requested operation succeeds.
 */
[[nodiscard]] bool SplitFaceEdgeNet(Mesh* mesh, Face face, std::span<const FaceEdgeNetEdge> edges);

}

#endif
