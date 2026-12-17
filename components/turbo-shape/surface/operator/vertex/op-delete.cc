/**
 * @file op-delete.cc
 * @brief Validates and removes one selected vertex patch on a private mesh version.
 */

#include "op.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Removes the selected patch without creating pinched boundaries.
 * @param vertex Vertex handle in the active mesh.
 * @return False for stale handles or invalid results, leaving the mesh unchanged.
 */
bool OP::Delete(const Vertex vertex) {
    return Delete(&vertex, 1);
}

/**
 * @brief Removes the selected patch without creating pinched boundaries.
 * @param vertices Vertex data in traversal order.
 * @param count Number of entries to process.
 * @return False for stale handles or invalid results, leaving the mesh unchanged.
 */
bool OP::Delete(const Vertex* vertices, size_t count) {
    if (!mesh_ || !vertices || count == 0) {
        return false;
    }

    /*
     * Gather incident faces on the unchanged input so adjacent vertices
     * cannot invalidate each other's handles halfway through the selection.
     */
    if (!mesh_->IsManifoldSurface()) {
        return false;
    }
    std::vector<Face> patch;
    for (size_t i = 0; i < count; ++i) {
        if (!mesh_->Available(vertices[i])) {
            return false;
        }
        for (auto face : mesh_->Faces(vertices[i])) {
            patch.push_back(face);
        }
    }
    return mesh_->TryDeleteFaces(patch);
}

}
