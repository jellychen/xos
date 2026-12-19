/**
 * @file op-haulout.cc
 * @brief Records one inset track per rim sector without splitting internal edges.
 */

#include "op.h"

#include "offset-region.h"
#include "op-haulout-context.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Insets outer contours and holes with the same signed thickness.
 * @param cluster Connected region of selected polygons.
 * @param context Absolute drag tracks for this selection.
 * @return True when at least one contour was constructed.
 */
bool OP::BuildOffset(const MeshConnectedFacesCluster& cluster, OPHauloutContext& context) {
    const auto rim = Detail::ConnectRegion(*mesh_, cluster, true);
    if (context.vs_.empty()) {
        context.vs_.reserve(rim.size());
    }
    for (const auto& corner : rim) {
        auto& item           = context.vs_.emplace_back();
        item.vertex_         = corner.moved_;
        item.start_position_ = ToGLM(mesh_->GetPosition(corner.source_));
        item.dir_            = corner.direction_;
    }
    return !rim.empty();
}

}
