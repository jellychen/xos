/**
 * @file op-cubization-context.cc
 * @brief Op cubization context for halfedge mesh.
 */

#include "op-cubization-context.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation cubization
 * context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPCubizationContext::OPCubizationContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Reports the current relative displacement.
 * @return Percent offset.
 */
float OPCubizationContext::PercentOffset() const {
    return percent_offset_;
}

/**
 * @brief Replays the captured interpolation without modifying a stale or rejected version.
 * @param offset Absolute fraction of the captured displacement, clamped to the unit interval.
 */
void OPCubizationContext::SetPercentOffset(float offset) {
    drag_.UpdateFraction(*related_mesh_, vs_, offset, percent_offset_);
}

}
