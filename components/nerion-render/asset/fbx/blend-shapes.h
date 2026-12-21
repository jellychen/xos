/**
 * @file blend-shapes.h
 * @brief Resolves FBX blend deformers into renderer morph targets and instance weights.
 */

#ifndef NXR_RENDER_ASSET_FBX_BLEND_SHAPES_H
#define NXR_RENDER_ASSET_FBX_BLEND_SHAPES_H

#include "graph.h"
#include "../../scene/morph-target.h"
#include "../../scene/morph-weights.h"

#include <glm/mat3x3.hpp>

#include <memory>

namespace XOS::Nerion::Detail::fbx {

/**
 * @brief Hold per-material targets with a shared set of authoring controls.
 */
struct BlendShapes {
    /**
     * @brief Target lists in material primitive order and shared weight order.
     */
    std::vector<std::vector<MorphTarget>> targets_;

    /**
     * @brief Model instance's control weights, or empty when the mesh has no shapes.
     */
    std::shared_ptr<MorphWeights> weights_;

    /**
     * @brief Source channel ID and logical weight index for animation binding.
     */
    std::vector<std::pair<std::int64_t, std::size_t>> bindings_;
};

/**
 * @brief Check whether this source geometry has an attached blend deformer.
 * @param graph Parsed FBX connections.
 * @param geometry Source geometry ID.
 * @return Whether expansion must preserve normal scaling for morph targets.
 */
[[nodiscard]] bool HasBlendShapes(const Graph& graph, std::int64_t geometry);

/**
 * @brief Scatter sparse control-point deltas into material primitives in their vertex order.
 * @param graph Parsed FBX connections.
 * @param geometry Source mesh geometry ID.
 * @param pointCount Number of source control points.
 * @param points One original control-point index per expanded vertex of each primitive.
 * @param normalScales Factors used to normalize each primitive's transformed base normals.
 * @param linear Rotation and scale baked into the original control points.
 * @param normalTransform Inverse transpose of the baked geometric transform.
 * @return Morph deltas and shared instance control weights for the emitted primitives.
 */
[[nodiscard]] BlendShapes BuildBlendShapes(
    const Graph&                                  graph,
    std::int64_t                                  geometry,
    std::size_t                                   pointCount,
    std::span<const std::span<const std::size_t>> points,
    std::span<const std::span<const float>>       normalScales,
    const glm::mat3&                              linear,
    const glm::mat3&                              normalTransform);

}  // namespace XOS::Nerion::Detail::fbx
#endif
