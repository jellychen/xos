/**
 * @file op-laplace-smoothing-context.cc
 * @brief Op laplace smoothing context for halfedge mesh.
 */

#include "op-laplace-smoothing-context.h"

#include "position-edit.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation laplace smoothing
 * context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPLaplaceSmoothingContext::OPLaplaceSmoothingContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Reports the current relative displacement.
 * @return Percent offset.
 */
float OPLaplaceSmoothingContext::PercentOffset() const {
    return percent_offset_;
}

/**
 * @brief Replays the captured interpolation without modifying a stale or rejected version.
 * @param offset Absolute fraction of the captured displacement, clamped to the unit interval.
 */
void OPLaplaceSmoothingContext::SetPercentOffset(float offset) {
    Detail::UpdateFraction(*related_mesh_, version_, vs_, offset, percent_offset_);
}

}
