/**
 * @file op-substantialize.cc
 * @brief Publishes shells and their interactive controls together.
 */

#include "op.h"

#include "op-substantialize-context.h"
#include "position-drag.h"
#include "solidify.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Thickens an open surface with the original angle-weighted vertex normals.
 * @param context Optional interactive controls for the same mesh.
 * @param front Outward displacement, clamped to zero.
 * @param back Inward displacement, clamped to zero.
 * @return True when a closed shell was published.
 */
bool OP::Substantialize(std::shared_ptr<OPSubstantializeContext> context, float front, float back) {
    if (!mesh_ || !std::isfinite(front) || !std::isfinite(back) ||
        (context && context->related_mesh_ != mesh_)) {
        return false;
    }

    const Solidify shell{.front_ = std::max(0.f, front), .back_ = std::max(0.f, back)};
    std::optional<OPSubstantializeContext> staging;
    if (context) {
        staging.emplace(mesh_);
    }
    SolidifyMap map;
    auto        candidate = shell.Build(*mesh_, map, staging ? &*staging : nullptr);
    if (!candidate || map.walls_.empty()) {
        return false;
    }

    mesh_->SwapState(*candidate);
    if (context) {
        context->front_vertices_.swap(staging->front_vertices_);
        context->back_vertices_.swap(staging->back_vertices_);
        context->front_offset_ = shell.front_;
        context->back_offset_  = shell.back_;
        context->positions_    = mesh_->ObservePositions();
        const auto firstBack   = context->front_vertices_.size();
        context->packed_       = Detail::PositionDrag::Packed(context->front_vertices_, 0) &&
                           Detail::PositionDrag::Packed(context->back_vertices_, firstBack);
    }
    return true;
}

}
