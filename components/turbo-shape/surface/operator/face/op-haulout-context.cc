/**
 * @file op-haulout-context.cc
 * @brief Op haulout context for halfedge mesh.
 */

#include "op-haulout-context.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation haulout context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPHauloutContext::OPHauloutContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Checks whether the operation haulout context contains no elements.
 * @return True when the active range is empty.
 */
bool OPHauloutContext::Empty() const {
    return !related_mesh_ || vs_.empty();
}

/**
 * @brief Returns the current displacement.
 * @return Offset.
 */
float OPHauloutContext::Offset() const {
    return offset_;
}

/**
 * @brief Publishes the first valid preview or replaces a previously accepted displacement.
 * @param offset Displacement or starting offset.
 * @return True on success, false if the input or operation is invalid.
 */
bool OPHauloutContext::SetOffset(float offset) {
    if (!expected_ || vs_.empty() || !std::isfinite(offset) || offset == 0.0f ||
        !related_mesh_->SharesStateWith(*expected_) || Base::Equal(offset_, offset)) {
        return false;
    }

    /*
     * Rejected drags retain the last valid mesh and the original absolute
     * displacement records. The zero-width construction is never published.
     */
    auto candidate = (pending_ ? pending_ : related_mesh_)->MakeSnapshot();
    for (const auto& item : vs_) {
        if (!candidate->Available(item.vertex_)) {
            return false;
        }
        const auto p = item.start_position_ + offset * item.dir_;
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            return false;
        }
        candidate->SetPosition(item.vertex_, Point(p.x, p.y, p.z));
    }
    if (!related_mesh_->TryCommit(*candidate)) {
        return false;
    }
    pending_.reset();
    expected_ = std::move(candidate);
    offset_   = offset;
    return true;
}

}
