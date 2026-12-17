/**
 * @file op-delete.cc
 * @brief Validates and removes one selected edge patch on a private mesh version.
 */

#include "op.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Removes the selected patch without creating pinched boundaries.
 * @param edge Edge to process.
 * @return False for stale handles or invalid results, leaving the mesh unchanged.
 */
bool OP::Delete(const Edge edge) {
    return Delete(&edge, 1);
}

/**
 * @brief Removes the selected patch without creating pinched boundaries.
 * @param edges Edges participating in the operation.
 * @param count Number of entries to process.
 * @return False for stale handles or invalid results, leaving the mesh unchanged.
 */
bool OP::Delete(const Edge* edges, size_t count) {
    if (!mesh_ || !edges || count == 0) {
        return false;
    }

    /*
     * Include only occupied sides. A boundary edge contributes one face,
     * and neighboring edges may contribute the same face more than once.
     */
    std::vector<Face> patch;
    for (size_t i = 0; i < count; ++i) {
        if (!mesh_->Available(edges[i])) {
            return false;
        }
        for (unsigned side = 0; side < 2; ++side) {
            const auto face = mesh_->GetFace(edges[i], side);
            if (face.IsValid()) {
                patch.push_back(face);
            }
        }
    }
    return mesh_->TryDeleteFaces(patch);
}

}
