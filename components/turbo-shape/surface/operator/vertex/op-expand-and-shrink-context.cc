/**
 * @file op-expand-and-shrink-context.cc
 * @brief Op expand and shrink context for halfedge mesh.
 */

#include "op-expand-and-shrink-context.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation expand and shrink
 * context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPExpandAndShrinkContext::OPExpandAndShrinkContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Returns the current displacement.
 * @return Offset.
 */
float OPExpandAndShrinkContext::Offset() const {
    return offset_;
}

/**
 * @brief Updates the offset.
 * @param offset Displacement or starting offset.
 */
void OPExpandAndShrinkContext::SetOffset(float offset) {
    assert(related_mesh_);

    if (XOS::TS::Base::Equal(offset_, offset)) {
        return;
    }

    /*
     * Set the offset.
     */
    offset_ = offset;

    for (const auto& v : vs_) {
        /*
         * Calculate the new position.
         */
        auto p = v.start_ + v.dir_ * offset_;

        /*
         * Set the new position.
         */
        related_mesh_->SetPosition(v.vertex_, Point(p.x, p.y, p.z));
    }
}
}
