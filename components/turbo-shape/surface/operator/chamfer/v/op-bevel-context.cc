/**
 * @file op-bevel-context.cc
 * @brief Op bevel context for halfedge mesh.
 */

#include "op-bevel-context.h"

namespace XOS::TS::Surface::Chamfer::V {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation bevel context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument operationBevelContext mesh is invalid.
 */
OPBevelContext::OPBevelContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("OPBevelContext mesh is invalid");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Returns the current displacement.
 * @return Offset.
 */
float OPBevelContext::Offset() const {
    return offset_;
}

/**
 * @brief Updates the offset.
 * @param offset Displacement or starting offset.
 * @return True on success, false if the input or operation is invalid.
 */
bool OPBevelContext::SetOffset(float offset) {
    if (!std::isfinite(offset) || offset <= 0 || offset >= limit_ || offset == offset_ ||
        vs_.empty()) {
        return false;
    }

    /*
     * Rollback can retire the inserted vertices. Reject stale previews atomically.
     */
    for (const auto& corner : vs_) {
        if (!related_mesh_->Available(corner.vertex_)) {
            return false;
        }
    }

    for (const auto& v : vs_) {
        auto p = v.dir_ * offset + v.start_;
        related_mesh_->SetPosition(v.vertex_, Point{p.x, p.y, p.z});
    }

    offset_ = offset;
    return true;
}

}
