/**
 * @file op-delete.cc
 * @brief Removes the faces occupied by a boundary or interior edge selection.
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
    if (count == 1) {
        const auto edge = edges[0];
        if (!mesh_->Available(edge)) {
            return false;
        }
        const Face pair[] = {mesh_->GetFace(edge, 0), mesh_->GetFace(edge, 1)};
        if (!pair[0].IsValid()) {
            return mesh_->TryDeleteFaces({pair + 1, 1});
        }
        return mesh_->TryDeleteFaces({pair, pair[1].IsValid() ? 2u : 1u});
    }

    std::vector<Face> patch;
    patch.reserve(count * 2);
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
