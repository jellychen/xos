/**
 * @file skin-data.h
 * @brief FBX cluster data converted into NXR bindings and control-point weights.
 */

#ifndef NXR_RENDER_ASSET_FBX_SKIN_DATA_H
#define NXR_RENDER_ASSET_FBX_SKIN_DATA_H

#include "graph.h"
#include "model-nodes.h"
#include "../../scene/skin.h"
#include "../../scene/skin-vertex.h"

namespace XOS::Nerion::Detail::fbx {

/**
 * @brief Shared palette and the weights later expanded across UV and normal seams.
 */
struct SkinData {
    /**
     * @brief Imported bind transforms and joint references, absent for a rigid geometry.
     */
    std::shared_ptr<Skin> binding_;

    /**
     * @brief Normalized influences in control point order.
     */
    std::vector<SkinVertex> weights_;
};

/**
 * @brief Decode normalized FBX clusters and preserve the strongest four weights per point.
 */
[[nodiscard]] SkinData ReadSkin(
    const Graph&                  graph,
    const ModelNodes&             nodes,
    std::int64_t                  geometry,
    const std::shared_ptr<Group>& model,
    std::size_t                   points);

}  // namespace XOS::Nerion::Detail::fbx
#endif
