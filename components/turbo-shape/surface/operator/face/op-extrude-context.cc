/**
 * @file op-extrude-context.cc
 * @brief Op extrude context for halfedge mesh.
 */

#include "op-extrude-context.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation extrude context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPExtrudeContext::OPExtrudeContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Checks whether the operation extrude context contains no elements.
 * @return True when the active range is empty.
 */
bool OPExtrudeContext::Empty() const {
    return !related_mesh_ || vs_.empty();
}

/**
 * @brief Returns the current displacement.
 * @return Offset.
 */
float OPExtrudeContext::Offset() const {
    return offset_;
}

/**
 * @brief Publishes the first valid preview or replaces a previously accepted displacement.
 * @param offset Displacement or starting offset.
 * @param uniform Flag controlling uniform.
 * @return True on success, false if the input or operation is invalid.
 */
bool OPExtrudeContext::SetOffset(float offset, bool uniform) {
    if (!expected_ || vs_.empty() || !std::isfinite(offset) || offset == 0.0f ||
        !related_mesh_->SharesStateWith(*expected_)) {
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
        const auto direction = uniform ? item.dir_uniform_ : item.dir_;
        const auto gain      = uniform ? item.dir_uniform_gain_ : item.dir_gain_;
        const auto p         = item.start_position_ + offset * direction * gain;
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
