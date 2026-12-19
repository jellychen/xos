/**
 * @file op-center-split-context.cc
 * @brief Op center split context for halfedge mesh.
 */

#include "op-center-split-context.h"

#include "surface/algorithms/normals.h"

#include <cmath>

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
 * @brief Matches the live centers independently of unrelated property writes.
 * @return True when all captured centers still have their last assigned coordinate.
 */
bool OPCenterSplitContext::HasCenters() const {
    for (const auto& v : vs_) {
        if (!related_mesh_->Available(v.vertex_) ||
            ToGLM(related_mesh_->GetPosition(v.vertex_)) != v.start_position_ + offset_ * v.dir_) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Writes absolute center heights without changing any of the radial links.
 * @param offset Signed distance from the unshifted centers.
 * @return True only for a new displacement.
 */
bool OPCenterSplitContext::SetOffset(float offset) {
    if (Empty() || !std::isfinite(offset) || Base::Equal(offset_, offset) || !HasCenters()) {
        return false;
    }
    for (const auto& v : vs_) {
        const auto p = v.start_position_ + offset * v.dir_;
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            return false;
        }
    }
    for (const auto& v : vs_) {
        const auto p = v.start_position_ + offset * v.dir_;
        related_mesh_->SetPosition(v.vertex_, Point(p.x, p.y, p.z));
    }
    normals_.Refresh(*related_mesh_);
    offset_ = offset;
    return true;
}

}
