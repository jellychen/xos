/**
 * @file geometry-attributes.h
 * @brief Attribute storage shared by a geometry and the frames that have recorded it.
 */

#ifndef NXR_RENDER_SCENE_GEOMETRY_ATTRIBUTES_H
#define NXR_RENDER_SCENE_GEOMETRY_ATTRIBUTES_H

#include "geometry-bounds.h"
#include "morph-target.h"
#include "morph-weights.h"
#include "skin-vertex.h"
#include "vertex.h"

#include <array>
#include <bitset>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace XOS::Nerion {
class Geometry;
}

namespace XOS::Nerion::Detail {
class MeshTopology;

/**
 * @brief Retain one version of the editable streams and the metadata derived from them.
 * @details Geometry populates this storage before publication. Draws share it until their
 * buffers are retired. An edit publishes a different allocation.
 */
struct GeometryAttributes {
    /**
     * @brief Construct the attribute expansion once across concurrent read-only captures.
     */
    mutable std::once_flag corner_once_;

    /**
     * @brief Non-indexed snapshot retained only for meshes sampled by Parametric.
     */
    mutable std::shared_ptr<const Geometry> corner_snapshot_;

    /**
     * @brief Derive a primary UV frame once when the published mesh has no authored tangents.
     */
    mutable std::once_flag                  tangent_once_;
    mutable std::shared_ptr<const Geometry> tangent_snapshot_;

    /**
     * @brief Allocate connectivity data only when first requested by a path material.
     */
    mutable std::once_flag                topology_once_;
    mutable std::shared_ptr<MeshTopology> topology_;

    /**
     * @brief Interleaved positions, surface frame and primary UV coordinates.
     */
    std::vector<Vertex> vertices_;

    /**
     * @brief Native draw indices, with the closing entry added for line loops.
     */
    std::vector<std::uint32_t> indices_;

    /**
     * @brief Joint influences in vertex order and the minimum required palette length.
     */
    std::vector<SkinVertex> skin_;
    unsigned                required_joint_count_{};

    /**
     * @brief Local extent of the positively weighted vertices for each palette entry.
     */
    std::vector<std::optional<GeometryBounds>> skin_joint_bounds_;

    /**
     * @brief Canonical relative morph streams and their position deltas' bounds.
     */
    std::vector<MorphTarget>                   morph_targets_;
    std::vector<std::optional<GeometryBounds>> morph_position_bounds_;

    /**
     * @brief Record which targets, and which color streams, were authored as absolute values.
     */
    std::bitset<MorphWeights::capacity_> absolute_morph_colors_;
    std::bitset<MorphWeights::capacity_> absolute_morph_targets_;

    /**
     * @brief Optional UV1 through UV3 values and linear RGBA multipliers in vertex order.
     */
    std::vector<std::array<Vec2, 3>> secondary_uvs_;
    std::vector<Color>               colors_;

    /**
     * @brief Name of the active vertex color stream on this immutable revision.
     */
    std::string color_layer_name_{"Color"};

    /**
     * @brief Active UV stream identity preserved with the tangent revision.
     */
    std::string uv_layer_name_{"UV0"};
};

}  // namespace XOS::Nerion::Detail
#endif
