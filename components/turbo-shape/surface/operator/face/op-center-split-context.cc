/**
 * @file op-center-split-context.cc
 * @brief Op center split context for halfedge mesh.
 */

#include "op-center-split-context.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation center split
 * context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPCenterSplitContext::OPCenterSplitContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Checks whether the operation center split context contains no elements.
 * @return True when the active range is empty.
 */
bool OPCenterSplitContext::Empty() const {
    return !related_mesh_ || vs_.empty();
}

/**
 * @brief Returns the current displacement.
 * @return Offset.
 */
float OPCenterSplitContext::Offset() const {
    return offset_;
}

/**
 * @brief Updates the offset.
 * @param offset Displacement or starting offset.
 * @return True on success, false if the input or operation is invalid.
 */
bool OPCenterSplitContext::SetOffset(float offset) {
    assert(related_mesh_);

    if (XOS::TS::Base::Equal(offset_, offset)) {
        return false;
    }

    if (vs_.empty()) {
        return false;
    }

    offset_ = offset;

    for (const auto& v : vs_) {
        auto p = v.start_position_ + offset_ * v.dir_;
        related_mesh_->SetPosition(v.vertex_, Point(p.x, p.y, p.z));
    }

    return true;
}

}
